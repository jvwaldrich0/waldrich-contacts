// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.h"
#include "disk.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr int MostNotices = 100, MostPictures = 2000;
const QString DayName = u"[0-9]*-[0-9]*-[0-9]*.db"_s;

const QStringList Tables{
    u"CREATE TABLE folders(id TEXT PRIMARY KEY, account TEXT, name TEXT, kind TEXT, href TEXT, readonly INTEGER, hidden INTEGER, token TEXT, tag TEXT, state TEXT, doubt TEXT, place INTEGER)"_s,
    u"CREATE TABLE accounts(id TEXT PRIMARY KEY, kind TEXT, name TEXT, url TEXT, user TEXT, home TEXT, plain INTEGER, place INTEGER)"_s,
    u"CREATE TABLE items(id INTEGER PRIMARY KEY, folder TEXT, uid TEXT, href TEXT, tag TEXT, card BLOB, base BLOB, dirty INTEGER, gone INTEGER, rev INTEGER, refused TEXT, theirs BLOB, theirtag TEXT, kept BLOB, trying INTEGER, after INTEGER, sum BLOB)"_s,
    u"CREATE INDEX items_uid ON items(folder, uid)"_s,
    u"CREATE INDEX items_href ON items(folder, href)"_s,
    u"CREATE INDEX items_dirty ON items(folder) WHERE dirty = 1"_s,
    // what the list and the search need, without the pictures in between
    u"CREATE TABLE briefs(item INTEGER PRIMARY KEY, folder TEXT, brief TEXT, words TEXT, numbers TEXT)"_s,
    u"CREATE TABLE undos(token TEXT PRIMARY KEY, kind TEXT, title TEXT, at INTEGER, count INTEGER, what BLOB)"_s,
    u"CREATE TABLE pictures(key TEXT PRIMARY KEY, bytes BLOB)"_s,
    u"CREATE TABLE notices(id TEXT PRIMARY KEY, kind TEXT, what TEXT, at INTEGER)"_s,
    u"CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT)"_s,
    u"INSERT INTO meta VALUES('version', '1')"_s,
};

QByteArray sum(const QByteArray &card, const QByteArray &base, const QByteArray &theirs, const QByteArray &kept)
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    for (const QByteArray &one : {card, base, theirs, kept}) {
        hash.addData(one);
        hash.addData("|");
    }
    return hash.result().left(8);
}

bool synced(const QString &path)
{
    const int file = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    const bool ok = file >= 0 && fsync(file) == 0;
    if (file >= 0)
        ::close(file);
    return ok;
}
}

Store::Store(const QString &folder, QObject *parent)
    : QObject(parent)
    , m_dir(folder)
    , m_file(folder + u"/contacts.db"_s)
    , m_name(QUuid::createUuid().toString(QUuid::Id128))
    , m_twin(m_name + u"-twin"_s)
{
}

Store::~Store()
{
    close(m_name);
    close(m_twin);
}

void Store::close(const QString &name)
{
    if (!QSqlDatabase::contains(name))
        return;
    QSqlDatabase::database(name, false).close();
    QSqlDatabase::removeDatabase(name);
}

bool Store::connect(const QString &path, const QString &name, QString *problem)
{
    close(name);
    QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, name);
    db.setDatabaseName(path);
    db.setConnectOptions(u"QSQLITE_BUSY_TIMEOUT=2000"_s);
    // EXTRA: also the name of the journal is on the disk before it says yes
    const bool ok = db.open() && runOn(db, u"PRAGMA journal_mode=DELETE"_s, {}, problem) && runOn(db, u"PRAGMA synchronous=EXTRA"_s, {}, problem) && runOn(db, u"PRAGMA trusted_schema=OFF"_s, {}, problem)
        && runOn(db, u"PRAGMA cell_size_check=ON"_s, {}, problem);
    if (!ok && problem->isEmpty())
        *problem = db.lastError().text();
    return ok;
}

