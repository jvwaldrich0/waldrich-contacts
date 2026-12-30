// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QRandomGenerator>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
constexpr int Batch = 50;
constexpr qint64 Every = 15 * Sync::Minute, Rediscover = 14 * 24 * 60 * Sync::Minute, Longest = 60 * Sync::Minute;

// The same file has one name, however a server writes it: %7E and ~, %2f and %2F.
QString path(const QUrl &url)
{
    const QByteArray from = url.path(QUrl::FullyEncoded).toLatin1();
    QByteArray out;
    for (qsizetype i = 0; i < from.size(); ++i) {
        if (from[i] == '%' && i + 2 < from.size()) {
            const char c = char(from.mid(i + 1, 2).toInt(nullptr, 16));
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c && strchr("-._~@:!$&'()*+,;=", c)))
                out += c;
            else
                out += from.mid(i, 3).toUpper();
            i += 2;
        } else {
            out += from[i];
        }
    }
    return QString::fromLatin1(out);
}

QString fileName(const QString &uid)
{
    const bool simple = !uid.isEmpty() && uid.size() < 100 && !uid.startsWith(u'.') && std::all_of(uid.begin(), uid.end(), [](QChar c) { return c.unicode() < 128 && (c.isLetterOrNumber() || c == u'-' || c == u'_' || c == u'.'); });
    return (simple ? uid : QString::fromLatin1(QCryptographicHash::hash(uid.toUtf8(), QCryptographicHash::Sha1).toHex())) + u".vcf"_s;
}

QString titleOf(const QByteArray &card)
{
    return Contact::name(Card::one(card)).left(200);
}

Card with(const QByteArray &server, const QByteArray &kept) // what it has, and what it left out
{
    Card card = Card::one(server);
    if (card && !kept.isEmpty())
        Contact::append(card, Contact::missing(card, Card::one(kept)));
    return card;
}
}

Sync::Sync(Store *store, Clock *clock, Secrets *secrets, const Google::Places &places, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_clock(clock)
    , m_secrets(secrets)
    , m_google(places)
{
    connect(store, &Store::itemsChanged, this, [this](const QList<qint64> &) {
        if (!m_mine)
            later();
    });
}

Sync::~Sync()
{
    m_sign = {};
    m_adding.clear();
    m_runs.clear();
}

void Sync::start()
{
    const QList<Account> accounts = m_store->accounts();
    for (const Account &one : accounts) {
        Run &run = m_runs[one.id];
        run.status.last = m_store->meta(u"synced/"_s + one.id).toLongLong();
        run.next = m_clock->boot() + 3 * Second; // the network comes a little after the session
    }
    Q_EMIT changed();
}

qint64 Sync::next() const
{
    qint64 out = 0;
    for (const auto &[id, run] : m_runs)
        if (run.next && !run.task.running())
            out = out ? qMin(out, run.next) : run.next;
    return out;
}

void Sync::check()
{
    const qint64 now = m_clock->boot();
    QStringList due;
    for (const auto &[id, run] : m_runs)
        if (run.next && run.next <= now && !run.task.running())
            due << id;
    for (const QString &id : std::as_const(due))
        begin(id);
}

void Sync::now(const QString &account)
{
    QStringList all;
    for (auto &[id, run] : m_runs)
        if (account.isEmpty() || id == account) {
            run.failures = 0;
            run.again = run.task.running();
            all << id;
        }
    for (const QString &id : std::as_const(all))
        begin(id);
}

// Something was changed here: tell the servers soon.
void Sync::later()
{
    bool any = false;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &folder : folders) {
        const auto it = m_runs.find(folder.account);
        if (folder.kind != "dav"_L1 || it == m_runs.end() || m_store->waiting(folder.id).isEmpty())
            continue;
        Run &run = it->second;
        any = true;
        if (run.task.running())
            run.again = true;
        else
            run.next = qMin(run.next ? run.next : std::numeric_limits<qint64>::max(), m_clock->boot() + 2 * Second);
    }
    if (any)
        Q_EMIT changed();
}

Sync::Status Sync::status(const QString &account) const
{
    const auto it = m_runs.find(account);
    return it == m_runs.end() ? Status() : it->second.status;
}

bool Sync::save()
{
    m_mine = true;
    const bool ok = m_store->commit();
    m_mine = false;
    if (!ok)
        qWarning("What came from the server couldn't be written: %s", qPrintable(m_store->problem()));
    return ok;
}

void Sync::told(const QString &kind, const QJsonObject &what)
{
    m_store->notice(kind, what, m_clock->wall());
}

void Sync::begin(const QString &id)
{
    Run &run = m_runs[id];
    const Account *account = m_store->account(id);
    if (run.task.running() || !account)
        return;
    run.again = false;
    run.wait = run.code = 0;
    run.off = false;
    run.problem.clear();
    run.before = run.status;
    run.status.state = u"syncing"_s;
    run.task = whole(id);
    run.task.start();
    Q_EMIT changed();
}

