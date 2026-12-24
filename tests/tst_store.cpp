// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcp.h"
#include "rig.h"
#include "service.h"

#include <QJsonDocument>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>
#include <sys/resource.h>

namespace
{
QJsonObject json(const QByteArray &text)
{
    QJsonParseError error;
    const QJsonObject out = QJsonDocument::fromJson(text, &error).object();
    if (error.error)
        qFatal("%s: %s", qPrintable(error.errorString()), text.constData());
    return out;
}

struct Desk { // everything but the bus
    QTemporaryDir own;
    QString folder;
    FakeClock clock;
    std::unique_ptr<Store> store;
    std::unique_ptr<Keeper> keeper;
    Store::Opened how = Store::Failed;

    explicit Desk(const QString &where = {}) : folder(where.isEmpty() ? own.path() + u"/data"_s : where)
    {
        open();
    }
    void open()
    {
        keeper.reset();
        store.reset();
        store = std::make_unique<Store>(folder);
        how = store->open(QDateTime::fromMSecsSinceEpoch(clock.now, clock.where).date(), clock.now);
        keeper = std::make_unique<Keeper>(store.get(), &clock);
        keeper->start();
    }
    qint64 add(const QByteArray &fields)
    {
        const QJsonObject out = keeper->save(json(fields));
        const QString problem = keeper->problem();
        if (!problem.isEmpty())
            qWarning("%s", qPrintable(problem));
        QCoreApplication::processEvents();
        return out.value("id"_L1).toInteger();
    }
    QStringList names() const
    {
        QStringList out;
        const QJsonArray all = keeper->list();
        for (const auto &one : all)
            out << one["name"_L1].toString();
        out.sort();
        return out;
    }
    QStringList found(const QString &words) const
    {
        QStringList out;
        const QJsonArray all = keeper->search(words, 50);
        for (const auto &one : all)
            out << one["name"_L1].toString();
        return out;
    }
    QByteArray card(qint64 id) const { return store->item(id).card; }
    QByteArray essence(qint64 id) const { return Contact::essence(Card::one(card(id))); }
    QJsonObject take(const QByteArray &file, bool update, const QString &book = u"local"_s)
    {
        QJsonObject got;
        bool done = false;
        keeper->take(std::make_shared<Card::Read>(Card::read(file)), book, update, [&](const QJsonObject &out) { got = out; done = true; });
        if (!QTest::qWaitFor([&] { return done; }, 60'000))
            qFatal("the import doesn't end");
        return got;
    }
};

void spoil(const QString &path, qint64 at, const QByteArray &with)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    file.seek(at < 0 ? file.size() + at : at);
    file.write(with);
}
}

class TstStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void keepsWhatItSaid()
    {
        Desk desk;
        QCOMPARE(desk.how, Store::Fine);
        QCOMPARE(desk.keeper->books().size(), 1);
        const qint64 id = desk.add(R"({"first":"Ana","last":"Lima","phones":[{"value":"+55 47 99999-0001","kind":"mobile"},{"value":"47 3333-0002","label":"Boat"}],"emails":[{"value":"ana@example.org","kind":"home"}],
            "addresses":[{"street":"Rua A, 1","city":"Ilha","kind":"home"}],"company":"Boats; Co","birthday":"--02-29","notes":"One\nTwo, three","labels":["Family","Sea"]})");
        const QJsonObject was = desk.keeper->contact(id);
        desk.open();
        QCOMPARE(desk.how, Store::Fine);
        QCOMPARE(desk.names(), QStringList{u"Ana Lima"_s});
        QCOMPARE(desk.keeper->contact(id), was);
        QCOMPARE(was["company"_L1].toString(), u"Boats; Co"_s);
        QCOMPARE(was["notes"_L1].toString(), u"One\nTwo, three"_s);
        QCOMPARE(was["phones"_L1][1]["label"_L1].toString(), u"Boat"_s);
        QCOMPARE(was["addresses"_L1][0]["street"_L1].toString(), u"Rua A, 1"_s);
        QCOMPARE(was["labels"_L1].toArray(), (QJsonArray{u"Family"_s, u"Sea"_s}));
    }

    void changesAndUndo()
    {
        Desk desk;
        const qint64 id = desk.add(R"({"first":"Ana","phones":[{"value":"1111111","kind":"mobile"}]})");
        const QByteArray was = desk.essence(id);
        const QJsonObject seen = desk.keeper->contact(id);
        const QJsonObject one = desk.keeper->save({{u"id"_s, id}, {u"title"_s, u"Pilot"_s}, {u"phones"_s, QJsonArray{QJsonObject{{u"id"_s, seen["phones"_L1][0]["id"_L1]}, {u"gone"_s, true}}, QJsonObject{{u"value"_s, u"2222222"_s}}}}});
        QCOMPARE(desk.keeper->contact(id)["phones"_L1].toArray().size(), 1);
        QCOMPARE(desk.keeper->contact(id)["phones"_L1][0]["value"_L1].toString(), u"2222222"_s);
        // the same field was changed by somebody else in the meantime: it isn't written over
        QVERIFY(desk.keeper->save({{u"id"_s, id}, {u"title"_s, u"Cook"_s}, {u"was"_s, QJsonObject{{u"title"_s, QString()}}}})["clash"_L1].toBool());
        QCOMPARE(desk.keeper->contact(id)["title"_L1].toString(), u"Pilot"_s);
        // without a change there is nothing to undo
        QVERIFY(!desk.keeper->save({{u"id"_s, id}, {u"title"_s, u"Pilot"_s}}).contains("undo"_L1));
        QVERIFY(desk.keeper->undo(one["undo"_L1].toString(), false)["done"_L1].toBool());
        QCOMPARE(desk.essence(id), was);
        desk.keeper->undo(one["undo"_L1].toString(), false);
        QVERIFY(!desk.keeper->problem().isEmpty()); // only once
        const QString gone = desk.keeper->remove({id})["undo"_L1].toString();
        QCOMPARE(desk.names(), QStringList());
        desk.open(); // also after a restart
        QVERIFY(desk.keeper->undo(gone, false)["done"_L1].toBool());
        QCOMPARE(desk.names(), QStringList{u"Ana"_s});
        QCOMPARE(desk.store->all(u"local"_s).size(), 1);
        QCOMPARE(desk.essence(desk.store->all(u"local"_s)[0]), was);
    }

    void otherBook()
    {
        Desk desk;
        const QString work = desk.keeper->saveBook({{u"name"_s, u"Work"_s}});
        const qint64 id = desk.add(R"({"first":"A"})");
        const QJsonObject out = desk.keeper->save({{u"id"_s, id}, {u"book"_s, work}});
        QCOMPARE(desk.names(), QStringList{u"A"_s});
        QCOMPARE(desk.keeper->list()[0]["book"_L1].toString(), work);
        desk.keeper->undo(out["undo"_L1].toString(), false);
        QCOMPARE(desk.names(), QStringList{u"A"_s});
        QCOMPARE(desk.keeper->list()[0]["book"_L1].toString(), u"local"_s);
        desk.keeper->saveBook({{u"id"_s, u"local"_s}, {u"hidden"_s, true}});
        QCOMPARE(desk.names(), QStringList());
        QCOMPARE(desk.found(u"A"_s), QStringList());
        desk.keeper->removeBook(u"local"_s);
        QCOMPARE(desk.keeper->problem(), QString());
        QCOMPARE(desk.keeper->books().size(), 1);
        QVERIFY(QFile::exists(desk.folder + u"/backups/before-removal.db"_s));
    }

    void nothingWrongIsSaved_data()
    {
        QTest::addColumn<QByteArray>("fields");
        QTest::newRow("nothing") << QByteArray(R"({})");
        QTest::newRow("blank") << QByteArray(R"({"first":"  ","phones":[{"value":" "}]})");
        QTest::newRow("no such day") << QByteArray(R"({"first":"x","birthday":"1985-02-30"})");
        QTest::newRow("not a day") << QByteArray(R"({"first":"x","birthday":"soon"})");
        QTest::newRow("book") << QByteArray(R"({"first":"x","book":"nope"})");
        QTest::newRow("gone") << QByteArray(R"({"id":77,"first":"x"})");
        QTest::newRow("too long") << "{\"first\":\"" + QByteArray(30'000'000, 'x') + "\"}";
    }
    void nothingWrongIsSaved()
    {
        QFETCH(QByteArray, fields);
        Desk desk;
        QCOMPARE(desk.keeper->save(json(fields)), QJsonObject());
        QVERIFY(!desk.keeper->problem().isEmpty());
        QCOMPARE(desk.store->count({}), 0);
    }

    void search()
    {
        Desk desk;
        desk.add(R"({"first":"Conceição","last":"Araújo","company":"Pão & Cia","phones":[{"value":"+55 (47) 99888-7766"}]})");
        desk.add(R"({"first":"João","last":"Conde","phones":[{"value":"047 3333-1234"}],"notes":"likes araujo"})");
        desk.add(R"({"first":"Οδυσσέας","last":"Ελύτης","emails":[{"value":"poet@example.gr"}]})");
        desk.add(R"({"first":"太郎","last":"山田","phones":[{"value":"٠٩٠١٢٣٤٥٦٧"}]})");
        desk.add(R"({"first":"Straße","last":"Łukasz"})");
        QCOMPARE(desk.found(u"CONCEICAO"_s), QStringList{u"Conceição Araújo"_s});
        QCOMPARE(desk.found(u"araujo"_s).value(0), u"Conceição Araújo"_s); // the name is before the notes
        QCOMPARE(desk.found(u"conce ara"_s), QStringList{u"Conceição Araújo"_s});
        QCOMPARE(desk.found(u"con"_s), (QStringList{u"Conceição Araújo"_s, u"João Conde"_s})); // who starts with it is first
        QCOMPARE(desk.found(u"pao"_s), QStringList{u"Conceição Araújo"_s});
        QCOMPARE(desk.found(u"οδυσσεας"_s), QStringList{u"Οδυσσέας Ελύτης"_s});
        QCOMPARE(desk.found(u"山田"_s).size(), 1);
        QCOMPARE(desk.found(u"strasse"_s).size(), 1);
        QCOMPARE(desk.found(u"lukasz"_s).size(), 1);
        for (const QString &number : {u"47998887766"_s, u"+55 47 99888-7766"_s, u"0055 47 998887766"_s, u"998887766"_s, u"(47) 9 9888 7766"_s, u"9888"_s, u"99888 7766"_s})
            QVERIFY2(desk.found(number) == QStringList{u"Conceição Araújo"_s}, qPrintable(number + u": "_s + desk.found(number).join(u", "_s)));
        QCOMPARE(desk.found(u"0901234567"_s).size(), 1); // other digits
        for (const QString &nothing : {u"  "_s, u"%_'"_s, u"zzz"_s, u"\"*"_s, u"123456789"_s})
            QCOMPARE(desk.found(nothing).size(), 0);
    }

    void birthdays()
    {
        Desk desk;
        desk.add(R"({"first":"Leap","birthday":"1996-02-29"})");
        desk.add(R"({"first":"No year","birthday":"--02-29"})");
        desk.add(R"({"first":"New Year","birthday":"2000-01-01"})");
        desk.add(R"({"first":"Not yet","birthday":"2027-01-01"})");
        const auto on = [&](const QDate &from, const QDate &to) {
            QStringList out;
            const QJsonArray all = desk.keeper->birthdays(from, to);
            for (const auto &one : all)
                out << one["name"_L1].toString() + u' ' + one["date"_L1].toString() + (one["age"_L1].isDouble() ? u' ' + QString::number(one["age"_L1].toInt()) : QString());
            out.sort();
            return out;
        };
        QCOMPARE(on({2026, 2, 1}, {2026, 3, 31}), (QStringList{u"Leap 2026-02-28 30"_s, u"No year 2026-02-28"_s}));
        QCOMPARE(on({2028, 2, 28}, {2028, 2, 28}), QStringList());
        QCOMPARE(on({2028, 2, 29}, {2028, 2, 29}), (QStringList{u"Leap 2028-02-29 32"_s, u"No year 2028-02-29"_s}));
        QCOMPARE(on({2025, 12, 30}, {2026, 1, 2}), QStringList{u"New Year 2026-01-01 26"_s}); // over the end of the year
        QCOMPARE(on({2026, 12, 30}, {2027, 1, 2}), (QStringList{u"New Year 2027-01-01 27"_s, u"Not yet 2027-01-01 0"_s}));
        QCOMPARE(desk.keeper->birthdays({}, {}).size(), 0);
        QCOMPARE(desk.keeper->birthdays({2026, 1, 2}, {2026, 1, 1}).size(), 0);
        QCOMPARE(desk.keeper->birthdays({1, 1, 1}, {9999, 1, 1}).size(), 0);
    }

    // ---- the same one twice

    void duplicates()
    {
        Desk desk;
        const auto groups = [&] {
            QStringList out;
            const QJsonArray all = desk.keeper->duplicates();
            for (const auto &one : all) {
                QStringList names;
                const QJsonArray ids = one["ids"_L1].toArray();
                for (const auto &id : ids)
                    names << QString::number(id.toInt());
                out << one["why"_L1].toString() + u' ' + names.join(u',');
            }
            out.sort();
            return out;
        };
        const qint64 a = desk.add(R"({"first":"João","last":"Silva","phones":[{"value":"+55 47 99999-0001"}]})");
        const qint64 b = desk.add(R"({"first":"JOAO","last":"SILVA"})");
        const qint64 c = desk.add(R"({"shown":"Silva, João","phones":[{"value":"1112223"}]})");
        const qint64 d = desk.add(R"({"first":"Maria","last":"Silva","phones":[{"value":"4733330000"}]})");
        desk.add(R"({"first":"Rui","last":"Costa","phones":[{"value":"4733330000"}],"emails":[{"value":"office@example.org"}]})"); // the same office, another person
        const qint64 f = desk.add(R"({"first":"Maria","phones":[{"value":"(47) 3333-0000"}]})");
        const qint64 g = desk.add(R"({"first":"Bia","emails":[{"value":"bia@example.org"}]})");
        const qint64 h = desk.add(R"({"emails":[{"value":"Bia@Example.org"}]})");
        desk.add(R"({"first":"João","last":"Souza"})");
        const QStringList want{u"email %1,%2"_s.arg(g).arg(h), u"name %1,%2,%3"_s.arg(a).arg(b).arg(c), u"phone %1,%2"_s.arg(d).arg(f)};
        QCOMPARE(groups(), want);
        QCOMPARE(desk.store->count({}), 9); // only an idea
        desk.keeper->apart({d, f});
        desk.open();
        QCOMPARE(groups(), (QStringList{want[0], want[1]}));
    }

    void merging()
    {
        Desk desk;
        const QByteArray files = "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:a\r\nFN:Ana Lima\r\nN:Lima;Ana;;;\r\nTEL;TYPE=CELL:+55 47 99999-0001\r\nX-ONE:1\r\nPHOTO;ENCODING=b;TYPE=JPEG:/9j/AAAA\r\nORG:Boats\r\nEND:VCARD\r\n"
                                 "BEGIN:VCARD\r\nVERSION:2.1\r\nUID:b\r\nFN;CHARSET=ISO-8859-1;ENCODING=QUOTED-PRINTABLE:Ana L=EDma\r\nN:L\r\nTEL;HOME:47 99999-0001\r\nTEL;WORK:47 3333-0002\r\nX-TWO:2\r\nPHOTO;JPEG;BASE64:/9j/BBBB\r\n\r\nORG:Tea\r\nBDAY:19850412\r\nEND:VCARD\r\n"
                                 "BEGIN:VCARD\r\nVERSION:4.0\r\nUID:c\r\nFN:Aninha\r\nBDAY:--0413\r\nGENDER:F\r\nNOTE:Sea\r\nEND:VCARD\r\n";
        QCOMPARE(desk.take(files, false)["added"_L1].toInt(), 3);
        const QList<qint64> ids = desk.store->all(u"local"_s);
        QList<QByteArray> was;
        for (const qint64 id : ids)
            was << desk.card(id);
        const QJsonObject look = desk.keeper->merge(ids, true)["contact"_L1].toObject();
        QCOMPARE(desk.store->count({}), 3); // looking changes nothing
        const QString token = desk.keeper->merge(ids, false)["undo"_L1].toString();
        QCOMPARE(desk.keeper->problem(), QString());
        QCOMPARE(desk.names(), QStringList{u"Ana Lima"_s});
        QJsonObject now = desk.keeper->contact(ids[0]);
        for (const QString &key : {u"name"_s, u"phones"_s, u"notes"_s, u"nick"_s, u"birthday"_s, u"others"_s})
            QCOMPARE(now[key], look[key]);
        const QByteArray card = desk.card(ids[0]);
        for (const char *what : {"99999-0001", "3333-0002", "X-ONE:1", "X-TWO:2", "GENDER:F", "/9j/AAAA", "/9j/BBBB", "ORG:Boats", "Tea", "Aninha", "Sea", "04-13", "BDAY:1985"})
            QVERIFY2(card.contains(what), what);
        QCOMPARE(now["phones"_L1].toArray().size(), 2); // the same number written in two ways is one
        // much later, after a restart
        for (int i = 0; i < 5; ++i)
            desk.add(R"({"first":"Other"})");
        desk.open();
        QCOMPARE(desk.keeper->undos()[0]["kind"_L1].toString(), u"merge"_s);
        QVERIFY(desk.keeper->undo(token, false)["done"_L1].toBool());
        QCOMPARE(desk.store->count({}), 8);
        QList<QByteArray> back;
        for (const qint64 id : desk.store->all(u"local"_s))
            if (!desk.card(id).contains("Other"))
                back << desk.card(id);
        std::sort(back.begin(), back.end());
        std::sort(was.begin(), was.end());
        QCOMPARE(back, was); // letter by letter
        for (const QList<qint64> &bad : {QList<qint64>{}, QList<qint64>{ids[0]}, QList<qint64>{ids[0], ids[0]}, QList<qint64>{ids[0], 99'999}}) {
            QCOMPARE(desk.keeper->merge(bad, false), QJsonObject());
            QVERIFY(!desk.keeper->problem().isEmpty());
        }
        QCOMPARE(desk.store->count({}), 8);
    }

    void undoneAfterAChange() // it asks before it takes away what was written after it
    {
        Desk desk;
        const qint64 a = desk.add(R"({"first":"Ana"})"), b = desk.add(R"({"first":"Ana","title":"Pilot"})");
        const QString token = desk.keeper->merge({a, b}, false)["undo"_L1].toString();
        desk.keeper->save({{u"id"_s, a}, {u"notes"_s, u"written later"_s}});
        QCOMPARE(desk.keeper->undo(token, false)["changed"_L1].toString(), u"Ana"_s);
        QCOMPARE(desk.store->count({}), 1);
        QVERIFY(desk.keeper->undo(token, true)["done"_L1].toBool());
        QCOMPARE(desk.store->count({}), 2);
    }

    void manyUndos()
    {
        Desk desk;
        const qint64 id = desk.add(R"({"first":"Ana"})"), b = desk.add(R"({"first":"Ana"})");
        const QString token = desk.keeper->merge({id, b}, false)["undo"_L1].toString();
        for (int i = 0; i < Store::MostUndos * 2; ++i)
            desk.keeper->save({{u"id"_s, id}, {u"title"_s, QString::number(i)}});
        QVERIFY(desk.store->undos().size() <= Store::MostUndos);
        qInfo("a merge after %d changes: %s", Store::MostUndos * 2, desk.keeper->undos().isEmpty() ? "forgotten" : "still there");
        QVERIFY(desk.keeper->undo(token, true)["done"_L1].toBool());
        QCOMPARE(desk.store->count({}), 2);
    }

    // ---- the disk

    void damage_data()
    {
        QTest::addColumn<QString>("how");
        QTest::addColumn<int>("opened");
        QTest::addColumn<bool>("there");
        QTest::newRow("cut") << u"cut"_s << int(Store::FromTwin) << true;
        QTest::newRow("empty") << u"empty"_s << int(Store::FromTwin) << true;
        QTest::newRow("garbage") << u"garbage"_s << int(Store::FromTwin) << true;
        QTest::newRow("one letter") << u"letter"_s << int(Store::FromTwin) << true;
        QTest::newRow("gone") << u"gone"_s << int(Store::FromTwin) << true;
        QTest::newRow("twin") << u"twin"_s << int(Store::Fine) << true;
        QTest::newRow("both") << u"both"_s << int(Store::FromCopy) << false; // the copy is of the morning
        QTest::newRow("all") << u"all"_s << int(Store::Empty) << false;
    }
    void damage()
    {
        QFETCH(QString, how);
        QFETCH(int, opened);
        QFETCH(bool, there);
        Desk desk;
        desk.add(R"({"first":"Early"})");
        desk.store->backup(QDate(2025, 12, 25));
        desk.add(R"({"first":"LateLetter"})");
        const QString main = desk.folder + u"/contacts.db"_s, twin = main + u".twin"_s;
        desk.keeper.reset();
        desk.store.reset();
        const auto ruin = [](const QString &path) { spoil(path, 0, QByteArray(3000, 'x')); };
        if (how == "cut"_L1)
            QFile::resize(main, QFileInfo(main).size() / 2);
        else if (how == "empty"_L1)
            QFile::resize(main, 0);
        else if (how == "gone"_L1)
            QFile::remove(main);
        else if (how == "letter"_L1) { // SQLite itself doesn't see this
            QFile file(main);
            QVERIFY(file.open(QIODevice::ReadWrite));
            const QByteArray all = file.readAll();
            const qsizetype at = all.indexOf("FN:LateLetter");
            QVERIFY(at > 0);
            file.close();
            spoil(main, at + 4, "u");
        } else if (how == "twin"_L1)
            ruin(twin);
        else
            ruin(main);
        if (how == "both"_L1 || how == "all"_L1)
            ruin(twin);
        if (how == "all"_L1)
            for (const QString &name : QDir(desk.folder + u"/backups"_s).entryList(QDir::Files))
                ruin(desk.folder + u"/backups/"_s + name);
        desk.open();
        QCOMPARE(int(desk.how), opened);
        QCOMPARE(desk.names(), (how == "all"_L1 ? QStringList() : there ? QStringList{u"Early"_s, u"LateLetter"_s} : QStringList{u"Early"_s}));
        if (how == "garbage"_L1 || how == "both"_L1 || how == "all"_L1)
            QVERIFY(!QDir(desk.folder).entryList({u"contacts.db.broken-*"_s}).isEmpty()); // nothing is thrown away
        QVERIFY(desk.add(R"({"first":"After"})"));
        desk.open();
        QCOMPARE(int(desk.how), int(Store::Fine));
        QVERIFY(desk.names().contains(u"After"_s));
    }

    void copies()
    {
        Desk desk;
        const QDir folder(desk.folder + u"/backups"_s);
        desk.store->backup(QDate(2025, 12, 1));
        QCOMPARE(folder.entryList(QDir::Files).size(), 0); // nothing to copy
        desk.add(R"({"first":"x"})");
        for (int i = 0; i < 20; ++i)
            desk.store->backup(QDate(2025, 12, 1).addDays(i));
        const QStringList names = folder.entryList(QDir::Files, QDir::Name);
        QCOMPARE(names.size(), Store::Copies);
        QCOMPARE(names.last(), u"2025-12-20.db"_s);
        QCOMPARE(names.first(), u"2025-12-07.db"_s);
        QCOMPARE(int(QFileInfo(desk.folder + u"/contacts.db"_s).permissions() & (QFile::ReadGroup | QFile::ReadOther)), 0);
        QCOMPARE(int(QFileInfo(folder.filePath(names.first())).permissions() & (QFile::ReadGroup | QFile::ReadOther)), 0);
    }

    void fullDisk()
    {
        // a file can't grow past this, which is what a full disk looks like from here
        Desk desk;
        const qint64 a = desk.add(R"({"first":"Before"})"), b = desk.add(R"({"first":"Before","title":"Too"})");
        signal(SIGXFSZ, SIG_IGN);
        rlimit old;
        getrlimit(RLIMIT_FSIZE, &old);
        rlimit tight{rlim_t(QFileInfo(desk.folder + u"/contacts.db"_s).size()), old.rlim_max};
        QVERIFY(setrlimit(RLIMIT_FSIZE, &tight) == 0);
        const QJsonObject out = desk.keeper->save({{u"first"_s, u"Big"_s}, {u"notes"_s, QString(90'000, u'x')}});
        const QString why = desk.keeper->problem();
        const QJsonObject merged = desk.keeper->merge({a, b}, false);
        setrlimit(RLIMIT_FSIZE, &old);
        QCOMPARE(out, QJsonObject());
        QVERIFY(!why.isEmpty());
        QVERIFY(merged.isEmpty() == !desk.keeper->problem().isEmpty());
        QCOMPARE(desk.store->count({}), merged.isEmpty() ? 2 : 1);
        if (!merged.isEmpty())
            desk.keeper->undo(merged["undo"_L1].toString(), false);
        QCOMPARE(desk.names(), (QStringList{u"Before"_s, u"Before"_s}));
        QVERIFY(desk.add(R"({"first":"Room again"})"));
        desk.open();
        QCOMPARE(int(desk.how), int(Store::Fine));
        QCOMPARE(desk.names().size(), 3);
    }

    // ---- files

    void importing()
    {
        Desk desk;
        const QByteArray one = "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:a\r\nFN:A\r\nX-ODD;P=1:kept\r\nEND:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nFN:No name\r\nTEL:1\r\nEND:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nEND:VCARD\r\n";
        QJsonObject out = desk.take(one, false);
        QCOMPARE(out["added"_L1].toInt(), 2);
        QCOMPARE(out["bad"_L1].toInt(), 1);
        for (int i = 0; i < 2; ++i) { // never twice, also those without a UID
            const QJsonObject again = desk.take(one, i);
            QCOMPARE(again["added"_L1].toInt(), 0);
            QCOMPARE(again["kept"_L1].toInt(), 2);
        }
        QCOMPARE(desk.store->count({}), 2);
        QByteArray changed = one;
        changed.replace("FN:A\r\n", "FN:B\r\n");
        const QJsonObject look = desk.keeper->look(Card::read(changed), u"local"_s);
        QCOMPARE(look["changed"_L1].toInt(), 1);
        QCOMPARE(look["same"_L1].toInt(), 1);
        QCOMPARE(look["fresh"_L1].toInt(), 0);
        QCOMPARE(desk.take(changed, false)["kept"_L1].toInt(), 2);
        QCOMPARE(desk.names(), (QStringList{u"A"_s, u"No name"_s}));
        out = desk.take(changed, true);
        QCOMPARE(out["updated"_L1].toInt(), 1);
        QCOMPARE(desk.names(), (QStringList{u"B"_s, u"No name"_s}));
        desk.keeper->undo(out["undo"_L1].toString(), false);
        QCOMPARE(desk.names(), (QStringList{u"A"_s, u"No name"_s}));

        // out and in again in an empty place: the same
        const QString path = desk.own.path() + u"/out.vcf"_s;
        QCOMPARE(desk.keeper->write(path, {}, {}), 2);
        Desk other;
        const Card::Read back = Keeper::readFile(path);
        QCOMPARE(back.problem, QString());
        QCOMPARE(back.cards.size(), 2);
        QCOMPARE(other.keeper->look(back, u"local"_s)["fresh"_L1].toInt(), 2);
        QCOMPARE(desk.keeper->look(back, u"local"_s)["same"_L1].toInt(), 2);
        QVERIFY(back.cards.first().bytes().contains("X-ODD;P=1:kept"));
        // only some, and nothing over a folder
        QCOMPARE(desk.keeper->write(path, {}, {desk.store->all(u"local"_s)[0]}), 1);
        QCOMPARE(Keeper::readFile(path).cards.size(), 1);
        QCOMPARE(desk.keeper->write(desk.own.path(), {}, {}), -1);
        QVERIFY(!desk.keeper->problem().isEmpty());
    }

    void twoWithOneUid() // of a program that doesn't know what it is: both of them come, and the same one once
    {
        const auto one = [](const QByteArray &name) { return "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:x\r\nFN:" + name + "\r\nEND:VCARD\r\n"; };
        Desk desk;
        const QByteArray file = one("A") + one("B") + one("A");
        const QJsonObject out = desk.take(file, false);
        QCOMPARE(out["added"_L1].toInt(), 2);
        QCOMPARE(out["kept"_L1].toInt(), 1);
        QCOMPARE(desk.names(), (QStringList{u"A"_s, u"B"_s}));
        QCOMPARE(desk.take(file, true)["added"_L1].toInt(), 0);
        QCOMPARE(desk.names(), (QStringList{u"A"_s, u"B"_s}));
    }

    void hostileFiles_data()
    {
        QTest::addColumn<QByteArray>("file");
        const auto card = [](const QByteArray &lines) { return "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:x\r\n" + lines + "\r\nEND:VCARD\r\n"; };
        QTest::newRow("nothing") << QByteArray();
        QTest::newRow("zeros") << QByteArray(1'000'000, '\0');
        QTest::newRow("html") << QByteArray("<html><body>Sign in</body></html>");
        QTest::newRow("no end") << QByteArray("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nTE");
        QTest::newRow("deep") << QByteArray("BEGIN:VCARD\r\nAGENT:\r\n").repeated(200'000);
        QTest::newRow("one line") << "BEGIN:VCARD\r\nVERSION:3.0\r\nNOTE:" + QByteArray(20'000'000, 'x');
        QTest::newRow("folds") << card("NOTE:a" + QByteArray("\r\n x").repeated(1'000'000));
        QTest::newRow("long note") << card("NOTE:" + QByteArray("word ").repeated(2'000'000));
        QTest::newRow("many numbers") << card(QByteArray("TEL:1234567\r\n").repeated(4900));
        QTest::newRow("big picture") << card("PHOTO;ENCODING=b:" + QByteArray(15'000'000, 'A'));
        QTest::newRow("far picture") << card("PHOTO:http://10.0.0.1/x");
        QTest::newRow("same UID") << card("UID:a\r\nNOTE:1").repeated(1) + card("UID:a\r\nNOTE:2") + QByteArray(card("UID:a")).repeated(3000);
        QTest::newRow("the same number") << [&] { QByteArray all; for (int i = 0; i < 20'000; ++i) all += "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Same name\r\nTEL:4733330000\r\nNOTE:" + QByteArray::number(i) + "\r\nEND:VCARD\r\n"; return all; }();
        QTest::newRow("too many") << QByteArray(card("TEL:1")).repeated(110'000);
    }
    void hostileFiles()
    {
        QFETCH(QByteArray, file);
        Desk desk;
        QElapsedTimer time;
        time.start();
        const auto cards = std::make_shared<Card::Read>(Card::read(file));
        const qint64 reading = time.restart();
        qint64 longest = 0;
        bool done = false;
        QTimer beat; // the service answers others in the meantime
        connect(&beat, &QTimer::timeout, this, [&] { longest = qMax(longest, time.restart()); });
        beat.start(0);
        desk.keeper->take(cards, u"local"_s, true, [&](const QJsonObject &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 60'000);
        time.restart();
        const qsizetype shown = desk.keeper->list().size();
        desk.keeper->search(u"x"_s, 50);
        desk.keeper->duplicates();
        QCoreApplication::processEvents();
        const qint64 showing = time.elapsed();
        qInfo("read %lld ms, stopped the others for %lld ms, shown in %lld ms, %lld of them", reading, longest, showing, qlonglong(shown));
        const int slower = qEnvironmentVariableIntValue("SLOWER") ? 20 : 1; // for the sanitizers
        QVERIFY(reading < 10'000 * slower);
        QVERIFY(longest < 2500 * slower);
        QVERIFY(showing < 6000 * slower);
        desk.open(); // and it starts again with it
        QVERIFY(desk.add(R"({"first":"Fine"})"));
    }

    void devicesArentFiles()
    {
        QVERIFY(!Keeper::readFile(u"/dev/zero"_s).problem.isEmpty());
        QVERIFY(!Keeper::readFile(u"/tmp"_s).problem.isEmpty());
        QVERIFY(!Keeper::readFile(u"/nowhere"_s).problem.isEmpty());
    }

    // ---- from outside

    void theService()
    {
        FakeClock clock;
        FakeSecrets secrets;
        QTemporaryDir own;
        Store store(own.path());
        QCOMPARE(store.open(QDate(2025, 12, 24), clock.now), Store::Fine);
        Service service(&store, &clock, &secrets);
        QSignalSpy changed(&service, &Service::Changed);
        service.start(Store::Fine);
        const auto read = [](const QString &text) { return QJsonDocument::fromJson(text.toUtf8()); };
        const qint64 id = read(service.Save(uR"({"first":"Ana","notes":"private","phones":[{"value":"111 2222"}],"birthday":"1990-01-02"})"_s))["id"_L1].toInteger();
        QVERIFY(id);
        QTRY_VERIFY(changed.count() > 0);
        QCOMPARE(read(service.List()).array().size(), 1);
        QCOMPARE(read(service.Search(u"1112222"_s, 5))[0]["name"_L1].toString(), u"Ana"_s);
        QCOMPARE(read(service.Birthdays(u"2026-01-01"_s, u"2026-01-03"_s))[0]["age"_L1].toInt(), 36);
        for (const QString &rubbish : {u""_s, u"["_s, u"{}"_s, u"[1,\"x\",null,{}]"_s, QString(1000, u'[')}) { // nothing of this does anything
            service.Save(rubbish);
            service.Remove(rubbish);
            service.Merge(rubbish, false);
            service.Apart(rubbish);
            service.Undo(rubbish, true);
            service.SaveBook(rubbish);
            service.RemoveBook(rubbish);
            service.SetSettings(rubbish);
            service.AddAccount(rubbish);
            service.SetPassword(rubbish, rubbish);
            service.RemoveAccount(rubbish);
            service.ClearNotice(rubbish);
            service.Birthdays(rubbish, rubbish);
        }
        service.Contact(-1);
        service.Resolve(99, u"mine"_s);
        service.Retry(99);
        QCOMPARE(store.count({}), 1);
        QCOMPARE(store.folders().size(), 1);

        // the assistant reads, and that is all
        const auto ask = [&](const QString &method, const QVariantList &values) {
            const QString text = method == "Search"_L1 ? service.Search(values[0].toString(), values[1].toInt()) : method == "Contact"_L1 ? service.Contact(values[0].toLongLong()) : method == "Birthdays"_L1 ? service.Birthdays(values[0].toString(), values[1].toString()) : QString();
            return QJsonDocument::fromJson(text.toUtf8());
        };
        const auto tool = [&](const QString &name, const QJsonObject &with) {
            return Mcp::answer({{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, 1}, {u"method"_s, u"tools/call"_s}, {u"params"_s, QJsonObject{{u"name"_s, name}, {u"arguments"_s, with}}}}, ask);
        };
        const auto said = [&](const QJsonObject &answer) { return answer["result"_L1]["content"_L1][0]["text"_L1].toString(); };
        const QJsonArray tools = Mcp::answer({{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, 1}, {u"method"_s, u"tools/list"_s}}, ask)["result"_L1]["tools"_L1].toArray();
        QCOMPARE(tools.size(), 3);
        for (const auto &one : tools)
            QVERIFY(one["annotations"_L1]["readOnlyHint"_L1].toBool());
        QVERIFY(said(tool(u"search_contacts"_s, {{u"text"_s, u"ana"_s}})).contains("111 2222"_L1));
        QVERIFY(!said(tool(u"search_contacts"_s, {{u"text"_s, u"ana"_s}})).contains("private"_L1)); // only who asks for one gets the notes
        QVERIFY(said(tool(u"get_contact"_s, {{u"id"_s, id}})).contains("private"_L1));
        QVERIFY(said(tool(u"list_birthdays"_s, {{u"from"_s, u"2026-01-01"_s}, {u"to"_s, u"2026-01-31"_s}})).contains("2026-01-02"_L1));
        QVERIFY(tool(u"get_contact"_s, {{u"id"_s, 99}})["result"_L1]["isError"_L1].toBool());
        QVERIFY(tool(u"Save"_s, {}).contains("error"_L1));
        QCOMPARE(store.count({}), 1);
    }

    void quiet() // only for the copy of the day
    {
        FakeClock clock;
        FakeSecrets secrets;
        QTemporaryDir own;
        Store store(own.path());
        QCOMPARE(store.open(QDate(2025, 12, 24), clock.now), Store::Fine);
        Service service(&store, &clock, &secrets);
        service.start(Store::Fine);
        QCoreApplication::processEvents();
        int woken = 0;
        connect(&clock, &Clock::woke, this, [&] { ++woken; });
        clock.go(10 * 24 * 3'600'000LL);
        QVERIFY2(woken <= 11, qPrintable(QString::number(woken)));
    }

    void tenThousand()
    {
        Desk desk;
        QByteArray file;
        for (int i = 0; i < 10'000; ++i) {
            const QByteArray n = QByteArray::number(i);
            file += "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:c" + n + "\r\nN:Last" + QByteArray::number(i % 700) + ";First" + n + ";;;\r\nFN:First" + n + " Last" + QByteArray::number(i % 700) + "\r\nTEL;TYPE=CELL:+55 47 9" + QByteArray::number(10'000'000 + i * 7) + "\r\nEMAIL:c" + n
                + "@example.org\r\nBDAY:19" + QByteArray::number(50 + i % 50) + "-0" + QByteArray::number(1 + i % 9) + "-1" + QByteArray::number(i % 10) + "\r\nNOTE:Something about it\r\nEND:VCARD\r\n";
        }
        QElapsedTimer time;
        time.start();
        QCOMPARE(desk.take(file, false)["added"_L1].toInt(), 10'000);
        const qint64 importing = time.restart();
        desk.open();
        const qint64 opening = time.restart();
        QCOMPARE(desk.keeper->list().size(), 10'000);
        const qint64 listing = time.restart();
        QCOMPARE(desk.found(u"first777 "_s).size(), 11);
        const qint64 searching = time.restart();
        QVERIFY(desk.keeper->birthdays({2026, 1, 1}, {2026, 1, 31}).size() > 500);
        const qint64 days = time.restart();
        const qsizetype groups = desk.keeper->duplicates().size();
        const qint64 comparing = time.restart();
        const qint64 id = desk.add(R"({"first":"One more"})");
        const qint64 adding = time.restart();
        desk.keeper->merge({id, desk.store->all(u"local"_s)[0]}, false);
        qInfo("10,000 contacts: imported in %lld ms, opened in %lld ms, the list %lld ms, search %lld ms, birthdays %lld ms, duplicates (%lld) %lld ms, a new one %lld ms, a merge %lld ms", importing, opening, listing, searching, days, qlonglong(groups), comparing, adding, time.elapsed());
        QCOMPARE(desk.store->count({}), 10'000);
    }

    void manyNotices() // the oldest ones go away
    {
        Desk desk;
        desk.store->begin();
        for (int i = 0; i < 300; ++i)
            desk.store->notice(u"kept"_s, {{u"title"_s, QString(40, u'x') + QString::number(i)}}, i);
        QVERIFY(desk.store->commit());
        QCOMPARE(desk.store->notices().size(), 100);
        desk.open();
        QCOMPARE(desk.store->notices().size(), 100);
        QCOMPARE(desk.store->notices().first().at, 299);
    }

    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
};

QTEST_GUILESS_MAIN(TstStore)
#include "tst_store.moc"