// Whole, with every contact as it was written.
bool Store::good(const QString &path, const QString &name)
{
    QString problem;
    bool ok = QFileInfo(path).size() > 0 && connect(path, name, &problem);
    if (ok) {
        QSqlDatabase db = QSqlDatabase::database(name);
        QSqlQuery query(db);
        query.setForwardOnly(true);
        ok = query.exec(u"PRAGMA quick_check(1)"_s) && query.next() && query.value(0).toString() == "ok"_L1 && query.exec(u"SELECT value FROM meta WHERE key = 'version'"_s) && query.next() && query.value(0).toInt() == 1
            && query.exec(u"SELECT card, base, theirs, kept, sum FROM items"_s);
        while (ok && query.next())
            ok = sum(query.value(0).toByteArray(), query.value(1).toByteArray(), query.value(2).toByteArray(), query.value(3).toByteArray()) == query.value(4).toByteArray();
        ok = ok && !query.lastError().isValid();
    }
    if (!ok)
        close(name);
    return ok;
}

Store::Opened Store::open(const QDate &today, qint64 now)
{
    QDir().mkpath(m_dir);
    const QString twin = m_file + u".twin"_s;
    const QDir copies(m_dir + u"/backups"_s);
    const auto aside = [&](const QString &path) { // never write over what can't be read
        const QString to = path + u".broken-"_s + QString::number(now);
        qWarning("%s can't be read, it is now %s", qPrintable(path), qPrintable(to));
        for (const QString &tail : {QString(), u"-journal"_s})
            if (QFile::exists(path + tail))
                QFile::rename(path + tail, to + tail);
    };
    const auto bring = [&](const QString &from) { // over a new name, so that it is whole or not there
        const QString part = m_file + u".new"_s;
        QFile::remove(part);
        return QFile::copy(from, part) && QFile::setPermissions(part, QFile::ReadOwner | QFile::WriteOwner) && synced(part) && ::rename(QFile::encodeName(part).constData(), QFile::encodeName(m_file).constData()) == 0;
    };
    Opened out = Fine;
    if (!good(m_file, m_name)) {
        const bool had = QFile::exists(m_file);
        if (had && !QFileInfo(m_file).isReadable()) {
            m_problem = u"%1 can't be opened"_s.arg(m_file);
            return Failed;
        }
        if (had && QFileInfo(m_file).size() > 0)
            aside(m_file);
        else
            QFile::remove(m_file); // it was never finished
        out = had && QFile::exists(twin) ? Empty : Fine;
        if (good(twin, m_twin)) {
            close(m_twin);
            if (!bring(twin) || !good(m_file, m_name)) {
                m_problem = u"There is no room to bring back %1"_s.arg(twin);
                return Failed;
            }
            out = FromTwin;
        } else {
            const bool hadTwin = QFile::exists(twin);
            if (hadTwin)
                aside(twin);
            const QStringList names = copies.entryList({DayName}, QDir::Files, QDir::Name | QDir::Reversed);
            for (const QString &name : names) {
                const QString path = copies.filePath(name);
                if (!good(path, m_name))
                    continue;
                close(m_name);
                if (!bring(path) || !good(m_file, m_name)) {
                    m_problem = u"There is no room to bring back %1"_s.arg(path);
                    return Failed;
                }
                out = FromCopy;
                m_copyOf = QDate::fromString(name.left(10), Qt::ISODate);
                break;
            }
            if (out != FromCopy) {
                out = had || hadTwin || !names.isEmpty() ? Empty : Fine;
                if (!connect(m_file, m_name, &m_problem))
                    return Failed;
                QSqlDatabase db = QSqlDatabase::database(m_name);
                bool ok = db.transaction();
                for (const QString &table : Tables)
                    ok = ok && runOn(db, table, {}, &m_problem);
                if (!ok || !db.commit())
                    return Failed;
            }
        }
    }
    QFile::setPermissions(m_file, QFile::ReadOwner | QFile::WriteOwner);
    for (const QString &path : {m_file, twin}) // one that was only begun when the service was killed. It was read already, so nothing in it is needed
        QFile::remove(path + u"-journal"_s);
    readSmall();
    // the twin is a change behind when it ended in between
    m_hasTwin = good(twin, m_twin);
    if (m_hasTwin) {
        QSqlQuery query(QSqlDatabase::database(m_twin));
        m_hasTwin = query.exec(u"SELECT value FROM meta WHERE key = 'count'"_s) && query.next() && query.value(0).toString() == meta(u"count"_s);
    }
    if (!m_hasTwin)
        makeTwin();
    backup(today);
    return out;
}