void Sync::finish(const QString &id, bool ok)
{
    Run &run = m_runs[id];
    const Account *account = m_store->account(id);
    if (!account)
        return;
    const qint64 boot = m_clock->boot();
    if (ok) {
        run.failures = 0;
        run.status = {u"fine"_s, {}, m_clock->wall(), {}};
        run.next = boot + Every + QRandomGenerator::global()->bounded(Every / 10); // not all of them at once
        if (run.again && ++run.laps <= 5) // a server that never agrees isn't asked for ever
            run.next = boot + 2 * Second;
        else
            run.laps = 0;
        if (m_clock->wall() - m_store->meta(u"synced/"_s + id).toLongLong() > 10 * Minute || m_clock->wall() < m_store->meta(u"synced/"_s + id).toLongLong()) { // not a write each time
            m_store->begin();
            m_store->setMeta(u"synced/"_s + id, QString::number(run.status.last));
            save();
        }
    } else if (run.code == 401 && account->kind == "google"_L1 && boot - run.asked > Minute) { // what lets it in lasts an hour, or less
        run.until = 0;
        run.status = run.before;
        run.next = boot + Second;
    } else {
        ++run.failures;
        run.status.state = run.code == 401 ? u"password"_s : run.code == 0 ? u"offline"_s : u"error"_s;
        run.status.problem = run.problem;
        run.status.page = run.off ? run.project : QString();
        // an account can be closed after many wrong passwords
        const qint64 wait = run.code == 401 ? Longest : qMin(Longest, Minute << qMin(run.failures - 1, 6));
        run.next = boot + qMax(wait, run.wait * Second);
    }
    QMetaObject::invokeMethod(this, &Sync::changed, Qt::QueuedConnection); // it isn't over until then
}

bool Sync::failed(Run &run, const Dav::Answer &answer)
{
    if (answer.ok())
        return false;
    run.code = answer.code;
    run.off = answer.off;
    run.problem = answer.problem;
    run.wait = qMax(run.wait, answer.wait);
    return true;
}

bool Sync::written(Run &run, bool ok)
{
    if (!ok) {
        run.code = 1; // not the fault of the server
        run.problem = tr("It couldn't be written to the disk: %1").arg(m_store->problem());
    }
    return ok;
}

QUrl Sync::server(const QString &id) const
{
    const Folder *folder = m_store->folder(id);
    return folder ? QUrl(folder->href) : QUrl();
}

// ---- One round of an account

Task<bool> Sync::whole(QString id)
{
    Run &run = m_runs[id];
    const bool google = m_store->account(id)->kind == "google"_L1;
    if (google) {
        if (!co_await enter(id)) {
            finish(id, false);
            co_return false;
        }
    } else if (!run.ready) {
        const auto [password, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(id, then); });
        const Account *account = m_store->account(id);
        if (!account || !problem.isEmpty() || password.isEmpty()) {
            run.code = 401;
            run.problem = problem.isEmpty() ? tr("There is no password for it in the keyring.") : problem;
            finish(id, false);
            co_return false;
        }
        run.dav = std::make_unique<Dav>(Dav::Contacts);
        run.dav->setServer(QUrl(account->home), account->user, password, account->plain);
        run.ready = true;
    }
    QString home = m_store->account(id)->home;
    if (google && (!run.found || m_clock->boot() - run.found > Rediscover)) { // Google wants to be asked where they are, again and again
        const auto [where, all, answer] = co_await Reply<QString, QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->discover(then); });
        if (failed(run, answer)) {
            finish(id, false);
            co_return false;
        }
        run.found = m_clock->boot();
        if (Account account = *m_store->account(id); where != home) {
            m_store->begin();
            account.home = home = where;
            m_store->save(account);
            save();
        }
    }
    const auto [found, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->folders(home, then); });
    if (failed(run, answer)) {
        if (answer.code == 401)
            run.ready = false; // the password is read again the next time
        run.found = 0;
        finish(id, false);
        co_return false;
    }
    bool fine = true;
    // which books there are
    m_store->begin();
    QHash<QString, Folder> known;
    const QList<Folder> folders = m_store->folders();
    for (const Folder &one : folders)
        if (one.account == id)
            known.insert(path(QUrl(one.href)), one);
    struct Work { QString folder, token, tag; };
    QList<Work> work;
    for (const Dav::File &one : found) {
        const QString at = path(QUrl(one.href));
        QString key = at;
        if (!known.contains(at) && google && known.size() == 1 && found.size() == 1) // it has only one, and moved it
            key = known.cbegin().key();
        const bool fresh = !known.contains(key);
        Folder folder = known.take(key);
        const Folder before = folder;
        if (fresh)
            folder = {QUuid::createUuid().toString(QUuid::Id128).left(12), id, {}, u"dav"_s, one.href};
        if (key != at) {
            folder.href = one.href;
            folder.token.clear();
            folder.tag.clear();
        }
        folder.name = one.name.isEmpty() ? QUrl(one.href).path().section(u'/', -1, -1, QString::SectionSkipEmpty) : one.name.left(100);
        folder.readOnly = !one.writable;
        if (folder.state == "gone"_L1)
            folder.state.clear();
        if (fresh || folder.name != before.name || folder.readOnly != before.readOnly || folder.state != before.state || folder.href != before.href)
            m_store->save(folder);
        work << Work{folder.id, one.syncToken, one.changeTag};
    }
    for (Folder folder : std::as_const(known)) // what we have of it stays: it can be a mistake, and there can be changes that the server never saw
        if (folder.state != "gone"_L1) {
            folder.state = u"gone"_s;
            m_store->save(folder);
            told(u"folder"_s, {{u"name"_s, folder.name}});
        }
    if (!written(run, save())) {
        finish(id, false);
        co_return false;
    }

    for (const Work &one : std::as_const(work)) {
        // First what was changed here, as nothing is lost by it: the server says no when it has another change. Google can't say that
        // of a new one, so there it is looked first if one that was sent before arrived.
        const bool before = google && !m_store->waiting(one.folder).isEmpty();
        bool pulled = !before || co_await pull(id, one.folder, one.token, one.tag);
        if (!pulled && run.stop()) {
            fine = false;
            break;
        }
        const bool pushed = pulled && co_await push(id, one.folder);
        if (!pushed && run.stop()) {
            fine = false;
            break;
        }
        if (!before)
            pulled = co_await pull(id, one.folder, one.token, one.tag);
        fine = fine && pushed && pulled;
        if (!pulled && run.stop())
            break; // else only this one has a problem
    }
    finish(id, fine);
    co_return fine;
}

