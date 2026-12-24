// SPDX-License-Identifier: GPL-3.0-or-later
// What is only of Google. The rest is tst_sync with AS_GOOGLE=1.
#include "desk.h"
#include "service.h"

#include <QDirIterator>
#include <QJsonDocument>
#include <QStandardPaths>

class TstGoogle : public QObject
{
    Q_OBJECT

    static bool inFiles(const Desk &desk, const QByteArray &word)
    {
        for (QDirIterator it(desk.own.path(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            QFile file(it.next());
            if (!file.open(QIODevice::ReadOnly) || file.readAll().contains(word))
                return true;
        }
        return false;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY2(AsGoogle, "run it with AS_GOOGLE=1");
    }

    void theRealPlaces()
    {
        const Google::Places is;
        for (const QString &one : {is.auth, is.token, is.revoke, is.dav})
            QVERIFY(one.startsWith("https://"_L1) && (QUrl(one).host().endsWith(".google.com"_L1) || QUrl(one).host().endsWith(".googleapis.com"_L1)));
        // what lets the program in goes to one host, over https, and nowhere else
        Dav dav(Dav::Contacts);
        dav.setToken(QUrl(is.dav), u"t"_s, &Google::judge);
        QVERIFY(dav.allowed(QUrl(u"https://www.googleapis.com/carddav/v1/principals/x/lists/default/"_s)));
        for (const QString &no : {u"http://www.googleapis.com/"_s, u"https://other.googleapis.com/"_s, u"https://www.googleapis.com:8443/"_s, u"https://contacts.google.com/"_s, u"http://127.0.0.1/"_s})
            QVERIFY2(!dav.allowed(QUrl(no)), qPrintable(no));
    }

    void clientFile()
    {
        QCOMPARE(Google::Client::read("{\"installed\":{\"client_id\":\"1-a\",\"client_secret\":\"b\",\"redirect_uris\":[\"http:\\/\\/localhost\"]}}").id, u"1-a"_s);
        for (const char *bad : {"", "{}", "[]", "{\"web\":{\"client_id\":\"a\"}}", "{\"installed\":{}}", "\x89PNG"})
            QVERIFY2(!Google::Client::read(bad).problem.isEmpty(), bad);
        QCOMPARE(Google::enable(u"123-a.apps"_s).query(), u"project=123"_s);
        QCOMPARE(Google::enable(u"x&y=1"_s).query(), QString());
    }

    void signIn()
    {
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        QFile file(desk.own.filePath(u"client.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"installed\":{\"client_id\":\"77-app.example\",\"client_secret\":\"hush\"}}");
        file.close();
        QCOMPARE(desk.enter(google, {{u"file"_s, file.fileName()}}), QString());
        file.remove();
        const QUrlQuery asked(google.asks);
        const auto value = [&](const char *key) { return asked.queryItemValue(QLatin1StringView(key), QUrl::FullyDecoded); };
        QCOMPARE(value("client_id"), u"77-app.example"_s);
        QCOMPARE(value("response_type"), u"code"_s);
        QCOMPARE(value("scope"), u"https://www.googleapis.com/auth/carddav"_s);
        QCOMPARE(value("code_challenge_method"), u"S256"_s);
        QCOMPARE(value("access_type"), u"offline"_s);
        QVERIFY(value("state").size() == 43 && value("code_challenge").size() == 43);
        QVERIFY(QUrl(value("redirect_uri")).host() == "127.0.0.1"_L1 && QUrl(value("redirect_uri")).port() > 1023);
        QVERIFY(!google.asks.toString().contains("hush"_L1));
        QCOMPARE(desk.store->accounts().size(), 1);
        QCOMPARE(desk.store->accounts().first().user, u"me@example.org"_s);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        // kept in the keyring, and nowhere else
        QVERIFY(desk.secrets.all.value(desk.account).contains("refresh-"_L1));
        desk.store->backup(QDate(2030, 1, 1));
        QVERIFY(!inFiles(desk, "hush") && !inFiles(desk, "refresh-") && !inFiles(desk, "access-") && !inFiles(desk, "77-app"));
        // the same account once more is the same account
        const QString before = desk.account;
        QCOMPARE(desk.enter(google), QString());
        QCOMPARE(desk.account, before);
        QCOMPARE(desk.store->accounts().size(), 1);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        QVERIFY(QUrlQuery(google.asks).queryItemValue(u"state"_s) != value("state")); // for one time only
    }

    void whoKnocks() // others at the door while the browser is waited for
    {
        Server google;
        Desk desk(&google);
        QString url;
        desk.sync->signIn({{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, [&](const QString &to, const QString &) { url = to; });
        QTRY_VERIFY(!url.isEmpty());
        const QUrlQuery asked{QUrl(url)};
        google.challenge = asked.queryItemValue(u"code_challenge"_s).toLatin1();
        const QString door = asked.queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded), state = asked.queryItemValue(u"state"_s);
        for (const QString &bad : {u"/"_s, u"/favicon.ico"_s, u"/?code=4%2Fcode&state=guess"_s, u"/?code=4%2Fcode"_s, u"/?state="_s + state, u"/x?code=1&state="_s + state})
            QCOMPARE(Desk::visit(door + bad), 400);
        QTcpSocket flood; // never ends its request
        flood.connectToHost(QHostAddress::LocalHost, quint16(QUrl(door).port()));
        QVERIFY(flood.waitForConnected());
        flood.write(QByteArray(20'000, 'x'));
        QTRY_COMPARE(flood.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(desk.sync->signing().state, u"waiting"_s);
        QCOMPARE(google.log.size(), 0);
        QCOMPARE(Desk::visit(door + u"/?code=4%2Fcode&state="_s + state), 200);
        QTRY_COMPARE(desk.sync->signing().state, u"done"_s);
        QCOMPARE(Desk::visit(door + u"/?code=4%2Fcode&state="_s + state), 0); // closed
        // nobody comes: stopped
        desk.sync->signIn({{u"client"_s, u"77-app.example"_s}}, [&](const QString &to, const QString &) { url = to; });
        QTRY_COMPARE(desk.sync->signing().state, u"waiting"_s);
        const QString other = QUrlQuery(QUrl(url)).queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded);
        QCOMPARE(Desk::visit(other + u"/"_s), 400);
        desk.sync->stopSignIn();
        QCOMPARE(desk.sync->signing().state, QString());
        QCOMPARE(Desk::visit(other + u"/"_s), 0);
    }

    void notAllowed()
    {
        Server google;
        Desk desk(&google);
        QVERIFY(desk.enter(google, {}).contains("client ID"_L1));
        QVERIFY(desk.enter(google, {{u"file"_s, u"/nowhere"_s}}).size() > 5);
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, u"error=access_denied"_s).contains("wasn't allowed"_L1));
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"hush"_s}}, u"error=admin_policy_enforced"_s).contains("administrator"_L1));
        QVERIFY(desk.enter(google, {{u"client"_s, u"77-app.example"_s}, {u"secret"_s, u"wrong"_s}}).contains("client ID"_L1));
        google.scope = "https://www.googleapis.com/auth/userinfo.email"; // the box was unticked
        QVERIFY(desk.enter(google).contains("wasn't allowed"_L1));
        google.scope = "https://www.googleapis.com/auth/carddav";
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (!path.startsWith("/.well-known"))
                return false;
            google.say(s, 403, "{\"error\":{\"errors\":[{\"reason\":\"accessNotConfigured\"}]}}", {}, "application/json");
            return true;
        };
        QVERIFY(desk.enter(google).contains("enabled"_L1));
        google.trick = {};
        desk.secrets.broken = u"locked"_s;
        QCOMPARE(desk.enter(google), u"locked"_s);
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.sync->next(), 0);
    }

    void anHour()
    {
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.log.clear();
        for (int i = 0; i < 9; ++i) // three hours
            desk.round();
        QCOMPARE(google.asked("POST"), 3);
        QVERIFY(!desk.secrets.all.value(desk.account).contains("access"_L1));
        // it stops working before its time: another one, and nobody notices
        ++google.allowed;
        google.put("a.vcf", vcard("a", "A2"));
        google.log.clear();
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        QCOMPARE(desk.titles(), QStringList{u"A2"_s});
        QCOMPARE(google.asked("POST"), 1);
        // one that gives another sign-in each time
        google.rotates = true;
        for (int i = 0; i < 9; ++i)
            desk.round();
        QVERIFY(desk.secrets.all.value(desk.account).contains(QString::fromLatin1(google.refresh)));
        desk.open();
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
    }

    void overAndAgain() // the sign-in isn't good any more: seven days, or taken away
    {
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.revoked = true;
        desk.rename(u"A"_s, u"Mine"_s);
        desk.make(u"New"_s);
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"password"_s);
        QCOMPARE(desk.sync->next() - desk.clock.up, 60 * Sync::Minute); // not again and again
        google.put("b.vcf", vcard("b", "B"));
        desk.open();
        QCOMPARE(desk.store->unsent(desk.account), 2);
        QCOMPARE(desk.titles(), (QStringList{u"Mine"_s, u"New"_s}));
        // somebody else signs in: nothing is mixed
        const QString mine = desk.account;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (path.startsWith("/.well-known"))
                google.say(s, 207, Server::multi("<d:response><d:href>/</d:href><d:propstat><d:prop><c:addressbook-home-set><d:href>/carddav/v1/principals/other%40example.org/lists/</d:href></c:addressbook-home-set></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"));
            else if (path.contains("/other%40"))
                google.say(s, 207, Server::multi({}));
            else
                return false;
            return true;
        };
        QVERIFY(desk.enter(google, {{u"account"_s, mine}}).contains("other@example.org"_L1));
        QCOMPARE(QUrlQuery(google.asks).queryItemValue(u"login_hint"_s, QUrl::FullyDecoded), u"me@example.org"_s);
        QCOMPARE(desk.store->unsent(mine), 2);
        google.trick = {};
        QCOMPARE(desk.enter(google, {{u"account"_s, mine}}), QString());
        desk.round();
        QCOMPARE(desk.store->unsent(mine), 0);
        QCOMPARE(desk.titles(), (QStringList{u"B"_s, u"Mine"_s, u"New"_s}));
        QCOMPARE(google.count(), 3);
        QCOMPARE(desk.told(), QStringList());
    }

    void tooManyRequests_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("403 without a word") << 403 << QByteArray(); // as the one for calendars does
        QTest::newRow("403 in words") << 403 << QByteArray("{\"error\":{\"errors\":[{\"reason\":\"rateLimitExceeded\"}]}}");
        QTest::newRow("429") << 429 << QByteArray();
        QTest::newRow("503") << 503 << QByteArray();
    }
    void tooManyRequests()
    {
        QFETCH(int, code);
        QFETCH(QByteArray, body);
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.put("b.vcf", vcard("b", "B"));
        desk.rename(u"A"_s, u"A2"_s);
        desk.make(u"New"_s);
        int left = 1000;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (path == "/token" || left-- <= 0)
                return false;
            google.say(s, code, body, left == 999 ? "Retry-After: 600\r\n" : "");
            return true;
        };
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        QCOMPARE(desk.sync->next() - desk.clock.up, 10 * Sync::Minute); // as it asked
        for (int i = 0; i < 6; ++i) {
            desk.clock.up = desk.sync->next();
            desk.sync->check();
            desk.settle();
        }
        QCOMPARE(desk.sync->next() - desk.clock.up, 60 * Sync::Minute);
        QCOMPARE(desk.told(), QStringList()); // nothing was given up
        left = 0;
        desk.sync->now();
        desk.settle();
        desk.round();
        QCOMPARE(desk.store->unsent(desk.account), 0);
        QCOMPARE(desk.titles(), (QStringList{u"A2"_s, u"B"_s, u"New"_s}));
        QCOMPARE(google.count(), 3);
    }

    void switchedOff() // the project doesn't have the CardDAV API
    {
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        bool off = true;
        google.trick = [&](QTcpSocket *s, const QByteArray &, const QByteArray &path, const QByteArray &) {
            if (!off || !path.startsWith("/carddav"))
                return false;
            google.say(s, 403, "{\"error\":{\"code\":403,\"status\":\"PERMISSION_DENIED\",\"details\":[{\"reason\":\"SERVICE_DISABLED\"}]}}", {}, "application/json");
            return true;
        };
        QVERIFY(desk.enter(google).contains("CardDAV API"_L1));
        const QString page = u"https://console.cloud.google.com/apis/library/carddav.googleapis.com?project=77"_s;
        QCOMPARE(desk.sync->signing().page, page);
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.secrets.all.size(), 0);
        off = false;
        QCOMPARE(desk.enter(google), QString());
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        // and later
        off = true;
        desk.round();
        QCOMPARE(desk.sync->status(desk.account).state, u"error"_s);
        QVERIFY(desk.sync->status(desk.account).problem.contains("CardDAV API"_L1));
        QCOMPARE(desk.sync->status(desk.account).page, page);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
        off = false;
        desk.sync->now();
        desk.settle();
        QCOMPARE(desk.sync->status(desk.account).state, u"fine"_s);
        QCOMPARE(desk.sync->status(desk.account).page, QString());
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    void takenAway()
    {
        Server google;
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        QVERIFY(desk.sync->remove(desk.account));
        QTRY_VERIFY(google.revoked);
        QCOMPARE(desk.secrets.all.size(), 0);
        QCOMPARE(desk.store->accounts().size(), 0);
        QCOMPARE(desk.told(), QStringList());
        QCOMPARE(desk.sync->next(), 0);
        // without a network it is said that Google doesn't know
        google.revoked = false;
        QCOMPARE(desk.enter(google), QString());
        google.off();
        QVERIFY(desk.sync->remove(desk.account));
        QTRY_COMPARE(desk.told(), QStringList{u"revoke"_s});
        QCOMPARE(desk.secrets.all.size(), 0);
    }

    void whichRequests() // what its documentation says: POST for a new one, If-Match for a change, and never If-None-Match alone
    {
        Server google;
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        QHash<QByteArray, QHash<QByteArray, QByteArray>> asked;
        QByteArray sent;
        google.trick = [&](QTcpSocket *, const QByteArray &method, const QByteArray &path, const QByteArray &body) {
            asked[method] = google.last;
            if (method == "POST" && path == Work)
                sent = body;
            return false;
        };
        desk.make(u"New"_s, {{u"birthday"_s, u"--02-29"_s}, {u"phones"_s, Desk::phone(u"+55 47 3333-0001"_s)}});
        desk.settle();
        desk.rename(u"New"_s, u"New2"_s);
        desk.settle();
        desk.remove(u"New2"_s);
        desk.settle();
        QVERIFY(sent.contains("VERSION:3.0\r\n") && sent.contains("BDAY:--0229\r\n") && sent.contains("N:;New;;;\r\n") && sent.contains("FN:New\r\n"));
        QVERIFY(asked.contains("POST") && !asked["POST"].contains("if-match"));
        QVERIFY(asked["PUT"].value("if-match").startsWith('"') && asked["DELETE"].value("if-match").startsWith('"'));
        QCOMPARE(asked["PUT"].value("content-type"), "text/vcard; charset=utf-8");
        QCOMPARE(google.count(), 0);
        QCOMPARE(desk.store->count({}), 0);
    }

    void movedHome() // it wants to be asked again where the contacts are, and answers something else
    {
        Server google;
        google.put("a.vcf", vcard("a", "A"));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        const QString book = desk.work();
        google.log.clear();
        desk.round();
        QCOMPARE(google.asked("PROPFIND"), 1);
        desk.clock.up += 15 * 24 * 60 * Sync::Minute;
        desk.sync->check();
        desk.settle();
        QVERIFY(google.log.contains("PROPFIND /.well-known/carddav"));
        QCOMPARE(desk.work(), book);
        QCOMPARE(desk.titles(), QStringList{u"A"_s});
    }

    void emptyThere() // nothing in the book by mistake: everything stays, and the person is asked
    {
        Server google;
        for (int i = 0; i < 5; ++i)
            google.put(QByteArray::number(i), vcard(QByteArray::number(i), "E" + QByteArray::number(i)));
        Desk desk(&google);
        QCOMPARE(desk.enter(google), QString());
        google.book = false;
        desk.round();
        QCOMPARE(desk.titles().size(), 5);
        google.book = true;
        for (int i = 0; i < 5; ++i)
            google.drop(QByteArray::number(i));
        desk.round();
        QCOMPARE(desk.titles().size(), 5);
        QVERIFY(!desk.store->folder(desk.work())->doubt.isEmpty());
    }

    void whatTheServiceTells()
    {
        Server google;
        FakeClock clock;
        FakeSecrets secrets;
        QTemporaryDir own;
        Store store(own.path());
        QCOMPARE(store.open(QDate(2025, 12, 24), clock.now), Store::Fine);
        Service service(&store, &clock, &secrets, google.places());
        service.start(Store::Fine);
        const auto state = [&] { return QJsonDocument::fromJson(service.State().toUtf8()); };
        QCOMPARE(state()["signIn"_L1]["state"_L1].toString(), QString());
        service.SignIn(u"{\"client\":\"77-app.example\",\"secret\":\"hush\"}"_s);
        QTRY_COMPARE(state()["signIn"_L1]["state"_L1].toString(), u"waiting"_s);
        QVERIFY(!service.State().contains("hush"_L1));
        service.StopSignIn();
        QCOMPARE(state()["signIn"_L1]["state"_L1].toString(), QString());
    }
};

QTEST_GUILESS_MAIN(TstGoogle)
#include "tst_google.moc"