void Store::makeTwin()
{
    const QString twin = m_file + u".twin"_s;
    close(m_twin);
    QFile::remove(twin + u"-journal"_s);
    QString problem;
    m_hasTwin = copyTo(twin) && connect(twin, m_twin, &problem);
    if (!m_hasTwin)
        qWarning("%s couldn't be written", qPrintable(twin));
}

bool Store::copyTo(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString part = path + u".new"_s;
    QFile::remove(part);
    QSqlQuery query(QSqlDatabase::database(m_name));
    query.prepare(u"VACUUM INTO ?"_s);
    query.addBindValue(part);
    const bool ok = query.exec() && QFile::setPermissions(part, QFile::ReadOwner | QFile::WriteOwner) && synced(part) && ::rename(QFile::encodeName(part).constData(), QFile::encodeName(path).constData()) == 0;
    if (!ok)
        QFile::remove(part);
    return ok;
}

void Store::backup(const QDate &today)
{
    QDir folder(m_dir + u"/backups"_s);
    const QString path = folder.filePath(today.toString(Qt::ISODate) + u".db"_s);
    if (m_depth || QFile::exists(path) || (m_small.accounts.isEmpty() && count({}) == 0) || !copyTo(path))
        return;
    const QStringList names = folder.entryList({DayName}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QString &old : names.mid(Copies))
        folder.remove(old);
}

bool Store::snapshot(const QString &name)
{
    return copyTo(m_dir + u"/backups/"_s + name + u".db"_s);
}

// ---- Changes

bool Store::runOn(QSqlDatabase &db, const QString &sql, const QVariantList &values, QString *problem)
{
    QSqlQuery query(db);
    bool ok = query.prepare(sql);
    for (const QVariant &value : values)
        query.addBindValue(value);
    ok = ok && query.exec();
    if (!ok && problem->isEmpty())
        *problem = query.lastError().databaseText();
    return ok;
}

QSqlQuery Store::ask(const QString &sql, const QVariantList &values) const
{
    QSqlQuery query(QSqlDatabase::database(m_name));
    query.setForwardOnly(true);
    query.prepare(sql);
    for (const QVariant &value : values)
        query.addBindValue(value);
    if (!query.exec()) {
        // nothing may be decided with what couldn't be read: the next start looks at the files and their copies
        qWarning("The contacts couldn't be read: %s", qPrintable(query.lastError().databaseText()));
        std::_Exit(1);
    }
    return query;
}

bool Store::run(const QString &sql, const QVariantList &values)
{
    Q_ASSERT(m_depth);
    if (m_failed)
        return false;
    QSqlDatabase db = QSqlDatabase::database(m_name);
    if (!runOn(db, sql, values, &m_problem)) {
        m_failed = true;
        return false;
    }
    m_done.append({sql, values});
    return true;
}

void Store::begin()
{
    if (m_depth++)
        return;
    m_before = m_small;
    m_problem.clear();
    m_done.clear();
    m_touched.clear();
    QSqlDatabase db = QSqlDatabase::database(m_name);
    m_failed = !db.transaction();
    if (m_failed)
        m_problem = db.lastError().databaseText();
}

bool Store::commit()
{
    if (m_depth > 1) {
        --m_depth;
        return !m_failed;
    }
    m_small.meta.insert(u"count"_s, QString::number(meta(u"count"_s).toLongLong() + 1));
    for (const QString &key : {u"count"_s, u"rev"_s, u"lastItem"_s})
        run(u"INSERT OR REPLACE INTO meta VALUES(?,?)"_s, {key, meta(key)});
    QSqlDatabase db = QSqlDatabase::database(m_name);
    if (m_failed || !db.commit()) {
        if (m_problem.isEmpty())
            m_problem = db.lastError().databaseText();
        rollback();
        return false;
    }
    m_depth = 0;
    if (m_hasTwin) { // a loss here costs nothing: it is made anew at the next start, or now
        QSqlDatabase twin = QSqlDatabase::database(m_twin);
        QString problem;
        bool ok = twin.transaction();
        for (const auto &[sql, values] : std::as_const(m_done))
            ok = ok && runOn(twin, sql, values, &problem);
        if (!ok || !twin.commit()) {
            twin.rollback();
            m_hasTwin = false;
        }
    } else {
        makeTwin();
    }
    m_done.clear();
    if (!m_touched.isEmpty())
        Q_EMIT itemsChanged(std::exchange(m_touched, {}));
    Q_EMIT changed();
    return true;
}