// Lets this program in at Google for an hour, with what the person allowed once.
Task<bool> Sync::enter(QString id)
{
    Run &run = m_runs[id];
    if (!run.access.isEmpty() && m_clock->boot() < run.until)
        co_return true;
    run.asked = m_clock->boot();
    const auto [kept, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(id, then); });
    const QJsonObject all = QJsonDocument::fromJson(kept.toUtf8()).object();
    const QString token = all.value("token"_L1).toString();
    if (!problem.isEmpty() || token.isEmpty()) {
        run.code = 401;
        run.problem = problem.isEmpty() ? tr("The sign-in isn't in the keyring any more. Sign in again.") : problem;
        co_return false;
    }
    const auto [grant] = co_await Reply<Google::Grant>([&](auto then) { m_google.refresh({all.value("client"_L1).toString(), all.value("secret"_L1).toString(), {}}, token, then); });
    if (failed(run, grant.answer))
        co_return false;
    if (!grant.refresh.isEmpty() && grant.refresh != token) { // it gave another one for the next time
        QJsonObject now = all;
        now["token"_L1] = grant.refresh;
        const Account *account = m_store->account(id);
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(id, u"Waldrich Contacts: "_s + (account ? account->name : QString()), QString::fromUtf8(QJsonDocument(now).toJson(QJsonDocument::Compact)), then); });
        if (!refused.isEmpty())
            qWarning("The keyring didn't take the new sign-in: %s", qPrintable(refused));
    }
    run.access = grant.access;
    run.project = Google::enable(all.value("client"_L1).toString()).toString();
    run.until = run.asked + qMax(0, grant.lasts - 60) * Second;
    run.dav = std::make_unique<Dav>(Dav::Contacts);
    run.dav->setToken(m_google.home(), run.access, &Google::judge);
    co_return true;
}

bool Sync::atGoogle(const QString &id) const
{
    const Folder *folder = m_store->folder(id);
    const Account *account = folder ? m_store->account(folder->account) : nullptr;
    return account && account->kind == "google"_L1;
}

