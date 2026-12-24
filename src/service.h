// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "keeper.h"
#include "sync.h"

#include <QDBusContext>

// The contacts on the session bus, for the window and for other programs, like Dynamic Island.
// What it answers to a change is already on the disk; if it couldn't be written it answers with an error, and nothing changed.
class Service : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroContacts")

public:
    Service(Store *store, Clock *clock, Secrets *secrets, const Google::Places &places = {}, QObject *parent = nullptr);
    void start(Store::Opened how);
    bool claim(); // false when it is already running

public Q_SLOTS:
    Q_SCRIPTABLE QString State() const; // {books, accounts, conflicts, refused, notices, undos, settings}
    Q_SCRIPTABLE QString List() const; // [{id, book, name, first, last, company, nick, phones, emails, birthday, labels, photo}]: all in the books that are shown
    Q_SCRIPTABLE QString Search(const QString &words, int most) const; // the same, the best first. A number is found in any way to write it
    Q_SCRIPTABLE QString Contact(qlonglong id) const; // everything of one
    Q_SCRIPTABLE QString Birthdays(const QString &from, const QString &to) const; // days, both included: [{id, name, date, age, leap}]
    Q_SCRIPTABLE QByteArray Photo(qlonglong id) const; // a file of a picture, as it came: open it with care. Empty when it is somewhere else
    Q_SCRIPTABLE QString LoadPhoto(qlonglong id); // from the address in the contact, because the person asked: {problem}
    Q_SCRIPTABLE QString Save(const QString &fields); // {id, book, first, last, ..., phones: [{id, value, kind, label, gone}], was}: only what changes; without an id it is a new one. {id, undo} or {clash}
    Q_SCRIPTABLE QString Remove(const QString &ids); // [id]
    Q_SCRIPTABLE QString Duplicates() const; // [{ids, why}]
    Q_SCRIPTABLE QString Merge(const QString &ids, bool look); // the first one stays. {contact} to look at it before, or {id, undo}
    Q_SCRIPTABLE void Apart(const QString &ids); // they aren't the same one
    Q_SCRIPTABLE QString Undo(const QString &token, bool force); // {changed} when it would take a later change away
    Q_SCRIPTABLE QString SaveBook(const QString &fields); // {id, name, hidden}
    Q_SCRIPTABLE void RemoveBook(const QString &id);
    Q_SCRIPTABLE QString AddAccount(const QString &fields); // {url, user, password, name, plain}: {id, problem, kind}
    Q_SCRIPTABLE QString SetPassword(const QString &account, const QString &password);
    Q_SCRIPTABLE QString SignIn(const QString &fields); // at Google: {file} or {client, secret}, or {account} to do it again: {url, problem}. The url is for the browser, and State() has a signIn with how it goes
    Q_SCRIPTABLE void StopSignIn();
    Q_SCRIPTABLE void RemoveAccount(const QString &id);
    Q_SCRIPTABLE void SyncNow();
    Q_SCRIPTABLE void Resolve(qlonglong id, const QString &how); // mine, theirs, both
    Q_SCRIPTABLE void Answer(const QString &book, bool gone); // most of it is missing on the server: is that right?
    Q_SCRIPTABLE void Retry(qlonglong id); // what the server refused
    Q_SCRIPTABLE QString Look(const QString &path, const QString &book); // what a file has, before it is taken in
    Q_SCRIPTABLE QString Import(const QString &path, const QString &book, bool update);
    Q_SCRIPTABLE int Export(const QString &path, const QString &book, const QString &ids); // all of them without a book and ids
    Q_SCRIPTABLE void SetSettings(const QString &fields); // {book, order: first or last}
    Q_SCRIPTABLE void ClearNotice(const QString &id);
    Q_SCRIPTABLE void Show(qlonglong id); // the window; 0 without a contact

Q_SIGNALS:
    Q_SCRIPTABLE void Changed();

private:
    void woke();
    void arm();
    void tell();
    void network();
    void answer(); // with an error, when there was one
    template<class Work>
    QString slow(const Work &work); // answers later: work gets a function to call with the answer
    void read(const QString &path, const std::function<void(const std::shared_ptr<Card::Read> &)> &then);
    Store *m_store;
    Clock *m_clock;
    Keeper m_keeper;
    Sync m_sync;
    QNetworkAccessManager m_net; // for pictures, and only when somebody asks for one
    QDate m_day;
    bool m_telling = false, m_watching = false;
};