void Store::rollback()
{
    if (!m_depth)
        return;
    m_depth = 0;
    m_failed = false;
    QSqlDatabase db = QSqlDatabase::database(m_name);
    db.rollback();
    m_touched.clear();
    m_done.clear();
    m_small = m_before; // and not from the file, which may be what fails
}

void Store::readSmall()
{
    m_small = {};
    const auto object = [](const QVariant &json) { return QJsonDocument::fromJson(json.toString().toUtf8()).object(); };
    for (QSqlQuery q = ask(u"SELECT id, account, name, kind, href, readonly, hidden, token, tag, state, doubt FROM folders ORDER BY place, rowid"_s); q.next();)
        m_small.folders << Folder{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toBool(), q.value(6).toBool(), q.value(7).toString(), q.value(8).toString(), q.value(9).toString(), object(q.value(10))};
    for (QSqlQuery q = ask(u"SELECT id, kind, name, url, user, home, plain FROM accounts ORDER BY place, rowid"_s); q.next();)
        m_small.accounts << Account{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toString(), q.value(6).toBool()};
    for (QSqlQuery q = ask(u"SELECT id, kind, what, at FROM notices ORDER BY at DESC, rowid DESC"_s); q.next();)
        m_small.notices << Notice{q.value(0).toString(), q.value(1).toString(), object(q.value(2)), q.value(3).toLongLong()};
    for (QSqlQuery q = ask(u"SELECT key, value FROM meta"_s); q.next();)
        m_small.meta.insert(q.value(0).toString(), q.value(1).toString());
    for (QSqlQuery q = ask(u"SELECT token, kind, title, at, count FROM undos ORDER BY rowid DESC"_s); q.next();)
        m_small.undos << Undo{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toLongLong(), q.value(4).toInt()};
}

const Folder *Store::folder(const QString &id) const
{
    const auto it = std::find_if(m_small.folders.begin(), m_small.folders.end(), [&](const Folder &one) { return one.id == id; });
    return it == m_small.folders.end() ? nullptr : &*it;
}

void Store::save(const Folder &f)
{
    const auto it = std::find_if(m_small.folders.begin(), m_small.folders.end(), [&](const Folder &one) { return one.id == f.id; });
    const int place = int(it - m_small.folders.begin());
    it != m_small.folders.end() ? void(*it = f) : void(m_small.folders << f);
    run(u"INSERT OR REPLACE INTO folders VALUES(?,?,?,?,?,?,?,?,?,?,?,?)"_s, {f.id, f.account, f.name, f.kind, f.href, f.readOnly, f.hidden, f.token, f.tag, f.state, f.doubt.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(f.doubt).toJson(QJsonDocument::Compact)), place});
}

void Store::dropFolder(const QString &id)
{
    const QList<qint64> ids = all(id);
    m_touched << ids;
    run(u"DELETE FROM briefs WHERE folder = ?"_s, {id});
    run(u"DELETE FROM items WHERE folder = ?"_s, {id});
    run(u"DELETE FROM folders WHERE id = ?"_s, {id});
    m_small.folders.removeIf([&](const Folder &one) { return one.id == id; });
}

const Account *Store::account(const QString &id) const
{
    const auto it = std::find_if(m_small.accounts.begin(), m_small.accounts.end(), [&](const Account &one) { return one.id == id; });
    return it == m_small.accounts.end() ? nullptr : &*it;
}