Task<bool> Sync::push(QString account, QString folder)
{
    Run &run = m_runs[account];
    bool ok = true;
    const Folder *is = m_store->folder(folder);
    const bool google = atGoogle(folder); // it knows If-Match, but no other condition, writes contacts in its own way, and names the new ones
    const QList<qint64> waiting = is && !is->readOnly ? m_store->waiting(folder) : QList<qint64>();
    for (const qint64 id : waiting) {
        Item item = m_store->item(id);
        if (!item.id || !item.dirty || !item.theirs.isEmpty())
            continue;
        if (item.gone && item.after) // it goes when what has everything of it is there
            if (const Item heir = m_store->item(item.after); heir.id && heir.dirty)
                continue;
        const bool post = google && item.href.isEmpty() && !item.gone;
        if (item.gone && item.href.isEmpty() && google) { // it was never there: the look before this would have found it
            m_store->begin();
            m_store->drop(id);
            ok = written(run, save()) && ok;
            continue;
        }
        if (post) { // written before it goes, so that it is looked for when no answer comes
            m_store->begin();
            item.trying = true;
            item.base = item.card;
            m_store->change(item);
            if (!written(run, save())) {
                ok = false;
                break;
            }
            item = m_store->item(id);
        }
        QString name = post ? path(server(folder)) : item.href.isEmpty() ? path(server(folder).resolved(QUrl(fileName(item.uid)))) : item.href;
        const QUrl url = server(folder).resolved(QUrl(name));
        QList<QPair<QByteArray, QByteArray>> headers;
        const bool strong = !item.tag.isEmpty() && !item.tag.startsWith("W/"_L1);
        if (!strong && !item.href.isEmpty()) {
            // a server without tags: look before writing over it
            if (!co_await look(account, id, name)) {
                ok = false;
                break;
            }
            item = m_store->item(id);
            if (!item.dirty || !item.theirs.isEmpty() || item.href.isEmpty())
                continue;
        }
        if (strong)
            headers.emplaceBack("If-Match", item.tag.toLatin1());
        else if (!item.gone && item.href.isEmpty() && !google)
            headers.emplaceBack("If-None-Match", "*");
        if (!item.gone)
            headers.emplaceBack("Content-Type", "text/vcard; charset=utf-8");
        const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send(item.gone ? "DELETE" : post ? "POST" : "PUT", url, headers, item.gone ? QByteArray() : item.card, then); });
        if (item.gone && (answer.ok() || answer.code == 404 || answer.code == 410)) {
            m_store->begin();
            const Item now = m_store->item(id);
            if (now.gone) {
                m_store->drop(id);
            } else if (now.id) { // it was brought back in the meantime
                Item again = now;
                again.href.clear();
                again.tag.clear();
                again.trying = false;
                m_store->change(again);
            }
            ok = written(run, save()) && ok;
        } else if (!item.gone && answer.ok()) {
            if (post) {
                if (answer.location.isEmpty()) { // it doesn't say where: the next look finds it
                    run.again = true;
                    continue;
                }
                name = path(url.resolved(QUrl::fromEncoded(answer.location)));
            }
            sent(id, item.rev, item.card, name, answer.tag);
            if ((answer.tag.isEmpty() || google) && !co_await look(account, id, name, item.card)) // the server changed something in it, or doesn't say
                ok = false;
        } else if (answer.code == 412 || (answer.code == 404 && !item.tag.isEmpty()) || answer.code == 409) {
            const bool seen = co_await look(account, id, name);
            const Item now = m_store->item(id);
            if (!seen)
                ok = false;
            else if (answer.code == 409 && now.dirty && now.rev == item.rev)
                refuse(id, item.rev, answer.problem);
            else if (now.dirty && now.theirs.isEmpty())
                run.again = true; // with what it knows now
        } else if (answer.sure() || (answer.denied && ++run.denied[id] >= 3)) { // the book can be read, so it is about this one
            run.denied.remove(id);
            refuse(id, item.rev, answer.problem);
        } else {
            failed(run, answer);
            ok = false;
        }
        if (!ok && run.stop())
            break;
    }
    co_return ok;
}

Task<bool> Sync::look(QString account, qint64 id, QString href, QByteArray sent)
{
    Run &run = m_runs[account];
    const QString folder = m_store->item(id).folder;
    const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send("GET", server(folder).resolved(QUrl(href)), {{"Accept", "text/vcard"}, {"Accept-Encoding", "identity"}}, {}, then); });
    if (answer.code == 404 || answer.code == 410) {
        lose(folder, {href});
        co_return true;
    }
    if (failed(run, answer))
        co_return false;
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.href.isEmpty()) { // an answer of before was lost on the way, or somebody has the same name
        item.href = href;
        m_store->change(item);
    }
    take(folder, href, answer.body, answer.tag, sent);
    co_return written(run, save());
}

Task<bool> Sync::pull(QString account, QString id, QString token, QString tag)
{
    Run &run = m_runs[account];
    const Folder folder = m_store->folder(id) ? *m_store->folder(id) : Folder();
    if (folder.id.isEmpty())
        co_return true;
    const bool letGo = m_letGo.contains(id);
    if (!letGo && folder.doubt.isEmpty() && ((!token.isEmpty() && token == folder.token) || (token.isEmpty() && !tag.isEmpty() && tag == folder.tag)))
        co_return true; // nothing happened there
    const QUrl url(folder.href);
    QStringList changed, gone;
    bool all = true;
    if (!folder.token.isEmpty() && !token.isEmpty()) {
        const auto [files, next, answer] = co_await Reply<QList<Dav::File>, QString, Dav::Answer>([&](auto then) { run.dav->changes(url, folder.token, then); });
        if (answer.ok()) {
            all = false;
            const auto tags = m_store->tags(id);
            for (const Dav::File &one : files) {
                const QString href = path(url.resolved(QUrl(one.href)));
                if (one.code == 404 || one.code == 410) {
                    if (tags.contains(href))
                        gone << href;
                } else if (one.tag.isEmpty() || tags.value(href) != one.tag) {
                    changed << href;
                }
            }
            if (!next.isEmpty())
                token = next;
        } else if (!answer.sure() && !(answer.denied && run.failures >= 2)) {
            failed(run, answer);
            co_return false;
        } // else it has forgotten this token: all of it, from the start
    }
    if (all) {
        const auto [files, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->list(url, then); });
        if (failed(run, answer))
            co_return false;
        auto tags = m_store->tags(id);
        for (const Dav::File &one : files) {
            const QString href = path(url.resolved(QUrl(one.href)));
            const bool known = tags.contains(href);
            const QString had = tags.take(href);
            if (!known || one.tag.isEmpty() || had != one.tag)
                changed << href;
        }
        gone = tags.keys();
    }
    changed.removeDuplicates();

    QStringList missing;
    if (!co_await fetch(account, id, changed, &missing))
        co_return false;
    if (!gone.isEmpty()) {
        const bool asked = tooMany(id, gone.size(), m_store->tags(id).size());
        if (asked)
            co_return true; // the token stays, so it is seen again
        if (all) { // it isn't on the list. Is it really gone?
            QStringList sure;
            if (!co_await fetch(account, id, gone, &sure))
                co_return false;
            gone = sure;
        }
        lose(id, gone);
    }
    if (const Folder *now = m_store->folder(id)) {
        Folder done = *now;
        done.token = token;
        done.tag = tag;
        done.doubt = {};
        m_store->begin();
        m_store->save(done);
        m_letGo.remove(id);
        co_return written(run, save());
    }
    co_return true;
}

