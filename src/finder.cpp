// SPDX-License-Identifier: GPL-3.0-or-later
#include "finder.h"
#include "contact.h"
#include "service.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QJsonDocument>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
QString first(const QJsonObject &person, const QString &kind)
{
    return person.value(kind).toArray().at(0).toObject().value("value"_L1).toString();
}

void send(const QString &name, const QString &path, const QString &interface, const QString &method, const QVariantList &arguments)
{
    auto message = QDBusMessage::createMethodCall(name, path, interface, method);
    message.setArguments(arguments);
    QDBusConnection::sessionBus().send(message);
}
}

QList<RemoteAction> Finder::actions() const
{
    return {{u"copy"_s, tr("Copy the number"), u"edit-copy"_s}, {u"write"_s, tr("Write an e-mail"), u"mail-message-new"_s}};
}

QList<Found> Finder::match(const QString &words, int most) const
{
    QList<Found> out;
    const QString typed = Contact::flat(words);
    const QJsonArray all = QJsonDocument::fromJson(m_service->Search(words, most).toUtf8()).array();
    for (const auto &one : all) {
        const QJsonObject person = one.toObject();
        const QString name = person.value("name"_L1).toString(), phone = first(person, u"phones"_s), mail = first(person, u"emails"_s);
        QStringList under{person.value("company"_L1).toString(), phone, mail}, actions;
        under.removeAll(QString());
        under.removeAll(name); // without a name, one of them is there in its place
        if (!phone.isEmpty())
            actions << u"copy"_s;
        if (!mail.isEmpty())
            actions << u"write"_s;
        out << Found{.id = QString::number(person.value("id"_L1).toInteger()), .title = name, .subtitle = under.join(u" · "_s), .close = Contact::flat(name).startsWith(typed), .actions = actions};
    }
    return out;
}

void Finder::run(const QString &id, const QString &action, const QString &token)
{
    const QJsonObject person = QJsonDocument::fromJson(m_service->Contact(id.toLongLong()).toUtf8()).object();
    if (person.isEmpty())
        return;
    const QString window = QStringLiteral(APP_ID) + u".Window"_s, phone = first(person, u"phones"_s), mail = first(person, u"emails"_s);
    if (action.isEmpty()) {
        if (!token.isEmpty())
            send(window, u"/Window"_s, window, u"Token"_s, {token});
        m_service->Show(id.toLongLong());
    } else if (action == "copy"_L1 && !phone.isEmpty()) {
        send(u"org.kde.klipper"_s, u"/klipper"_s, u"org.kde.klipper.klipper"_s, u"setClipboardContents"_s, {phone}); // a program without a window has no clipboard
    } else if (action == "write"_L1 && !mail.isEmpty()) {
        // not from here: what this service starts would end with it
        send(u"org.freedesktop.portal.Desktop"_s, u"/org/freedesktop/portal/desktop"_s, u"org.freedesktop.portal.OpenURI"_s, u"OpenURI"_s, {QString(), QString::fromLatin1("mailto:" + QUrl::toPercentEncoding(mail, "@")), token.isEmpty() ? QVariantMap() : QVariantMap{{u"activation_token"_s, token}}});
    }
}