void Store::save(const Account &a)
{
    const auto it = std::find_if(m_small.accounts.begin(), m_small.accounts.end(), [&](const Account &one) { return one.id == a.id; });
    const int place = int(it - m_small.accounts.begin());
    it != m_small.accounts.end() ? void(*it = a) : void(m_small.accounts << a);
    run(u"INSERT OR REPLACE INTO accounts VALUES(?,?,?,?,?,?,?,?)"_s, {a.id, a.kind, a.name, a.url, a.user, a.home, a.plain, place});
}

void Store::dropAccount(const QString &id)
{
    const QList<Folder> folders = m_small.folders;
    for (const Folder &one : folders)
        if (one.account == id)
            dropFolder(one.id);
    run(u"DELETE FROM accounts WHERE id = ?"_s, {id});
    m_small.accounts.removeIf([&](const Account &one) { return one.id == id; });
}

// ---- Contacts

namespace
{
const QString Columns = u"SELECT id, folder, uid, href, tag, card, base, dirty, gone, rev, refused, theirs, theirtag, kept, trying, after FROM items "_s;

Item readItem(const QSqlQuery &q)
{
    return {q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(), q.value(5).toByteArray(), q.value(6).toByteArray(),
            q.value(7).toBool(), q.value(8).toBool(), q.value(9).toLongLong(), q.value(10).toString(), q.value(11).toByteArray(), q.value(12).toString(), q.value(13).toByteArray(), q.value(14).toBool(), q.value(15).toLongLong()};
}

QList<qint64> ids(QSqlQuery query)
{
    QList<qint64> out;
    while (query.next())
        out << query.value(0).toLongLong();
    return out;
}
}

Item Store::item(qint64 id) const
{
    QSqlQuery q = ask(Columns + u"WHERE id = ?"_s, {id});
    return q.next() ? readItem(q) : Item();
}

QList<Item> Store::withUid(const QString &folder, const QString &uid) const
{
    QList<Item> out;
    for (QSqlQuery q = folder.isEmpty() ? ask(Columns + u"WHERE uid = ?"_s, {uid}) : ask(Columns + u"WHERE folder = ? AND uid = ?"_s, {folder, uid}); q.next();)
        out << readItem(q);
    return out;
}

Item Store::withHref(const QString &folder, const QString &href) const
{
    QSqlQuery q = ask(Columns + u"WHERE folder = ? AND href = ?"_s, {folder, href});
    return q.next() ? readItem(q) : Item();
}

QHash<QString, QString> Store::tags(const QString &folder) const
{
    QHash<QString, QString> out;
    for (QSqlQuery q = ask(u"SELECT href, tag FROM items WHERE folder = ? AND href != ''"_s, {folder}); q.next();)
        out.insert(q.value(0).toString(), q.value(1).toString());
    return out;
}

QList<qint64> Store::waiting(const QString &folder) const
{
    return ids(ask(u"SELECT id FROM items WHERE folder = ? AND dirty = 1 AND refused = '' AND theirs = x'' ORDER BY gone, rev"_s, {folder})); // new ones first: what is cut in two is never missing
}

QList<qint64> Store::conflicts() const
{
    return ids(ask(u"SELECT id FROM items WHERE dirty = 1 AND theirs != x''"_s));
}

QList<qint64> Store::refused() const
{
    return ids(ask(u"SELECT id FROM items WHERE refused != ''"_s));
}

int Store::count(const QString &folder) const
{
    QSqlQuery q = folder.isEmpty() ? ask(u"SELECT count(*) FROM items"_s) : ask(u"SELECT count(*) FROM briefs WHERE folder = ? AND brief NOT LIKE '%\"group\":true%'"_s, {folder});
    return q.next() ? q.value(0).toInt() : 0;
}

int Store::unsent(const QString &account) const
{
    QSqlQuery q = ask(u"SELECT count(*) FROM items WHERE dirty = 1 AND folder IN (SELECT id FROM folders WHERE account = ?)"_s, {account});
    return q.next() ? q.value(0).toInt() : 0;
}

qint64 Store::add(Item item)
{
    QSqlQuery q = ask(u"SELECT max(id) FROM items"_s);
    item.id = qMax(q.next() ? q.value(0).toLongLong() : 0, meta(u"lastItem"_s).toLongLong()) + 1; // never again the number of one that is gone
    m_small.meta.insert(u"lastItem"_s, QString::number(item.id)); // written with the rest
    write(item);
    return item.id;
}