Task<bool> Sync::fetch(QString account, QString id, QStringList hrefs, QStringList *gone)
{
    Run &run = m_runs[account];
    const QUrl url = server(id);
    bool together = true;
    while (!hrefs.isEmpty()) {
        QStringList some = hrefs.mid(0, Batch);
        hrefs = hrefs.mid(Batch);
        if (together) {
            const auto [files, answer] = co_await Reply<QList<Dav::File>, Dav::Answer>([&](auto then) { run.dav->fetch(url, some, then); });
            if (answer.ok()) {
                m_store->begin();
                for (const Dav::File &one : files) {
                    const QString href = path(url.resolved(QUrl(one.href)));
                    if (!some.contains(href))
                        continue;
                    if (one.code == 404 || one.code == 410)
                        *gone << href;
                    else if (one.data.isEmpty())
                        continue;
                    else
                        take(id, href, one.data, one.tag);
                    some.removeOne(href);
                }
                if (!written(run, save()))
                    co_return false;
            } else if (answer.sure()) {
                together = false; // it doesn't know how
            } else {
                failed(run, answer);
                co_return false;
            }
        }
        for (const QString &href : std::as_const(some)) { // what it left out
            const auto [answer] = co_await Reply<Dav::Answer>([&](auto then) { run.dav->send("GET", url.resolved(QUrl(href)), {{"Accept", "text/vcard"}, {"Accept-Encoding", "identity"}}, {}, then); });
            if (answer.code == 404 || answer.code == 410) {
                *gone << href;
                continue;
            }
            if (answer.sure())
                continue; // one that nobody can read doesn't stop the others
            if (failed(run, answer))
                co_return false;
            m_store->begin();
            take(id, href, answer.body, answer.tag);
            if (!written(run, save()))
                co_return false;
        }
    }
    co_return true;
}

// ---- What it means for one contact. Everything here is inside of a change of the store.

