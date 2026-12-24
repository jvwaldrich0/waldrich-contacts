// SPDX-License-Identifier: GPL-3.0-or-later
#include "mirror.h"
#include "contact.h"

#include <QClipboard>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = QStringLiteral(APP_ID), Path = u"/Contacts"_s;

// Dates have a language of their own in the settings of the system. Asking the C library fails when that isn't generated.
QLocale ofTimes()
{
    for (const char *name : {"LC_ALL", "LC_TIME", "LANG"})
        if (const QString value = qEnvironmentVariable(name); !value.isEmpty())
            return QLocale(value);
    return QLocale::c();
}

QString text(const QDBusMessage &reply)
{
    return reply.arguments().value(0).toString();
}
}

Mirror::Mirror(QObject *parent)
    : QObject(parent)
    , m_locale(ofTimes())
    , m_today(QDate::currentDate().toString(Qt::ISODate))
    , m_people(m_locale)
    , m_photos([this](qint64 id, const Photos::Bytes &then) { if (!id) return then(m_picture); ask(u"Photo"_s, {id}, [then](const QDBusMessage &reply) { then(reply.arguments().value(0).toByteArray()); }); })
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"Changed"_s, this, SLOT(refresh()));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Mirror::refresh);
    beat();
}

void Mirror::beat()
{
    const QString now = QDate::currentDate().toString(Qt::ISODate);
    if (now != m_today) {
        m_today = now;
        arrange();
        Q_EMIT dayChanged();
    }
    const qint64 left = QDateTime::currentDateTime().msecsTo(QDate::currentDate().addDays(1).startOfDay());
    QTimer::singleShot(std::clamp<qint64>(left + 500, 500, 3'600'000), Qt::CoarseTimer, this, &Mirror::beat); // an hour at most: a timer doesn't count while the computer sleeps
}

qreal Mirror::pace() const
{
    return qBound(0.0, QSettings(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/kdeglobals"_s, QSettings::IniFormat).value(u"KDE/AnimationDurationFactor"_s, 1.0).toDouble(), 4.0);
}

// ---- Days

QString Mirror::write(const QString &day) const
{
    const Contact::Day is = Contact::Day::read(day);
    if (!is.valid())
        return day;
    const QString shortened = dayAndMonth(m_locale);
    const QDate date(is.year ? is.year : 2000, is.month, is.day); // a leap year
    return m_locale.toString(date, shortened) + (is.year ? (shortened.contains(u"'de'"_s) ? u" de "_s : shortened.startsWith(u'M') ? u", "_s : u" "_s) + QString::number(is.year) : QString());
}

// The order of the locale, always with four digits for the year.
static QString order(const QLocale &locale)
{
    QString out;
    const QString format = locale.dateFormat(QLocale::ShortFormat);
    for (QChar c : format)
        if (const QChar l = c.toLower(); (l == u'd' || l == u'm' || l == u'y') && !out.contains(l))
            out += l;
    return out.size() == 3 ? out : u"ymd"_s;
}

static QString written(const QLocale &locale, int year, int month, int day)
{
    QStringList out;
    const QString all = order(locale);
    for (QChar c : all)
        if (c != u'y' || year)
            out << (c == u'y' ? u"%1"_s.arg(year, 4, 10, QChar(u'0')) : u"%1"_s.arg(c == u'd' ? day : month, 2, 10, QChar(u'0')));
    return out.join(all.startsWith(u'y') ? u'-' : u'/');
}

QString Mirror::typed(const QString &day) const
{
    const Contact::Day is = Contact::Day::read(day);
    return is.valid() ? written(m_locale, is.year, is.month, is.day) : day;
}

QString Mirror::example() const
{
    return tr("%1, or without the year").arg(written(m_locale, 1990, 12, 25));
}

QString Mirror::readDay(const QString &typed) const
{
    const QString text = typed.trimmed();
    if (const Contact::Day is = Contact::Day::read(text); is.valid() && (text.startsWith(u"--"_s) || QDate::fromString(text, Qt::ISODate).isValid()))
        return is.text();
    static const QRegularExpression split(u"[^\\p{Nd}]+"_s);
    const QStringList parts = text.split(split, Qt::SkipEmptyParts);
    QString how = order(m_locale);
    if (parts.size() == 2)
        how.remove(u'y');
    else if (parts.size() != 3)
        return {};
    else if (parts[0].size() == 4)
        how = u"ymd"_s;
    Contact::Day out;
    for (int i = 0; i < how.size(); ++i) {
        const int n = parts[i].toInt();
        if (how[i] == u'd')
            out.day = n;
        else if (how[i] == u'm')
            out.month = n;
        else // 85 is 1985, and 12 is 2012
            out.year = parts[i].size() > 2 ? n : n + (n > QDate::currentDate().year() % 100 ? 1900 : 2000);
    }
    return QDate(out.year ? out.year : 2000, out.month, out.day).isValid() && (parts.size() == 2 || out.year > 999) ? out.text() : QString();
}

int Mirror::until(const QString &birthday) const
{
    const Contact::Day is = Contact::Day::read(birthday);
    const QDate today = QDate::fromString(m_today, Qt::ISODate);
    if (!is.valid())
        return -1;
    const QDate now = is.in(today.year());
    return int(today.daysTo(now < today ? is.in(today.year() + 1) : now));
}

int Mirror::turns(const QString &birthday) const
{
    const Contact::Day is = Contact::Day::read(birthday);
    const int year = QDate::fromString(m_today, Qt::ISODate).addDays(until(birthday)).year();
    return is.valid() && is.year && year > is.year ? year - is.year : 0;
}

QString Mirror::moment(double ms) const
{
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(qint64(ms));
    const QString time = m_locale.toString(when.time(), QLocale::ShortFormat);
    return when.date() == QDate::currentDate() ? time : m_locale.toString(when.date(), QLocale::ShortFormat) + u", "_s + time;
}

// ---- The service

void Mirror::ask(const QString &method, const QVariantList &arguments, const std::function<void(const QDBusMessage &)> &then)
{
    auto message = QDBusMessage::createMethodCall(Name, Path, Name, method);
    message.setArguments(arguments);
    static const QStringList slow{u"AddAccount"_s, u"SetPassword"_s, u"SignIn"_s, u"Import"_s, u"Look"_s, u"Export"_s, u"LoadPhoto"_s}; // a server, a file, or the person who opens the keyring
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, slow.contains(method) ? 600'000 : 10'000), this); // the bus starts the service if it has to
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, then, method] {
        watch->deleteLater();
        const QDBusMessage reply = watch->reply();
        if (reply.type() != QDBusMessage::ErrorMessage) {
            if (then)
                then(reply);
        } else if (method == "Photo"_L1) { // it is without a picture then
            then(QDBusMessage());
        } else {
            Q_EMIT failed(reply.errorName() == QString(Name + u".Error"_s) ? reply.errorMessage() : tr("The service that keeps the contacts doesn't answer."));
        }
    });
}

