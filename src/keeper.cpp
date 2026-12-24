// SPDX-License-Identifier: GPL-3.0-or-later
#include "keeper.h"
#include "disk.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
constexpr int MostTogether = 10; // contacts that are the same one

QString uidOf(const Card &card) // the same file has the same ones the next time
{
    const QString uid = card.uid();
    return uid.isEmpty() ? QString::fromLatin1(QCryptographicHash::hash(Contact::essence(card), QCryptographicHash::Sha1).toHex()) : uid.left(500);
}

QString pairOf(QString a, QString b)
{
    if (b < a)
        std::swap(a, b);
    return QString::fromLatin1(QCryptographicHash::hash((a + u'\n' + b).toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QStringList wordsOf(const QString &name)
{
    QStringList out = Contact::flat(name).split(QRegularExpression(u"[\\s,.]+"_s), Qt::SkipEmptyParts);
    out.sort();
    return out;
}
}

Keeper::Keeper(Store *store, Clock *clock, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
{
}

void Keeper::start()
{
    if (!m_store->folders().isEmpty())
        return;
    m_store->begin();
    m_store->save(Folder{u"local"_s, {}, tr("On this computer"), u"local"_s});
    m_store->commit();
}

QJsonObject Keeper::fail(const QString &problem)
{
    m_problem = problem.isEmpty() ? tr("This can't be done.") : problem;
    return {};
}

// ---- Asking

QJsonArray Keeper::books() const
{
    QJsonArray out;
    const QList<Folder> folders = m_store->folders();
    const QString usual = writable({});
    for (const Folder &one : folders)
        out << QJsonObject{{u"id"_s, one.id}, {u"account"_s, one.account}, {u"name"_s, one.name}, {u"readOnly"_s, one.readOnly}, {u"hidden"_s, one.hidden}, {u"state"_s, one.state}, {u"doubt"_s, one.doubt}, {u"contacts"_s, m_store->count(one.id)}, {u"usual"_s, one.id == usual}};
    return out;
}

QString Keeper::writable(const QString &wanted) const
{
    const auto good = [](const Folder *one) { return one && !one->readOnly && one->state != "gone"_L1; };
    for (const QString &id : {wanted, m_store->meta(u"book"_s)})
        if (!id.isEmpty() && good(m_store->folder(id)))
            return id;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (good(&one) && !one.hidden)
            return one.id;
    for (const Folder &one : folders)
        if (good(&one))
            return one.id;
    return {};
}

QJsonObject Keeper::settings() const
{
    return {{u"book"_s, writable({})}, {u"order"_s, m_store->meta(u"order"_s).isEmpty() ? u"first"_s : m_store->meta(u"order"_s)}};
}

void Keeper::setSettings(const QJsonObject &fields)
{
    m_store->begin();
    if (const QString book = fields.value("book"_L1).toString(); m_store->folder(book))
        m_store->setMeta(u"book"_s, book);
    if (const QString order = fields.value("order"_L1).toString(); order == "first"_L1 || order == "last"_L1)
        m_store->setMeta(u"order"_s, order);
    if (!m_store->commit())
        fail(m_store->problem());
}

QString Keeper::whyNot(const Item &item) const
{
    const Folder *folder = m_store->folder(item.folder);
    if (!item.id || item.gone || !folder)
        return tr("This contact isn't there any more.");
    if (folder->readOnly || folder->state == "gone"_L1)
        return tr("This contact can only be read.");
    if (!item.theirs.isEmpty())
        return tr("This contact was changed here and on the server. Choose first which one is right.");
    return {};
}

QJsonArray Keeper::list() const
{
    QJsonArray out;
    QSet<QString> shown;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (!one.hidden)
            shown << one.id;
    const QList<Store::Row> rows = m_store->rows();
    for (const Store::Row &one : rows) {
        if (!shown.contains(one.folder))
            continue;
        QJsonObject row = one.brief;
        row.insert(u"id"_s, one.id);
        row.insert(u"book"_s, one.folder);
        out << row;
    }
    return out;
}

QJsonArray Keeper::search(const QString &words, int most) const
{
    struct Hit { int rank; QString name; QJsonObject row; };
    QList<Hit> hits;
    const QString wanted = Contact::flat(words).simplified();
    const QList<Store::Row> rows = m_store->search(words.left(500));
    for (const Store::Row &one : rows) {
        const QString name = Contact::flat(one.brief.value("name"_L1).toString());
        QJsonObject row = one.brief;
        row.insert(u"id"_s, one.id);
        row.insert(u"book"_s, one.folder);
        hits << Hit{name.startsWith(wanted) ? 0 : name.contains(u' ' + wanted) ? 1 : name.contains(wanted) ? 2 : 3, name, row};
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.rank != b.rank ? a.rank < b.rank : a.name < b.name; });
    QJsonArray out;
    for (const Hit &one : hits.mid(0, most))
        out << one.row;
    return out;
}

QJsonObject Keeper::contact(qint64 id) const
{
    const Item item = m_store->item(id);
    const Card card = Card::one(item.card);
    const Folder *folder = m_store->folder(item.folder);
    if (!item.id || item.gone || !card || !folder)
        return {};
    QJsonObject out = Contact::read(card);
    QJsonArray here;
    if (const Card kept = Card::one(item.kept); kept)
        for (const Line &line : kept.lines)
            if (const QString name = QString::fromUtf8(line.name()); !name.startsWith("X-AB"_L1) && !here.contains(name))
                here << name;
    const Contact::Photo is = Contact::photo(card);
    out.insert(u"id"_s, id);
    out.insert(u"book"_s, item.folder);
    out.insert(u"readOnly"_s, !whyNot(item).isEmpty());
    out.insert(u"conflict"_s, !item.theirs.isEmpty());
    out.insert(u"onlyHere"_s, here); // what the server doesn't keep
    if (!is.url.isEmpty() && !m_store->picture(out.value("photo"_L1).toString().toLatin1()).isEmpty())
        out.remove(u"photoAt"_s); // it was brought already
    return out;
}

Contact::Photo Keeper::photo(qint64 id) const
{
    const Card card = Card::one(m_store->item(id).card);
    Contact::Photo out = Contact::photo(card);
    if (!out.url.isEmpty())
        out.bytes = m_store->picture(Contact::brief(card).value("photo"_L1).toString().toLatin1());
    return out;
}

void Keeper::keepPicture(qint64 id, const QByteArray &bytes)
{
    m_store->begin();
    m_store->savePicture(Contact::brief(Card::one(m_store->item(id).card)).value("photo"_L1).toString().toLatin1(), bytes);
    if (!m_store->commit())
        fail(m_store->problem());
}

QJsonArray Keeper::birthdays(const QDate &from, const QDate &to) const
{
    if (!from.isValid() || !to.isValid() || to < from || from.daysTo(to) > 800)
        return {};
    QList<QPair<QDate, QJsonObject>> all;
    const QJsonArray rows = list();
    for (const auto &one : rows) {
        const Contact::Day day = Contact::Day::read(one["birthday"_L1].toString());
        if (!day.valid())
            continue;
        for (int year = from.year(); year <= to.year(); ++year) {
            const QDate date = day.in(year);
            if (date < from || date > to || (day.year && year < day.year))
                continue;
            QJsonObject row{{u"id"_s, one["id"_L1]}, {u"name"_s, one["name"_L1]}, {u"date"_s, date.toString(Qt::ISODate)}, {u"photo"_s, one["photo"_L1].toString()}};
            if (day.year)
                row.insert(u"age"_s, year - day.year);
            if (day.month == 2 && day.day == 29)
                row.insert(u"leap"_s, true);
            all.append({date, row});
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QJsonArray out;
    for (const auto &[date, row] : std::as_const(all))
        out << row;
    return out;
}

QJsonArray Keeper::conflicts() const
{
    QJsonArray out;
    const QList<qint64> ids = m_store->conflicts();
    for (const qint64 id : ids) {
        const Item item = m_store->item(id);
        const Card mine = Card::one(item.card), theirs = Card::one(item.theirs);
        out << QJsonObject{{u"id"_s, id}, {u"book"_s, item.folder}, {u"name"_s, Contact::name(mine)}, {u"mine"_s, Contact::read(mine)}, {u"theirs"_s, Contact::read(theirs)}};
    }
    return out;
}

QJsonArray Keeper::refused() const
{
    QJsonArray out;
    const QList<qint64> ids = m_store->refused();
    for (const qint64 id : ids) {
        const Item item = m_store->item(id);
        out << QJsonObject{{u"id"_s, id}, {u"book"_s, item.folder}, {u"name"_s, Contact::name(Card::one(item.card))}, {u"gone"_s, item.gone}, {u"problem"_s, item.refused}};
    }
    return out;
}

QJsonArray Keeper::undos() const
{
    QJsonArray out;
    const QList<Store::Undo> all = m_store->undos();
    for (const Store::Undo &one : all)
        if (one.kind == "merge"_L1 || one.kind == "remove"_L1 || one.kind == "import"_L1)
            out << QJsonObject{{u"token"_s, one.token}, {u"kind"_s, one.kind}, {u"title"_s, one.title}, {u"at"_s, one.at}, {u"count"_s, one.count}};
    return out;
}

// ---- Changing

// Remember what the server had, for the next synchronization.
void Keeper::touch(Item &item, const Card &card) const
{
    const Folder *folder = m_store->folder(item.folder);
    if (folder && folder->kind == "dav"_L1) {
        if (!item.dirty && !item.href.isEmpty())
            item.base = item.card;
        item.dirty = true;
        item.refused.clear();
    }
    item.gone = !card;
    item.after = 0;
    if (card)
        item.card = card.bytes();
}

void Keeper::add(const QString &book, Card card, QList<Before> *before, qint64 *id)
{
    const Folder *folder = m_store->folder(book);
    const Account *account = folder ? m_store->account(folder->account) : nullptr;
    if (account)
        card = Contact::forServer(card, account->kind == "google"_L1);
    Item item{0, book, card.uid()};
    touch(item, card);
    const qint64 fresh = m_store->add(item);
    *before << Before{fresh, {}, {}};
    if (id)
        *id = fresh;
}

void Keeper::finish(const QString &kind, const QString &title, QList<Before> before, QString *token)
{
    const QString name = QUuid::createUuid().toString(QUuid::Id128).left(12);
    if (kind != "import"_L1) // to see if somebody changes them after this
        for (Before &one : before)
            if (const Item now = m_store->item(one.id); now.id && !now.gone)
                one.left = QCryptographicHash::hash(Contact::essence(Card::one(now.card)), QCryptographicHash::Sha1);
    m_store->save(Store::Undo{name, kind, title.left(200), m_clock->wall(), int(before.size())}, before);
    if (!m_store->commit()) {
        fail(m_store->problem());
        return;
    }
    *token = name;
}

QJsonObject Keeper::save(const QJsonObject &fields)
{
    const qint64 id = fields.value("id"_L1).toInteger();
    const QString book = fields.value("book"_L1).toString();
    QString problem, token;
    QList<Before> before;
    if (!id) {
        const QString to = writable(book);
        if (to.isEmpty() || (!book.isEmpty() && to != book))
            return fail(tr("This address book can't be changed."));
        const Card card = Contact::create(fields, &problem);
        if (!card)
            return fail(problem);
        m_store->begin();
        qint64 fresh = 0;
        add(to, card, &before, &fresh);
        finish(u"add"_s, Contact::name(card), before, &token);
        return token.isEmpty() ? QJsonObject() : QJsonObject{{u"id"_s, fresh}, {u"undo"_s, token}};
    }
    Item item = m_store->item(id);
    if (const QString why = whyNot(item); !why.isEmpty())
        return fail(why);
    const Item was = item;
    bool clash = false;
    const Card old = Card::one(item.card), card = Contact::change(old, fields, &problem, &clash);
    if (clash)
        return {{u"clash"_s, true}};
    if (!card)
        return fail(problem);
    if (Contact::name(card).isEmpty())
        return fail(tr("A contact needs a name, a company, a number or an address."));
    const bool moves = !book.isEmpty() && book != item.folder;
    if (moves && writable(book) != book)
        return fail(tr("This address book can't be changed."));
    if (!moves && card.bytes() == old.bytes())
        return {{u"id"_s, id}};
    m_store->begin();
    qint64 shown = id;
    before << Before{id, was, {}};
    if (moves) { // the new one first, and the old one only goes when that one arrived
        add(book, card, &before, &shown);
        touch(item, {});
        item.after = shown;
        m_store->folder(item.folder)->kind == "dav"_L1 ? m_store->change(item) : m_store->drop(id);
    } else {
        touch(item, card);
        m_store->change(item);
    }
    finish(moves ? u"move"_s : u"change"_s, Contact::name(card), before, &token);
    return token.isEmpty() ? QJsonObject() : QJsonObject{{u"id"_s, shown}, {u"undo"_s, token}};
}

QJsonObject Keeper::remove(const QList<qint64> &ids)
{
    QList<Item> items;
    for (const qint64 id : ids) {
        items << m_store->item(id);
        if (const QString why = whyNot(items.last()); !why.isEmpty())
            return fail(why);
    }
    if (items.isEmpty())
        return fail({});
    m_store->begin();
    QList<Before> before;
    for (Item &item : items) {
        before << Before{item.id, item, {}};
        touch(item, {});
        m_store->folder(item.folder)->kind == "dav"_L1 ? m_store->change(item) : m_store->drop(item.id); // also when the server never had it: it can be on the way
    }
    QString token;
    finish(u"remove"_s, Contact::name(Card::one(before.first().item.card)), before, &token);
    return token.isEmpty() ? QJsonObject() : QJsonObject{{u"undo"_s, token}};
}

QJsonObject Keeper::merge(const QList<qint64> &ids, bool look)
{
    if (ids.size() < 2 || ids.size() > MostTogether || QSet<qint64>(ids.begin(), ids.end()).size() != ids.size())
        return fail(tr("Choose from 2 to %1 contacts.").arg(MostTogether));
    QList<Item> items;
    QList<Card> cards;
    for (const qint64 id : ids) {
        items << m_store->item(id);
        if (const QString why = whyNot(items.last()); !why.isEmpty())
            return fail(why);
        Card card = Card::one(items.last().card);
        if (const Contact::Photo is = Contact::photo(card); !is.url.isEmpty()) // it goes along, as the address belongs to a contact that goes away
            if (const QByteArray bytes = m_store->picture(Contact::brief(card).value("photo"_L1).toString().toLatin1()); !bytes.isEmpty() && cards.size())
                card.set({card.version == "4.0" ? "PHOTO:data:image/jpeg;base64," + bytes.toBase64() : "PHOTO;ENCODING=b;TYPE=JPEG:" + bytes.toBase64()});
        cards << card;
    }
    const Card all = Contact::merge(cards);
    if (look)
        return {{u"contact"_s, Contact::read(all)}};
    m_store->begin();
    QList<Before> before;
    for (qsizetype i = 0; i < items.size(); ++i) {
        Item item = items[i];
        before << Before{item.id, item, {}};
        touch(item, i ? Card() : all);
        item.after = i ? ids.first() : 0;
        i && m_store->folder(item.folder)->kind != "dav"_L1 ? m_store->drop(item.id) : m_store->change(item);
    }
    QString token;
    finish(u"merge"_s, Contact::name(all), before, &token);
    return token.isEmpty() ? QJsonObject() : QJsonObject{{u"id"_s, ids.first()}, {u"undo"_s, token}};
}

QJsonObject Keeper::undo(const QString &token, bool force)
{
    const QList<Before> before = m_store->undone(token);
    if (before.isEmpty())
        return fail(tr("It is too late to undo this."));
    for (const Before &one : before)
        if (const Item now = m_store->item(one.id); !now.theirs.isEmpty())
            return fail(whyNot(now));
    if (!force)
        for (const Before &one : before)
            if (const Item now = m_store->item(one.id); now.id && !now.gone && !one.left.isEmpty() && QCryptographicHash::hash(Contact::essence(Card::one(now.card)), QCryptographicHash::Sha1) != one.left)
                return {{u"changed"_s, Contact::name(Card::one(now.card))}};
    m_store->begin();
    for (const Before &one : before) {
        Item now = m_store->item(one.id);
        const Folder *folder = m_store->folder(now.id ? now.folder : one.item.folder);
        if (!folder && one.item.id) // its book was taken away
            folder = m_store->folder(writable({}));
        if (!folder)
            continue;
        if (!one.item.id) { // it was new
            if (!now.id)
                continue;
            touch(now, {});
            folder->kind == "dav"_L1 ? m_store->change(now) : m_store->drop(now.id);
        } else if (now.id) {
            Card card = Card::one(one.item.card);
            if (const QString uid = Card::one(now.card).uid(); !uid.isEmpty() && !now.href.isEmpty() && uid != card.uid())
                card = Contact::withUid(card, uid); // the server gave it another one in the meantime
            touch(now, card);
            m_store->change(now);
        } else { // the server was told already, or it was only here
            Item again{0, folder->id, one.item.uid};
            touch(again, Card::one(one.item.card));
            m_store->add(again);
        }
    }
    m_store->dropUndo(token);
    if (!m_store->commit())
        return fail(m_store->problem());
    return {{u"done"_s, true}};
}

// ---- The same one twice?

void Keeper::apart(const QList<qint64> &ids)
{
    QStringList uids;
    for (const qint64 id : ids.mid(0, MostTogether))
        uids << m_store->item(id).uid;
    m_store->begin();
    for (qsizetype i = 0; i < uids.size(); ++i)
        for (qsizetype j = i + 1; j < uids.size(); ++j)
            m_store->setMeta(u"apart/"_s + pairOf(uids[i], uids[j]), u"1"_s);
    if (!m_store->commit())
        fail(m_store->problem());
}

QJsonArray Keeper::duplicates() const
{
    struct One { qint64 id; QString name; QStringList words, phones, emails; };
    QList<One> all;
    const QList<Folder> folders = m_store->folders();
    QSet<QString> open;
    for (const Folder &one : folders)
        if (!one.readOnly && !one.hidden && one.state != "gone"_L1)
            open << one.id;
    const QSet<qint64> waits = [&] { const QList<qint64> ids = m_store->conflicts(); return QSet<qint64>(ids.begin(), ids.end()); }();
    const QList<Store::Row> rows = m_store->rows();
    for (const Store::Row &row : rows) {
        if (!open.contains(row.folder) || waits.contains(row.id))
            continue;
        One one{row.id, row.brief.value("name"_L1).toString(), {}, {}, {}};
        one.words = wordsOf(one.name);
        const QJsonArray phones = row.brief.value("phones"_L1).toArray(), emails = row.brief.value("emails"_L1).toArray();
        for (const auto &value : phones)
            if (const QString digits = Contact::digits(value["value"_L1].toString()); digits.size() >= 7)
                one.phones << digits;
        for (const auto &value : emails)
            one.emails << value["value"_L1].toString().toCaseFolded().trimmed();
        all << one;
    }
    // each with the first of those that have something in common: never all against all
    QList<int> parent(all.size());
    for (int i = 0; i < parent.size(); ++i)
        parent[i] = i;
    const auto root = [&](int i) {
        while (parent[i] != i)
            i = parent[i] = parent[parent[i]];
        return i;
    };
    QHash<int, QString> why;
    const auto together = [&](int a, int b, const QString &reason) {
        if (root(a) == root(b))
            return;
        const QString a_uid = m_store->item(all[a].id).uid, b_uid = m_store->item(all[b].id).uid;
        if (!m_store->meta(u"apart/"_s + pairOf(a_uid, b_uid)).isEmpty())
            return;
        const int to = root(a), from = root(b);
        parent[from] = to;
        if (!why.contains(to))
            why.insert(to, why.value(from, reason));
    };
    const auto related = [&](const One &a, const One &b) { // a number or an address can be of a family or of a company
        const auto isPerson = [](const One &one) { return !one.words.isEmpty() && !one.name.contains(u'@') && Contact::digits(one.name).size() < 5; };
        return !isPerson(a) || !isPerson(b) || std::any_of(a.words.begin(), a.words.end(), [&](const QString &word) { return word.size() > 1 && b.words.contains(word); });
    };
    QHash<QString, QList<int>> names, phones, emails;
    for (int i = 0; i < all.size(); ++i) {
        if (!all[i].words.isEmpty())
            names[all[i].words.join(u' ')] << i;
        for (const QString &one : std::as_const(all[i].phones))
            phones[one.right(7)] << i;
        for (const QString &one : std::as_const(all[i].emails))
            emails[one] << i;
    }
    const auto look = [&](const QHash<QString, QList<int>> &groups, const QString &reason, const auto &same) {
        for (const QList<int> &group : groups) {
            if (group.size() < 2 || group.size() > 50) // the number of a big company
                continue;
            for (qsizetype i = 0; i < group.size(); ++i)
                for (qsizetype j = i + 1; j < group.size(); ++j)
                    if (group[i] != group[j] && same(all[group[i]], all[group[j]]))
                        together(group[i], group[j], reason);
        }
    };
    look(emails, u"email"_s, related);
    look(phones, u"phone"_s, [&](const One &a, const One &b) {
        return related(a, b) && std::any_of(a.phones.begin(), a.phones.end(), [&](const QString &one) { return std::any_of(b.phones.begin(), b.phones.end(), [&](const QString &two) { return Contact::samePhone(one, two); }); });
    });
    look(names, u"name"_s, [](const One &, const One &) { return true; });
    QMap<int, QJsonArray> groups;
    for (int i = 0; i < all.size(); ++i)
        if (groups[root(i)].size() < MostTogether)
            groups[root(i)] << all[i].id;
    QJsonArray out;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        if (it->size() > 1)
            out << QJsonObject{{u"ids"_s, *it}, {u"why"_s, why.value(it.key())}};
    return out;
}

// ---- Books and the rest

QString Keeper::saveBook(const QJsonObject &fields)
{
    const QString id = fields.value("id"_L1).toString();
    Folder folder;
    if (const Folder *known = m_store->folder(id)) {
        folder = *known;
    } else if (id.isEmpty()) {
        folder.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
        folder.kind = u"local"_s;
    } else {
        fail(tr("This address book isn't there any more."));
        return {};
    }
    if (const QString name = fields.value("name"_L1).toString().simplified().left(100); !name.isEmpty() && folder.kind != "dav"_L1) // of the server there
        folder.name = name;
    if (folder.name.isEmpty()) {
        fail(tr("An address book needs a name."));
        return {};
    }
    if (fields.contains("hidden"_L1))
        folder.hidden = fields.value("hidden"_L1).toBool();
    m_store->begin();
    m_store->save(folder);
    if (!m_store->commit()) {
        fail(m_store->problem());
        return {};
    }
    return folder.id;
}

void Keeper::removeBook(const QString &id)
{
    const Folder *folder = m_store->folder(id);
    if (!folder)
        return;
    if (folder->kind != "local"_L1 && folder->state != "gone"_L1) {
        fail(tr("This address book is on a server. Hide it, or remove the account."));
        return;
    }
    if (m_store->count(id) && !m_store->snapshot(u"before-removal"_s)) {
        fail(tr("There is no room for a copy of it, so it wasn't removed."));
        return;
    }
    m_store->begin();
    m_store->dropFolder(id);
    if (!m_store->commit())
        fail(m_store->problem());
    start(); // never without one
}

void Keeper::clearNotice(const QString &id)
{
    m_store->begin();
    const QList<Store::Notice> all = m_store->notices();
    for (const Store::Notice &one : all)
        if (id.isEmpty() || one.id == id)
            m_store->dropNotice(one.id);
    if (!m_store->commit())
        fail(m_store->problem());
}

void Keeper::retry(qint64 id)
{
    m_store->begin();
    if (Item item = m_store->item(id); item.id && !item.refused.isEmpty()) {
        item.refused.clear();
        m_store->change(item);
    }
    if (!m_store->commit())
        fail(m_store->problem());
}

// ---- Files

Card::Read Keeper::readFile(const QString &path)
{
    QFile file(path);
    const QFileInfo info(path);
    if (!info.isFile()) // and not a pipe or a device, which never ends
        return {{}, 0, tr("There is no file %1.").arg(path)};
    if (!file.open(QIODevice::ReadOnly))
        return {{}, 0, file.errorString()};
    return Card::read(file.read(Card::MostBytes + 1));
}

QJsonObject Keeper::look(const Card::Read &file, const QString &book) const
{
    int fresh = 0, same = 0, changed = 0;
    for (const Card &one : file.cards) {
        const QList<Item> there = m_store->withUid(book, uidOf(one));
        const auto it = std::find_if(there.begin(), there.end(), [](const Item &item) { return !item.gone; });
        if (it == there.end())
            ++fresh;
        else
            Contact::essence(Card::one(it->card)) == Contact::essence(Contact::withUid(one, uidOf(one))) ? ++same : ++changed;
    }
    return {{u"contacts"_s, file.cards.size()}, {u"fresh"_s, fresh}, {u"same"_s, same}, {u"changed"_s, changed}, {u"bad"_s, file.bad}, {u"problem"_s, file.problem}};
}

void Keeper::take(const std::shared_ptr<Card::Read> &file, const QString &book, bool update, const std::function<void(const QJsonObject &)> &then)
{
    struct Work {
        qsizetype next = 0;
        int added = 0, updated = 0, kept = 0;
        QList<Before> before;
        QSet<QString> seen; // in this file
    };
    const auto work = std::make_shared<Work>();
    const auto step = std::make_shared<std::function<void()>>();
    if (writable(book) != book)
        return then({{u"problem"_s, tr("This address book can't be changed.")}});
    if (m_store->count({}) && !m_store->snapshot(u"before-import"_s))
        return then({{u"problem"_s, tr("There is no room for a copy of the contacts, so nothing was imported.")}});
    *step = [=, this] {
        const auto done = [&](const QString &problem) {
            QJsonObject out{{u"added"_s, work->added}, {u"updated"_s, work->updated}, {u"kept"_s, work->kept}, {u"bad"_s, file->bad}, {u"problem"_s, problem}};
            if (!work->before.isEmpty()) {
                QString token;
                m_store->begin();
                finish(u"import"_s, {}, work->before, &token);
                out.insert(u"undo"_s, token);
            }
            then(out);
            QMetaObject::invokeMethod(this, [step] { *step = {}; }, Qt::QueuedConnection); // it holds itself
        };
        if (writable(book) != book)
            return done(tr("This address book isn't there any more."));
        const Work was = *work;
        m_store->begin();
        QElapsedTimer spent;
        spent.start();
        for (; work->next < file->cards.size() && spent.elapsed() < 40; ++work->next) {
            Card card = file->cards[work->next];
            QString uid = uidOf(card);
            QList<Item> there = m_store->withUid(book, uid);
            if (work->seen.contains(uid)) { // twice in this file: the same one, or a program that doesn't know what a UID is
                if (std::any_of(there.begin(), there.end(), [&](const Item &item) { return Contact::essence(Card::one(item.card)) == Contact::essence(Contact::withUid(card, uid)); })) {
                    ++work->kept;
                    continue;
                }
                uid += u'-' + QString::fromLatin1(QCryptographicHash::hash(Contact::essence(card), QCryptographicHash::Sha1).toHex().left(12));
                there = m_store->withUid(book, uid);
            }
            work->seen << uid;
            card = Contact::withUid(card, uid);
            if (there.isEmpty()) {
                add(book, card, &work->before);
                ++work->added;
                continue;
            }
            Item item = there.first();
            const bool same = !item.gone && Contact::essence(Card::one(item.card)) == Contact::essence(card);
            if (same || !item.theirs.isEmpty() || (!item.gone && !update)) {
                ++work->kept;
                continue;
            }
            work->before << Before{item.id, item, {}};
            if (!m_store->folder(book)->account.isEmpty())
                card = Contact::forServer(card, m_store->account(m_store->folder(book)->account)->kind == "google"_L1);
            touch(item, card);
            m_store->change(item);
            ++work->updated;
        }
        if (!m_store->commit()) {
            const QString problem = m_store->problem();
            *work = was;
            return done(problem);
        }
        if (work->next >= file->cards.size())
            return done(file->problem);
        QMetaObject::invokeMethod(this, [step] { (*step)(); }, Qt::QueuedConnection);
    };
    (*step)();
}

int Keeper::write(const QString &path, const QString &book, const QList<qint64> &ids)
{
    QByteArray out;
    int count = 0;
    QList<qint64> all = ids;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (ids.isEmpty() && (book.isEmpty() || one.id == book))
            all << m_store->all(one.id);
    for (const qint64 id : std::as_const(all))
        if (const Item item = m_store->item(id); item.id && !item.gone) {
            out += item.card;
            ++count;
        }
    QString problem;
    if (!Disk::write(path, out, &problem)) {
        fail(problem);
        return -1;
    }
    return count;
}