void Sync::take(const QString &folder, const QString &href, const QByteArray &text, const QString &tag, const QByteArray &sent)
{
    if (!Card::one(text)) {
        qWarning("The server has something at %s that isn't a contact", qPrintable(href));
        return; // what we have of it stays
    }
    Item item = m_store->withHref(folder, href);
    bool found = false; // made here, and the answer to it was lost
    if (!item.id) {
        const QString uid = Card::one(text).uid();
        const QList<Item> same = uid.isEmpty() ? QList<Item>() : m_store->withUid(folder, uid);
        for (const Item &one : same)
            if (one.href.isEmpty()) {
                item = one;
                found = true;
            }
        if (!item.id && atGoogle(folder)) {
            for (const Item &one : same)
                item = one; // it has each only once, and gave it another name
            const QList<qint64> all = m_store->waiting(folder);
            for (const qint64 id : all) // or another UID
                if (const Item one = m_store->item(id); !item.id && one.trying && one.href.isEmpty() && Contact::holds(Card::one(one.base), Card::one(text))) {
                    item = one;
                    found = true;
                }
        }
        item.href = href;
    }
    if (!item.id) {
        const Card card = Card::one(text);
        Item fresh{0, folder, card.uid(), href, tag, card.bytes()};
        m_store->add(fresh);
        return;
    }
    if (!sent.isEmpty()) { // the answer to what was sent just now
        Card left{"3.0", Contact::lost(Card::one(text), Card::one(sent))};
        item.kept = left ? left.bytes() : QByteArray();
        if (const Contact::Photo mine = Contact::photo(Card::one(sent)); !mine.bytes.isEmpty() && !Contact::photo(Card::one(text)).url.isEmpty()) // it is there now, but it is this one
            m_store->savePicture(Contact::brief(Card::one(text)).value("photo"_L1).toString().toLatin1(), mine.bytes);
    }
    const Card card = with(text, item.kept);
    const QByteArray bytes = card.bytes();
    if (found && item.trying && !item.gone) {
        const QByteArray was = item.base; // what was sent
        item.trying = false;
        Card left{"3.0", Contact::lost(card, Card::one(was))};
        item.kept = left ? left.bytes() : QByteArray();
        item.uid = card.uid();
        item.tag = tag;
        item.dirty = item.card != was; // changed since then: on top of it
        item.base = item.dirty ? with(text, item.kept).bytes() : QByteArray();
        if (!item.dirty)
            item.card = with(text, item.kept).bytes();
        m_store->change(item);
        return;
    }
    if (!item.dirty) {
        if (item.card == bytes && item.tag == tag && !found && item.href == m_store->item(item.id).href)
            return;
        item.card = bytes;
        item.tag = tag;
        item.uid = card.uid();
        item.trying = false;
        m_store->change(item);
        return;
    }
    if (!tag.isEmpty() && item.tag == tag && sent.isEmpty())
        return; // the change here is on top of this one
    const QByteArray there = Contact::essence(card);
    item.trying = false;
    if (!item.gone && there == Contact::essence(Card::one(item.card))) {
        item.card = bytes;
        item.tag = tag;
        item.dirty = false;
        item.base = item.theirs = {};
        item.theirTag.clear();
        item.refused.clear();
    } else if (!sent.isEmpty() || (!item.base.isEmpty() && there == Contact::essence(Card::one(item.base))) || (found && item.gone) || (found && Contact::missing(Card::one(item.card), card).isEmpty())) {
        // what we knew, or our own as the server writes it: the change here goes on top of it
        item.tag = tag;
        item.base = bytes;
        item.theirs = {};
        item.theirTag.clear();
    } else if (item.gone) {
        // deleted here and changed there: the change is newer than what was deleted
        item.card = bytes;
        item.tag = tag;
        item.gone = item.dirty = false;
        item.after = 0;
        item.base = {};
        told(u"back"_s, {{u"title"_s, titleOf(bytes)}});
    } else {
        item.theirs = bytes;
        item.theirTag = tag;
    }
    m_store->change(item);
}

void Sync::sent(qint64 id, qint64 rev, const QByteArray &card, const QString &href, const QString &tag)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id) {
        item.href = href;
        item.tag = tag;
        item.dirty = item.rev != rev; // changed again while it was on the way
        item.base = item.dirty ? card : QByteArray();
        item.trying = false;
        m_store->change(item);
    }
    save();
}

void Sync::refuse(qint64 id, qint64 rev, const QString &problem)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.rev == rev) {
        item.refused = problem;
        item.trying = false;
        m_store->change(item);
        told(u"refused"_s, {{u"title"_s, titleOf(item.card)}, {u"problem"_s, problem}});
    }
    save();
}

void Sync::lose(const QString &folder, const QStringList &hrefs)
{
    m_store->begin();
    for (const QString &href : hrefs) {
        Item item = m_store->withHref(folder, href);
        if (!item.id)
            continue;
        if (!item.dirty || item.gone) {
            m_store->drop(item.id);
            continue;
        }
        // changed here and deleted there: it is made again
        item.href.clear();
        item.tag.clear();
        item.trying = false;
        item.base = item.theirs = {};
        item.theirTag.clear();
        m_store->change(item);
        told(u"kept"_s, {{u"title"_s, titleOf(item.card)}});
        for (auto &[id, run] : m_runs)
            if (const Folder *is = m_store->folder(folder); is && is->account == id)
                run.again = true;
    }
    save();
}

bool Sync::tooMany(const QString &id, qsizetype gone, qsizetype all)
{
    if (m_letGo.contains(id) || !((gone >= 3 && gone == all) || (gone > 5 && gone * 2 > all)))
        return false;
    Folder folder = *m_store->folder(id);
    const QJsonObject doubt{{u"gone"_s, gone}, {u"all"_s, all}};
    if (folder.doubt != doubt) {
        m_store->begin();
        folder.doubt = doubt;
        m_store->save(folder);
        save();
    }
    return true;
}

// ---- The answers of the person

void Sync::resolve(qint64 id, const QString &how)
{
    m_store->begin();
    Item item = m_store->item(id);
    if (item.id && item.dirty && !item.theirs.isEmpty()) {
        if (how == "both"_L1) { // the one from here as another contact
            const QString uid = Contact::newUid();
            m_store->add({0, item.folder, uid, {}, {}, Contact::withUid(Card::one(item.card), uid).bytes(), {}, true});
        }
        if (how == "mine"_L1) {
            item.base = item.theirs; // on top of theirs
        } else {
            item.card = item.theirs;
            item.dirty = false;
            item.base = {};
        }
        item.tag = item.theirTag;
        item.theirs = {};
        item.theirTag.clear();
        m_store->change(item);
    }
    m_store->commit(); // not save(): the servers have to know
}