void Mirror::refresh()
{
    ask(u"State"_s, {}, [this](const QDBusMessage &reply) {
        const QString now = text(reply);
        if (now == m_text)
            return;
        m_text = now;
        const QString before = m_state[u"settings"_s].toMap()[u"order"_s].toString();
        m_state = QJsonDocument::fromJson(now.toUtf8()).object().toVariantMap();
        if (m_stamp && before != m_state[u"settings"_s].toMap()[u"order"_s].toString())
            arrange();
        Q_EMIT changed();
    });
    ask(u"List"_s, {}, [this](const QDBusMessage &reply) {
        const QString now = text(reply);
        if (now == m_listText && m_stamp)
            return Q_EMIT listed(); // what the list doesn't tell can be another
        m_listText = now;
        m_rows = QJsonDocument::fromJson(now.toUtf8()).array();
        arrange();
        ++m_stamp;
        Q_EMIT listed();
        if (!m_words.isEmpty())
            search(m_words);
    });
}

void Mirror::arrange()
{
    m_people.take(m_rows, m_state[u"settings"_s].toMap()[u"order"_s].toString() == "last"_L1, QDate::fromString(m_today, Qt::ISODate));
}

void Mirror::search(const QString &words)
{
    m_words = words.trimmed();
    const int turn = ++m_turn;
    if (m_words.isEmpty())
        return m_people.find(nullptr);
    ask(u"Search"_s, {m_words, 500}, [this, turn](const QDBusMessage &reply) {
        if (turn != m_turn) // of before
            return;
        const QJsonArray hits = QJsonDocument::fromJson(text(reply).toUtf8()).array();
        m_people.find(&hits);
    });
}

void Mirror::act(const QString &method, const QVariantList &arguments, const QJSValue &then)
{
    QVariantList real;
    for (const QVariant &one : arguments) // numbers of JavaScript are double; the only ones that go there are of contacts
        real << (one.typeId() == QMetaType::Double || one.typeId() == QMetaType::Int ? QVariant(qlonglong(one.toDouble())) : one);
    ask(method, real, [this, then](const QDBusMessage &reply) {
        if (!then.isCallable())
            return;
        const QString said = reply.arguments().value(0).toString();
        const QJsonDocument json = QJsonDocument::fromJson(said.toUtf8());
        then.call({json.isObject() ? qjsEngine(this)->toScriptValue(json.object().toVariantMap()) : json.isArray() ? qjsEngine(this)->toScriptValue(json.array().toVariantList()) : QJSValue(said)});
    });
}

void Mirror::tell(const QString &method, const QVariantMap &fields, const QJSValue &then)
{
    act(method, {QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(fields)).toJson(QJsonDocument::Compact))}, then);
}

void Mirror::send(const QString &method, const QVariantList &ids, const QVariantList &more, const QJSValue &then)
{
    QJsonArray numbers;
    for (const QVariant &one : ids)
        numbers << qint64(one.toDouble());
    const QString all = QString::fromUtf8(QJsonDocument(numbers).toJson(QJsonDocument::Compact));
    act(method, QVariantList{all} + more, then);
}

void Mirror::picture(const QUrl &file, const QJSValue &then)
{
    m_photos.prepare(file.toLocalFile(), [this, then](const QByteArray &jpeg) { m_picture = jpeg; then.call({QString::fromLatin1(jpeg.toBase64())}); });
}

void Mirror::visit(const QString &link) const
{
    if (const QUrl url(link); url.scheme() == "https"_L1 || url.scheme() == "http"_L1 || url.scheme() == "mailto"_L1)
        QDesktopServices::openUrl(url);
}

void Mirror::copy(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}
