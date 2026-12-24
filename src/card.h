// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// A line of a vCard (3.0 or 4.0) as it came: what isn't understood is written back letter by letter.
struct Line {
    QByteArray raw; // unfolded, in UTF-8, never in quoted-printable

    QByteArray group() const; // "item1" of item1.TEL
    QByteArray name() const; // in capitals, without the group
    QByteArray value() const; // as it is written
    QString text() const { return plain(value()); }
    QByteArrayList parts() const; // of a value with fields, as they are written
    QStringList fields() const; // the same as text
    QList<QByteArray> parameters(const char *name) const; // all of them: TYPE=a,b;TYPE=c
    QByteArray parameter(const char *name) const { return parameters(name).value(0); }
    void setParameters(const char *name, const QList<QByteArray> &values); // in the place of the ones it has
    void setValue(const QByteArray &value);
    void setGroup(const QByteArray &group);

    bool operator==(const Line &) const = default;

    static QByteArray escape(const QString &text);
    static QString plain(const QByteArray &escaped);
    static QByteArrayList split(const QByteArray &value, char at); // not where it is escaped

private:
    qsizetype colon() const;
    QList<QPair<QByteArray, QByteArray>> head() const; // the parameters, as they are written
};

struct Card {
    QByteArray version; // 3.0 or 4.0
    QList<Line> lines; // without BEGIN, VERSION and END

    const Line *line(const char *name) const;
    QString text(const char *name) const;
    void remove(const char *name);
    void set(const Line &line); // in the place of the ones with its name
    void put(const char *name, const QString &text); // away when it is empty
    QByteArray freeGroup() const; // a name that no line has
    QByteArray bytes() const;
    QString uid() const { return text("UID").trimmed(); }

    static constexpr qsizetype MostBytes = 60'000'000;
    static constexpr int MostCards = 100'000, MostLines = 5'000; // of one
    struct Read;
    // All that are whole. 2.1 becomes 3.0, as no server takes it. The problem is about what is missing.
    static Read read(const QByteArray &bytes);
    static Card one(const QByteArray &bytes); // the first one, without lines when there is none
    explicit operator bool() const { return !lines.isEmpty(); }
};
struct Card::Read {
    QList<Card> cards;
    int bad = 0; // that couldn't be read
    QString problem;
};