void Sync::answer(const QString &id, bool gone)
{
    const Folder *is = m_store->folder(id);
    if (!is || is->doubt.isEmpty())
        return;
    if (gone) {
        m_letGo << id;
        now(is->account);
        return;
    }
    Folder folder = *is;
    m_store->begin();
    if (folder.kind == "dav"_L1 && !folder.readOnly) {
        // all of them are new for the server; those that it has all the same are found by their name
        const QList<qint64> all = m_store->all(id);
        for (const qint64 one : all) {
            Item item = m_store->item(one);
            if (item.gone)
                continue;
            item.tag.clear();
            item.href.clear();
            item.base = {};
            item.dirty = true;
            m_store->change(item);
        }
        folder.token.clear();
        folder.tag.clear();
    } else {
        folder.token = u"kept"_s; // until it is another one
    }
    folder.doubt = {};
    m_store->save(folder);
    m_store->commit();
}

// ---- Accounts

void Sync::add(const QJsonObject &fields, const Added &then)
{
    const int number = ++m_number;
    auto dav = std::make_shared<Dav>(Dav::Contacts);
    const auto done = [this, number, then](const QString &id, const QString &problem, const QString &kind) {
        then(id, problem, kind);
        QMetaObject::invokeMethod(this, [this, number] { m_adding.erase(number); }, Qt::QueuedConnection); // it is still running here
    };
    m_adding[number] = adding(fields, done, dav);
    m_adding[number].start();
}

Task<QString> Sync::adding(QJsonObject fields, Added then, std::shared_ptr<Dav> dav)
{
    const QUrl url = Dav::address(fields.value("url"_L1).toString());
    const bool plain = fields.value("plain"_L1).toBool();
    const QString user = fields.value("user"_L1).toString().trimmed(), password = fields.value("password"_L1).toString(), name = fields.value("name"_L1).toString().simplified().left(100);
    QString problem, kind;
    if (!url.isValid())
        problem = tr("This isn't the address of a server.");
    else if (!Dav::safe(url) && !plain) {
        problem = tr("The connection to %1 isn't encrypted: others in the network can read the password and the contacts.").arg(url.host());
        kind = u"plain"_s;
    } else if (user.isEmpty() || password.isEmpty())
        problem = tr("The name and the password are missing.");
    if (!problem.isEmpty()) {
        then({}, problem, kind);
        co_return {};
    }
    Account account{QUuid::createUuid().toString(QUuid::Id128).left(12), u"dav"_s, name, url.toString(), user, {}, plain};
    dav->setServer(url, user, password, plain);
    const auto [home, folders, answer] = co_await Reply<QString, QList<Dav::File>, Dav::Answer>([&](auto then) { dav->discover(then); });
    if (!answer.ok())
        problem = answer.problem;
    else if (folders.isEmpty())
        problem = tr("There are no contacts at this address.");
    account.home = home;
    account.name = name.isEmpty() ? url.host() : name;
    const QList<Account> others = m_store->accounts();
    for (const Account &one : others)
        if (one.kind == account.kind && one.home == account.home && one.user == account.user)
            problem = tr("It is here already: %1").arg(one.name);
    if (problem.isEmpty()) {
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(account.id, u"Waldrich Contacts: "_s + account.name, password, then); });
        problem = refused;
    }
    if (problem.isEmpty()) {
        m_store->begin();
        m_store->save(account);
        if (!m_store->commit()) {
            problem = m_store->problem();
            m_secrets->remove(account.id);
        }
    }
    if (!problem.isEmpty()) {
        then({}, problem, {});
        co_return {};
    }
    m_runs[account.id];
    begin(account.id);
    then(account.id, {}, {});
    co_return account.id;
}

void Sync::setPassword(const QString &id, const QString &password, const std::function<void(const QString &)> &then)
{
    const Account *account = m_store->account(id);
    if (!account || account->kind != "dav"_L1 || password.isEmpty())
        return then(tr("The name and the password are missing."));
    m_secrets->write(id, u"Waldrich Contacts: "_s + account->name, password, [=, this](const QString &problem) {
        if (const auto it = m_runs.find(id); problem.isEmpty() && it != m_runs.end()) {
            it->second.task = {};
            it->second.ready = false;
            now(id);
        }
        then(problem);
    });
}

bool Sync::remove(const QString &id)
{
    const Account *account = m_store->account(id);
    if (!account) // without a name it would take away what is only on this computer
        return true;
    const bool google = account->kind == "google"_L1;
    m_store->begin();
    m_store->dropAccount(id);
    m_store->setMeta(u"synced/"_s + id, {});
    if (!m_store->commit())
        return false;
    m_runs.erase(id);
    if (google)
        m_secrets->read(id, [this, id, self = QPointer(this)](const QString &kept, const QString &) {
            if (!self)
                return;
            m_secrets->remove(id);
            const QString token = QJsonDocument::fromJson(kept.toUtf8())["token"_L1].toString();
            const auto done = [this](bool ok) {
                if (ok)
                    return;
                m_store->begin();
                told(u"revoke"_s, {});
                m_store->commit();
            };
            token.isEmpty() ? done(false) : m_google.revoke(token, done);
        });
    else
        m_secrets->remove(id);
    Q_EMIT changed();
    return true;
}

