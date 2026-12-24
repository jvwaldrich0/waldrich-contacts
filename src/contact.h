// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "card.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

// What a vCard says, in JSON, and how it is changed: only the lines that a change is about are written again.
namespace Contact
{
QString name(const Card &card); // how it is shown
// {uid, name, prefix, first, middle, last, suffix, nick, company, department, title, role, notes, birthday, anniversary, labels,
//  phones, emails, addresses, links, chats: [{id, value, kind, label, first}], photo, photoAt, others: [{name, text}], rev}
QJsonObject read(const Card &card);
// The little that a list and a search need: {name, first, last, company, nick, phones, emails, birthday, labels, photo, group}
QJsonObject brief(const Card &card);

// `fields` has only what changes; of phones, emails, addresses, links and chats the entries that do: {id, value, kind, label},
// {id, gone: true}, or without an id a new one. `was` has what the person saw of the rest.
// An empty card, and why, when it can't be. With `clash`, somebody changed the same in the meantime.
Card change(Card card, const QJsonObject &fields, QString *problem, bool *clash = nullptr);
Card create(const QJsonObject &fields, QString *problem);
QString newUid();
Card withUid(Card card, const QString &uid);

// As every server takes it: 3.0, with a name. Google writes days without a year in its own way.
Card forServer(Card card, bool google = false);

// The lines of `from` that say something that `in` doesn't.
QList<Line> missing(const Card &in, const Card &from);
QList<Line> lost(const Card &there, const Card &sent); // what a server left out, and not what it only wrote in another way
bool holds(const Card &sent, const Card &there); // it is this one, as a server wrote it
void append(Card &to, const QList<Line> &lines); // with groups of their own
// One contact of many: the first gives the name, the picture and the birthday. What of the others has no place of its own goes to the notes.
Card merge(const QList<Card> &cards);

struct Photo {
    QByteArray bytes;
    QUrl url; // or it is somewhere else
};
Photo photo(const Card &card);

QByteArray essence(const Card &card); // without what changes by itself and the ways to write it, to see if two say the same

QString flat(const QString &text); // to search: without accents and capitals
QString digits(const QString &phone); // in any script, without what only some write: +, 00, (0), spaces
bool samePhone(const QString &a, const QString &b); // both as digits()
struct Day { // of a birthday
    int year = 0, month = 0, day = 0; // 0: unknown
    bool valid() const { return month && day; }
    QDate in(int year) const; // February 29 is on the 28th in other years
    QString text() const; // 1985-04-12, --04-12
    static Day read(const QString &text);
};
}
