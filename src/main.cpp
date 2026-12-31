// SPDX-License-Identifier: GPL-3.0-or-later
#include "decoder.h"
#include "mirror.h"

#include <KWindowSystem>
#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFileInfo>
#include <QIcon>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTranslator>

using namespace Qt::StringLiterals;

// There is one window. The service and a second start ask it to show itself.
class Door : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "lu.waldrich.Contacts.Window")

public:
    using QObject::QObject;

public Q_SLOTS:
    Q_SCRIPTABLE void Show(qlonglong id) { Q_EMIT asked(double(id), {}); }
    Q_SCRIPTABLE void Token(const QString &token) { KWindowSystem::setCurrentXdgActivationToken(token); } // before one of the others, so that Wayland lets it come to the front
    Q_SCRIPTABLE void Open(const QString &file) { Q_EMIT asked(0, file); }

Q_SIGNALS:
    void asked(double id, const QString &file);
};

int main(int argc, char *argv[])
{
    if (argc == 2 && !qstrcmp(argv[1], "--decoder")) // the helper that opens pictures, see pool.h
        return Decoder::run(argc, argv);
    QApplication app(argc, argv); // the file dialog of KDE is only for programs with widgets
    app.setOrganizationName(u"waldrich-contacts"_s);
    app.setApplicationName(u"waldrich-contacts"_s);
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    app.setDesktopFileName(QStringLiteral(APP_ID));
    app.setApplicationDisplayName(u"Contacts"_s);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral(APP_ID), QIcon(u":/icon.svg"_s)));

    QTranslator plurals, translator;
    if (plurals.load(u":/i18n/waldrich-contacts_en.qm"_s)) // "1 contact", "2 contacts"
        app.installTranslator(&plurals);
    if (translator.load(QLocale(), u"waldrich-contacts"_s, u"_"_s, u":/i18n"_s))
        app.installTranslator(&translator);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(u"file"_s, u"A file of contacts to import (.vcf)"_s, u"[file]"_s);
    parser.process(app);
    const QString file = parser.positionalArguments().isEmpty() ? QString() : QFileInfo(parser.positionalArguments().constFirst()).absoluteFilePath();

    const QString name = QStringLiteral(APP_ID) + u".Window"_s;
    Door door;
    auto bus = QDBusConnection::sessionBus();
    bus.registerObject(u"/Window"_s, &door, QDBusConnection::ExportScriptableContents);
    if (bus.isConnected() && !bus.registerService(name)) {
        bus.call(QDBusMessage::createMethodCall(name, u"/Window"_s, name, file.isEmpty() ? u"Show"_s : u"Open"_s) << (file.isEmpty() ? QVariant(0LL) : QVariant(file)));
        return 0;
    }
    Mirror mirror;
    mirror.refresh(); // it is asked while the window is made

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.addImageProvider(u"photo"_s, new PhotoProvider(mirror.photos()));
    engine.setInitialProperties({{u"mirror"_s, QVariant::fromValue(&mirror)}});
    engine.loadFromModule("WaldrichContacts", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    const auto come = [&](double id, const QString &file) { QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "come", QVariant(id), QVariant(file)); };
    QObject::connect(&door, &Door::asked, &app, come);
    if (!file.isEmpty())
        come(0, file);
    return app.exec();
}

#include "main.moc"
