// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "people.h"
#include "photos.h"

#include <QDBusMessage>
#include <QJSValue>
#include <QUrl>
#include <QVariantMap>
#include <functional>

// What the service has, as the window sees it. It reads here and changes there, and never waits for an answer.
class Mirror : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed) // see Service::State()
    Q_PROPERTY(bool ready READ ready NOTIFY listed) // the contacts are here
    Q_PROPERTY(int stamp READ stamp NOTIFY listed) // another number when a contact is another one
    Q_PROPERTY(People *people READ people CONSTANT)
    Q_PROPERTY(QString today READ today NOTIFY dayChanged)
    Q_PROPERTY(qreal pace READ pace CONSTANT) // of the animations, as set for the desktop: 0 is none

public:
    explicit Mirror(QObject *parent = nullptr);
    QVariantMap state() const { return m_state; }
    bool ready() const { return m_stamp > 0; }
    int stamp() const { return m_stamp; }
    People *people() { return &m_people; }
    Photos *photos() { return &m_photos; }
    QString today() const { return m_today; }
    qreal pace() const;

    // Days, written as the locale does. One without a year is --04-12.
    Q_INVOKABLE QString write(const QString &day) const;
    Q_INVOKABLE QString typed(const QString &day) const; // as readDay understands it again
    Q_INVOKABLE QString readDay(const QString &typed) const; // empty: it isn't one
    Q_INVOKABLE QString example() const; // of a day
    Q_INVOKABLE int turns(const QString &birthday) const; // the age at the next one, 0 when nobody knows
    Q_INVOKABLE int until(const QString &birthday) const; // days
    Q_INVOKABLE QString moment(double ms) const; // when something was: the hour, with the day if it isn't today

    Q_INVOKABLE void search(const QString &words);
    Q_INVOKABLE void act(const QString &method, const QVariantList &arguments = {}, const QJSValue &then = {}); // then(answer), when it worked
    Q_INVOKABLE void tell(const QString &method, const QVariantMap &fields, const QJSValue &then = {});
    Q_INVOKABLE void send(const QString &method, const QVariantList &ids, const QVariantList &more, const QJSValue &then = {}); // the ids first
    Q_INVOKABLE void picture(const QUrl &file, const QJSValue &then); // then(base64), empty when it isn't one; it is image://photo/0/ until the next one
    Q_INVOKABLE QString local(const QUrl &file) const { return file.toLocalFile(); }
    Q_INVOKABLE void visit(const QString &link) const; // only https, http and mailto
    Q_INVOKABLE void copy(const QString &text) const;

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void changed();
    void listed();
    void dayChanged();
    void failed(const QString &text);

private:
    void ask(const QString &method, const QVariantList &arguments, const std::function<void(const QDBusMessage &)> &then = {});
    void beat();
    void arrange();
    QLocale m_locale; // of dates and hours
    QVariantMap m_state;
    QString m_text, m_listText, m_today, m_words;
    QJsonArray m_rows;
    QByteArray m_picture;
    int m_stamp = 0, m_turn = 0;
    People m_people;
    Photos m_photos;
};