// ---- Signing in at Google

void Sync::stand(const QString &state, const QString &problem, const QString &account, const QString &page)
{
    m_signing = {state, problem, account, page};
    Q_EMIT changed();
}

void Sync::signIn(const QJsonObject &fields, const std::function<void(const QString &, const QString &)> &then)
{
    stopSignIn();
    m_sign = sign(fields, then);
    m_sign.start();
}

void Sync::stopSignIn()
{
    m_google.stop();
    m_sign = {};
    stand({});
}

Task<bool> Sync::sign(QJsonObject fields, std::function<void(const QString &, const QString &)> then)
{
    const QString again = fields.value("account"_L1).toString();
    Google::Client client{fields.value("client"_L1).toString().trimmed(), fields.value("secret"_L1).toString().trimmed(), {}};
    if (const QString name = fields.value("file"_L1).toString(); !name.isEmpty()) {
        QFile file(name);
        client = file.open(QFile::ReadOnly) ? Google::Client::read(file.read(100'000)) : Google::Client{{}, {}, file.errorString()};
    } else if (client.id.isEmpty() && !again.isEmpty()) {
        const auto [kept, problem] = co_await Reply<QString, QString>([&](auto then) { m_secrets->read(again, then); });
        const QJsonDocument all = QJsonDocument::fromJson(kept.toUtf8());
        client = {all["client"_L1].toString(), all["secret"_L1].toString(), problem};
    }
    if (client.problem.isEmpty() && client.id.isEmpty())
        client.problem = tr("The client ID is missing.");
    const Account *known = again.isEmpty() ? nullptr : m_store->account(again);
    const QString user = known ? known->user : QString();
    if (!client.problem.isEmpty()) {
        then({}, client.problem);
        co_return false;
    }
    const auto [grant] = co_await Reply<Google::Grant>([&](auto got) {
        const QUrl url = m_google.begin(client, user, [this, got](const Google::Grant &grant) { got(grant); });
        if (url.isEmpty()) {
            Google::Grant none;
            none.answer.problem = tr("This computer doesn't let the browser answer.");
            QMetaObject::invokeMethod(this, [got, none] { got(none); }, Qt::QueuedConnection);
        }
        stand(u"waiting"_s);
        then(QString::fromLatin1(url.toEncoded()), {});
    });
    if (!grant.answer.ok()) {
        stand(u"failed"_s, grant.answer.problem);
        co_return false;
    }
    stand(u"working"_s);
    auto dav = std::make_unique<Dav>(Dav::Contacts);
    dav->setToken(m_google.home(), grant.access, &Google::judge);
    const auto [home, found, answer] = co_await Reply<QString, QList<Dav::File>, Dav::Answer>([&](auto then) { dav->discover(then); });
    const QString who = Google::whose(QUrl(home));
    QString problem = answer.ok() ? QString() : answer.problem;
    if (answer.ok() && who.isEmpty())
        problem = tr("The answer of Google can't be understood.");
    Account account{QUuid::createUuid().toString(QUuid::Id128).left(12), u"google"_s, who, u"https://contacts.google.com/"_s, who, home, false};
    if (problem.isEmpty()) {
        const QList<Account> all = m_store->accounts();
        for (const Account &one : all)
            if (one.kind == "google"_L1 && one.user == who && again.isEmpty())
                account = one; // it is here already: signed in again
        if (!again.isEmpty()) {
            if (const Account *is = m_store->account(again); is && is->user == who)
                account = *is;
            else
                problem = tr("That was another account: %1").arg(who);
        }
    }
    if (problem.isEmpty()) {
        const QString kept = QString::fromUtf8(QJsonDocument(QJsonObject{{u"client"_s, client.id}, {u"secret"_s, client.secret}, {u"token"_s, grant.refresh}}).toJson(QJsonDocument::Compact));
        const auto [refused] = co_await Reply<QString>([&](auto then) { m_secrets->write(account.id, u"Waldrich Contacts: "_s + account.name, kept, then); });
        problem = refused;
    }
    if (problem.isEmpty()) {
        m_store->begin();
        m_store->save(account);
        if (!m_store->commit()) {
            problem = m_store->problem();
            if (!m_store->account(account.id))
                m_secrets->remove(account.id);
        }
    }
    if (!problem.isEmpty()) {
        stand(u"failed"_s, problem, {}, answer.off ? Google::enable(client.id).toString() : QString());
        co_return false;
    }
    Run &run = m_runs[account.id];
    run.task = {};
    run.access.clear();
    run.until = run.found = 0;
    stand(u"done"_s, {}, account.id);
    now(account.id);
    co_return true;
}