void Store::change(Item item)
{
    write(item);
}

void Store::write(const Item &item)
{
    const qint64 rev = meta(u"rev"_s).toLongLong() + 1;
    m_small.meta.insert(u"rev"_s, QString::number(rev));
    // an empty QByteArray would be NULL
    const auto blob = [](const QByteArray &bytes) { return bytes.isNull() ? QByteArray("") : bytes; };
    const auto text = [](const QString &value) { return value.isNull() ? u""_s : value; };
    run(u"INSERT OR REPLACE INTO items VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"_s,
        {item.id, item.folder, text(item.uid), text(item.href), text(item.tag), blob(item.card), blob(item.base), item.dirty, item.gone, rev, text(item.refused), blob(item.theirs), text(item.theirTag), blob(item.kept), item.trying, item.after, sum(item.card, item.base, item.theirs, item.kept)});
    m_touched << item.id;
    const Card card = item.gone ? Card() : Card::one(item.card);
    if (!card) {
        run(u"DELETE FROM briefs WHERE item = ?"_s, {item.id});
        return;
    }
    QString words, numbers;
    for (const Line &line : card.lines) {
        const QByteArray name = line.name();
        static const QByteArrayList spoken{"FN", "N", "NICKNAME", "ORG", "TITLE", "ROLE", "EMAIL", "NOTE", "CATEGORIES", "ADR", "URL", "IMPP", "X-PHONETIC-FIRST-NAME", "X-PHONETIC-LAST-NAME"};
        if (name == "TEL")
            numbers += Contact::digits(line.text().startsWith("tel:"_L1) ? line.text().mid(4) : line.text()) + u' ';
        else if (spoken.contains(name))
            if (const QString flat = Contact::flat(line.fields().join(u' ').left(2000)); !words.contains(flat))
                words += flat + u'\n';
    }
    run(u"INSERT OR REPLACE INTO briefs VALUES(?,?,?,?,?)"_s, {item.id, item.folder, QString::fromUtf8(QJsonDocument(Contact::brief(card)).toJson(QJsonDocument::Compact)), words, numbers});
}

void Store::drop(qint64 id)
{
    run(u"DELETE FROM items WHERE id = ?"_s, {id});
    run(u"DELETE FROM briefs WHERE item = ?"_s, {id});
    m_touched << id;
}

namespace
{
QList<Store::Row> readRows(QSqlQuery q)
{
    QList<Store::Row> out;
    while (q.next())
        if (const QJsonObject brief = QJsonDocument::fromJson(q.value(2).toString().toUtf8()).object(); !brief.value("group"_L1).toBool())
            out << Store::Row{q.value(0).toLongLong(), q.value(1).toString(), brief};
    return out;
}
}

QList<Store::Row> Store::rows() const
{
    return readRows(ask(u"SELECT item, folder, brief FROM briefs ORDER BY item"_s));
}

QList<Store::Row> Store::search(const QString &words) const
{
    const QString base = u"SELECT item, folder, brief FROM briefs WHERE folder IN (SELECT id FROM folders WHERE hidden = 0)"_s;
    QString sql;
    QVariantList values;
    const QStringList all = Contact::flat(words).split(u' ', Qt::SkipEmptyParts);
    for (const QString &word : all.mid(0, 8)) {
        sql += u" AND instr(words, ?)"_s;
        values << word;
    }
    if (values.isEmpty())
        return {};
    // a number: with or without the country, the zero in front, and what is between the digits
    const bool number = std::all_of(words.begin(), words.end(), [](QChar c) { return c.isDigit() || c.isSpace() || u"+-./()"_s.contains(c); });
    if (const QString digits = Contact::digits(words); number && digits.size() >= 3) {
        QStringList ids;
        for (QSqlQuery q = ask(u"SELECT item, numbers FROM briefs WHERE numbers != ''"_s); q.next();) {
            const QStringList has = q.value(1).toString().split(u' ', Qt::SkipEmptyParts);
            if (std::any_of(has.begin(), has.end(), [&](const QString &one) { return one.contains(digits) || (one.size() >= 7 && digits.endsWith(one)); }))
                ids << q.value(0).toString();
        }
        return readRows(ask(base + u" AND ((1"_s + sql + u") OR item IN ("_s + ids.join(u',') + u"))"_s, values));
    }
    return readRows(ask(base + sql, values));
}

