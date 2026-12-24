// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clock.h"
#include "store.h"

#include <QJsonArray>
#include <memory>

// What can be asked of the contacts and what can be done with them, in JSON.
// A change is on the disk when it returns; if not, nothing changed and problem() says why.
class Keeper : public QObject
{
    Q_OBJECT

public:
    Keeper(Store *store, Clock *clock, QObject *parent = nullptr);
    void start(); // when the store is open
    QString problem() { return std::exchange(m_problem, {}); }

    QJsonArray books() const;
    QJsonObject settings() const;
    QJsonArray conflicts() const;
    QJsonArray refused() const;
    QJsonArray undos() const; // of what was merged and deleted
    QJsonArray list() const; // in books that are shown: {id, book, name, first, last, company, phones, emails, birthday, labels, photo}
    QJsonArray search(const QString &words, int most) const; // the best first
    QJsonObject contact(qint64 id) const; // everything of one
    QJsonArray birthdays(const QDate &from, const QDate &to) const; // {id, name, date, age, leap}
    Contact::Photo photo(qint64 id) const;
    QJsonArray duplicates() const; // [{ids, why}]: only an idea, never done by itself

    QJsonObject save(const QJsonObject &fields); // {id, undo, clash}
    QJsonObject remove(const QList<qint64> &ids); // {undo}
    QJsonObject merge(const QList<qint64> &ids, bool look); // the first one stays: {contact} to look at it before, or {id, undo}
    void apart(const QList<qint64> &ids); // they aren't the same, and nobody asks again
    QJsonObject undo(const QString &token, bool force); // {changed} when that would take away a later change
    void keepPicture(qint64 id, const QByteArray &bytes); // of an address
    QString saveBook(const QJsonObject &fields);
    void removeBook(const QString &id);
    void setSettings(const QJsonObject &fields);
    void clearNotice(const QString &id);
    void retry(qint64 id); // one that the server refused

    static Card::Read readFile(const QString &path); // slow
    QJsonObject look(const Card::Read &file, const QString &book) const; // {contacts, fresh, same, changed, bad, problem}
    void take(const std::shared_ptr<Card::Read> &file, const QString &book, bool update, const std::function<void(const QJsonObject &)> &then); // a bit at a time
    int write(const QString &path, const QString &book, const QList<qint64> &ids); // how many

private:
    QString writable(const QString &wanted) const; // the book for a new one
    QString whyNot(const Item &item) const; // it can't be changed, or empty
    void touch(Item &item, const Card &card) const; // without lines: it is deleted
    void add(const QString &book, Card card, QList<Before> *before, qint64 *id = nullptr);
    void finish(const QString &kind, const QString &title, QList<Before> before, QString *token); // commits
    QJsonObject fail(const QString &problem);
    Store *m_store;
    Clock *m_clock;
    QString m_problem;
};
