// SPDX-License-Identifier: GPL-3.0-or-later
// The search of the desktop finds the contacts: the real service, started by a bus of its own, and what it asks of others.
#include "answers.h"

#include <KRunner/ResultsModel>
#include <KRunner/RunnerManager>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDBusVirtualObject>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <signal.h>

using namespace Qt::StringLiterals;

static const QString App = u"lu.waldrich.Contacts"_s, Krunner = u"org.kde.krunner1"_s;

static QDBusMessage ask(const QString &path, const QString &interface, const QString &method, const QVariantList &arguments)
{
    auto message = QDBusMessage::createMethodCall(App, path, interface, method);
    message.setArguments(arguments);
    return QDBusConnection::sessionBus().call(message);
}
static auto match(const QString &query) { return QDBusReply<QList<RemoteMatch>>(ask(u"/runner"_s, Krunner, u"Match"_s, {query})).value(); }
static void run(const QString &id, const QString &action) { ask(u"/runner"_s, Krunner, u"Run"_s, {id, action}); }

// The window, the clipboard of Plasma and the portal that opens links, as far as they are asked here.
class Others : public QDBusVirtualObject
{
public:
    QStringList asked;
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &) override
    {
        asked << message.member() + u' ' + message.arguments().value(message.member() == "OpenURI"_L1).toString();
        return true;
    }
};

class TestAnswers : public QObject
{
    Q_OBJECT
    Others m_others;
    QString m_ana;

    static QString save(const QByteArray &fields)
    {
        const QString said = QDBusReply<QString>(ask(u"/Contacts"_s, App, u"Save"_s, {QString::fromUtf8(fields)})).value();
        return QString::number(QJsonDocument::fromJson(said.toUtf8()).object().value("id"_L1).toInteger());
    }
    QString last() const { return m_others.asked.isEmpty() ? QString() : m_others.asked.last(); }

private Q_SLOTS:
    void initTestCase()
    {
        qDBusRegisterMetaType<RemoteMatch>();
        qDBusRegisterMetaType<QList<RemoteMatch>>();
        auto bus = QDBusConnection::sessionBus();
        for (const QString &path : {u"/Window"_s, u"/klipper"_s, u"/org/freedesktop/portal/desktop"_s})
            QVERIFY(bus.registerVirtualObject(path, &m_others));
        for (const QString &name : {App + u".Window"_s, u"org.kde.klipper"_s, u"org.freedesktop.portal.Desktop"_s})
            QVERIFY(bus.registerService(name));
    }
    void krunner()
    {
        KRunner::ResultsModel model;
        model.runnerManager()->setAllowedRunners({App});
        const auto find = [&](const QString &query) {
            model.setQueryString(query);
            return QTest::qWaitFor([&] { return !model.querying(); }, 10'000);
        };
        QVERIFY(find(u"a"_s));
        QVERIFY(!QDBusConnection::sessionBus().interface()->isServiceRegistered(App)); // nothing runs before there is something to answer
        QVERIFY(find(u"ana"_s));
        QCOMPARE(model.rowCount(), 0);

        m_ana = save(R"({"first": "Ana", "last": "Prado", "company": "Moinho", "phones": [{"value": "+55 11 5550-0101"}], "emails": [{"value": "ana+work@example.org"}]})");
        save(R"({"first": "Joana", "last": "Lima"})");
        save(R"({"emails": [{"value": "banana@example.org"}]})");
        QVERIFY(find(u"an"_s));
        QCOMPARE(model.rowCount(), 3);
        const auto best = model.getQueryMatch(model.index(0, 0));
        QCOMPARE(best.text(), u"Ana Prado"_s);
        QCOMPARE(best.subtext(), u"Moinho · +55 11 5550-0101 · ana+work@example.org"_s);
        QCOMPARE(best.matchCategory(), u"Contacts"_s);
        QCOMPARE(best.iconName(), App);
        QCOMPARE(best.actions().size(), 2);
        QCOMPARE(model.getQueryMatch(model.index(1, 0)).actions().size() + model.getQueryMatch(model.index(2, 0)).actions().size(), 1);
        model.run(model.index(0, 0));
        QTRY_COMPARE(last(), u"Show "_s + m_ana);
    }
    void byAnything()
    {
        for (const QString &query : {u"prado"_s, u"moinho"_s, u"5550 0101"_s, u"work@example"_s}) {
            const auto found = match(query);
            QCOMPARE(found.size(), 1);
            QCOMPARE(std::get<0>(found[0]), m_ana);
        }
        QCOMPARE(match(u" a "_s).size(), 0);
        QCOMPARE(std::get<3>(match(u"ana"_s).value(0)), 50);
        QCOMPARE(std::get<3>(match(u"moinho"_s).value(0)), 30);
        for (int i = 0; i < 7; ++i)
            save(R"({"first": "Many"})");
        QCOMPARE(match(u"many"_s).size(), 5);
    }
    void actions()
    {
        run(m_ana, u"copy"_s);
        QTRY_COMPARE(last(), u"setClipboardContents +55 11 5550-0101"_s);
        run(m_ana, u"write"_s);
        QTRY_COMPARE(last(), u"OpenURI mailto:ana%2Bwork@example.org"_s);
        ask(u"/runner"_s, Krunner, u"SetActivationToken"_s, {u"token"_s});
        run(m_ana, {});
        QTRY_COMPARE(last(), u"Show "_s + m_ana);
        QCOMPARE(m_others.asked.value(m_others.asked.size() - 2), u"Token token"_s);
        const auto before = m_others.asked;
        run(u"999"_s, {});
        run(u"rubbish"_s, u"copy"_s);
        run(m_ana, u"rubbish"_s);
        QTest::qWait(200);
        QCOMPARE(m_others.asked, before);
    }
    void cleanupTestCase() { ::kill(QDBusConnection::sessionBus().interface()->servicePid(App), SIGTERM); }
};

int main(int argc, char *argv[])
{
    if (!qEnvironmentVariableIsSet("ANSWERS_HOME")) {
        QTemporaryDir home; // nothing of the person who runs this is read or written
        const auto put = [&](const QString &from, const QString &folder) {
            QFile in(from), out(home.filePath(folder) + from.section(u'/', -1));
            if (!QDir(home.path()).mkpath(folder) || !in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly))
                qFatal("%s can't be copied", qPrintable(from));
            out.write(in.readAll().replace(BIN_DIR "/", BUILD_DIR "/")); // the program that was just built
        };
        put(QStringLiteral(BUILD_DIR "/lu.waldrich.Contacts.service"), u"data/dbus-1/services/"_s);
        put(QStringLiteral(BUILD_DIR "/krunner/lu.waldrich.Contacts.desktop"), u"data/krunner/dbusplugins/"_s);
        QDir(home.path()).mkdir(u"run"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        for (const auto &[name, folder] : {std::pair("HOME", ""), {"XDG_CONFIG_HOME", "/config"}, {"XDG_DATA_HOME", "/data"}, {"XDG_STATE_HOME", "/state"}, {"XDG_CACHE_HOME", "/cache"}, {"XDG_RUNTIME_DIR", "/run"}, {"XDG_DATA_DIRS", "/none"}, {"ANSWERS_HOME", ""}})
            qputenv(name, home.path().toUtf8() + folder);
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QStringList arguments{u"--"_s};
        for (int i = 0; i < argc; ++i)
            arguments << QString::fromLocal8Bit(argv[i]);
        return QProcess::execute(u"dbus-run-session"_s, arguments);
    }
    QGuiApplication app(argc, argv);
    TestAnswers test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_answers.moc"