QList<qint64> Store::all(const QString &folder) const
{
    return ids(ask(u"SELECT id FROM items WHERE folder = ?"_s, {folder}));
}

QByteArray Store::picture(const QByteArray &key) const
{
    QSqlQuery q = ask(u"SELECT bytes FROM pictures WHERE key = ?"_s, {QString::fromLatin1(key)});
    return q.next() ? q.value(0).toByteArray() : QByteArray();
}

void Store::savePicture(const QByteArray &key, const QByteArray &bytes)
{
    run(u"INSERT OR REPLACE INTO pictures VALUES(?,?)"_s, {QString::fromLatin1(key), bytes});
    run(u"DELETE FROM pictures WHERE rowid IN (SELECT rowid FROM pictures ORDER BY rowid DESC LIMIT -1 OFFSET ?)"_s, {MostPictures});
}

// ---- To undo, also after the service was started again

QDataStream &operator<<(QDataStream &to, const Before &one)
{
    const Item &i = one.item;
    return to << one.id << one.left << i.id << i.folder << i.uid << i.card;
}

QDataStream &operator>>(QDataStream &from, Before &one)
{
    Item &i = one.item;
    return from >> one.id >> one.left >> i.id >> i.folder >> i.uid >> i.card;
}

void Store::save(const Undo &undo, const QList<Before> &before)
{
    QByteArray bytes;
    QDataStream to(&bytes, QIODevice::WriteOnly);
    to.setVersion(QDataStream::Qt_6_9);
    to << before;
    run(u"INSERT INTO undos VALUES(?,?,?,?,?,?)"_s, {undo.token, undo.kind, undo.title.isNull() ? u""_s : undo.title, undo.at, undo.count, bytes});
    m_small.undos.prepend(undo);
    while (m_small.undos.size() > MostUndos) { // the big ones stay longer than a corrected letter
        const auto small = std::find_if(m_small.undos.rbegin(), m_small.undos.rend(), [](const Undo &one) { return one.kind == "add"_L1 || one.kind == "change"_L1; });
        dropUndo(small == m_small.undos.rend() ? m_small.undos.last().token : small->token);
    }
}

QList<Before> Store::undone(const QString &token) const
{
    QList<Before> out;
    if (QSqlQuery q = ask(u"SELECT what FROM undos WHERE token = ?"_s, {token}); q.next()) {
        QDataStream from(q.value(0).toByteArray());
        from.setVersion(QDataStream::Qt_6_9);
        from >> out;
        if (from.status() != QDataStream::Ok)
            out.clear();
    }
    return out;
}

void Store::dropUndo(QString token)
{
    m_small.undos.removeIf([&](const Undo &one) { return one.token == token; });
    run(u"DELETE FROM undos WHERE token = ?"_s, {token});
}

// ---- The rest

void Store::setMeta(const QString &key, const QString &value)
{
    if (m_small.meta.value(key) == value)
        return;
    m_small.meta.insert(key, value);
    run(u"INSERT OR REPLACE INTO meta VALUES(?,?)"_s, {key, value});
}

void Store::notice(const QString &kind, const QJsonObject &what, qint64 at)
{
    const Notice one{QUuid::createUuid().toString(QUuid::Id128).left(12), kind, what, at};
    const QList<Notice> old = m_small.notices;
    for (const Notice &other : old)
        if (other.kind == kind && other.what == what)
            dropNotice(other.id);
    while (m_small.notices.size() >= MostNotices)
        dropNotice(m_small.notices.last().id);
    m_small.notices.prepend(one);
    run(u"INSERT INTO notices VALUES(?,?,?,?)"_s, {one.id, kind, QString::fromUtf8(QJsonDocument(what).toJson(QJsonDocument::Compact)), at});
}

void Store::dropNotice(QString id)
{
    m_small.notices.removeIf([&](const Notice &one) { return one.id == id; });
    run(u"DELETE FROM notices WHERE id = ?"_s, {id});
}
