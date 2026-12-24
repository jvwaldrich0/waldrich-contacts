// SPDX-License-Identifier: GPL-3.0-or-later
#include "contact.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
QByteArray card(const QByteArray &version, const QByteArray &lines)
{
    return "BEGIN:VCARD\r\nVERSION:" + version + "\r\n" + QByteArray(lines).replace('\n', "\r\n") + "\r\nEND:VCARD\r\n";
}
QJsonObject json(const char *text)
{
    QJsonParseError error;
    const auto out = QJsonDocument::fromJson(text, &error).object();
    if (error.error)
        qFatal("%s in %s", qPrintable(error.errorString()), text);
    return out;
}
QString row(const QJsonObject &contact, const char *list, int at, const char *key = "value")
{
    return contact.value(QLatin1StringView(list)).toArray().at(at)[QLatin1StringView(key)].toString();
}
Card changed(const Card &from, const char *fields)
{
    QString problem;
    const Card out = Contact::change(from, json(fields), &problem);
    if (!problem.isEmpty())
        qWarning("%s", qPrintable(problem));
    return out;
}
// Every line but the ones named is there, letter by letter
QByteArrayList left(const Card &before, const Card &after)
{
    QByteArrayList out;
    for (const Line &one : before.lines)
        if (!after.lines.contains(one))
            out << one.raw;
    return out;
}
const QByteArray Full = card("3.0",
    "PRODID:-//Apple Inc.//iPhone OS 17.0//EN\nN:Souza;Ana;Lúcia;Dra.;\nFN:Dra. Ana Lúcia Souza\nNICKNAME:Aninha\nORG:Padaria Sol\\; Lua;Cozinha;Forno\nTITLE:Chef\n"
    "item1.EMAIL;type=INTERNET;type=pref:ana@example.org\nitem1.X-ABLabel:Loja\nEMAIL;type=INTERNET;type=HOME:ana.casa@example.org\n"
    "TEL;type=CELL;type=VOICE;type=pref:+55 11 91234-5678\nTEL;type=WORK;type=FAX:(11) 3333-4444\nitem2.ADR;type=HOME;type=pref:;;Rua das Flores\\, 10\\nAp. 5;São Paulo;SP;01000-000;Brasil\nitem2.X-ABADR:br\n"
    "item3.URL;type=pref:https://example.org/a;b\nitem3.X-ABLabel:_$!<HomePage>!$_\nBDAY;X-APPLE-OMIT-YEAR=1604:1604-02-29\nitem4.X-ABDATE;type=pref:2010-05-20\nitem4.X-ABLabel:_$!<Anniversary>!$_\n"
    "NOTE:Uma nota\\, com vírgula\\; e\\nduas linhas \\\\o/\nCATEGORIES:Amigos,Trabalho\\, antigo\nIMPP;X-SERVICE-TYPE=Jabber;type=HOME;type=pref:xmpp:ana@jabber.example\nX-SOCIALPROFILE;type=mastodon:https://social.example/@ana\n"
    "X-UNKNOWN;WEIRD=\"a;b:c\":kept;as\\,it,is\nPHOTO;ENCODING=b;TYPE=JPEG:" + QByteArray(300, 'x').toBase64() + "\nUID:F00-1\nREV:2020-01-01T00:00:00Z");
}

class TstCard : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void readsAll()
    {
        const auto read = Card::read(Full);
        QCOMPARE(read.cards.size(), 1);
        QVERIFY(read.problem.isEmpty());
        const QJsonObject c = Contact::read(read.cards.first());
        QCOMPARE(c["name"_L1], u"Dra. Ana Lúcia Souza"_s);
        QCOMPARE(c["last"_L1], u"Souza"_s);
        QCOMPARE(c["middle"_L1], u"Lúcia"_s);
        QCOMPARE(c["company"_L1], u"Padaria Sol; Lua"_s);
        QCOMPARE(c["department"_L1], u"Cozinha"_s);
        QCOMPARE(row(c, "emails", 0, "label"), u"Loja"_s);
        QCOMPARE(row(c, "emails", 1, "kind"), u"home"_s);
        QCOMPARE(row(c, "phones", 0, "kind"), u"mobile"_s);
        QCOMPARE(row(c, "phones", 1, "kind"), u"fax"_s);
        QCOMPARE(row(c, "addresses", 0, "street"), u"Rua das Flores, 10\nAp. 5"_s);
        QCOMPARE(row(c, "addresses", 0, "city"), u"São Paulo"_s);
        QCOMPARE(row(c, "links", 0), u"https://example.org/a;b"_s);
        QCOMPARE(row(c, "links", 0, "kind"), u"home"_s);
        QCOMPARE(row(c, "chats", 0), u"xmpp:ana@jabber.example"_s);
        QCOMPARE(c["birthday"_L1], u"--02-29"_s);
        QCOMPARE(c["anniversary"_L1], u"2010-05-20"_s);
        QCOMPARE(c["notes"_L1], u"Uma nota, com vírgula; e\nduas linhas \\o/"_s);
        QCOMPARE(c["labels"_L1].toArray(), (QJsonArray{u"Amigos"_s, u"Trabalho, antigo"_s}));
        QCOMPARE(Contact::photo(read.cards.first()).bytes, QByteArray(300, 'x'));
        QStringList others;
        const QJsonArray rest = c["others"_L1].toArray();
        for (const auto &one : rest)
            others << one["name"_L1].toString();
        QCOMPARE(others, (QStringList{u"X-SOCIALPROFILE"_s, u"X-UNKNOWN"_s}));
    }

    void roundTrip_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("apple") << Full;
        QTest::newRow("4.0") << card("4.0", "UID:urn:uuid:4fbe8971-0bc3-424c-9c26-36c3e1eff6b1\nFN;PID=1.1:J. Doe\nN:Doe;J.;;;\nEMAIL;PID=1.1:jdoe@example.com\nCLIENTPIDMAP:1;urn:uuid:53e374d9-337e-4727-8803-a1e9c14e0556\nTEL;VALUE=uri;PREF=1;TYPE=\"voice,home\":tel:+1-555-555-5555;ext=5555\n"
                                                                   "GENDER:M;Fellow\nLANG;TYPE=work;PREF=1:en\nRELATED;TYPE=friend:urn:uuid:f81d4fae-7dec-11d0-a765-00a0c91e6bf6\nADR;GEO=\"geo:12.3457,78.910\";LABEL=\"Mr. John Q. Public, Esq.\\nMail Drop: TNE QB\\n123 Main Street\":;;123 Main Street;Any Town;CA;91921-1234;U.S.A.");
        QTest::newRow("scripts") << card("3.0", "N:山田;太郎;;;\nFN:山田太郎\nX-PHONETIC-FIRST-NAME:たろう\nX-PHONETIC-LAST-NAME:やまだ\nNOTE:" + QString(u"مرحبا بالعالم 👩‍👩‍👧 привет "_s.repeated(40)).toUtf8());
    }
    void roundTrip() // to text and back, letter by letter, and no line is longer than 75 bytes or cut in a letter
    {
        QFETCH(QByteArray, bytes);
        const Card one = Card::one(bytes);
        const QByteArray out = one.bytes();
        const Card two = Card::one(out);
        QCOMPARE(two.version, one.version);
        QCOMPARE(two.lines, one.lines);
        QCOMPARE(two.bytes(), out);
        const QByteArrayList rows = out.split('\n');
        for (const QByteArray &line : rows) {
            QVERIFY(line.size() <= 76);
            QVERIFY(QUtf8StringView(line).isValidUtf8());
        }
        // and the original has the same lines
        QByteArray unfolded = QByteArray(bytes).replace("\r\n ", "");
        for (const Line &line : one.lines)
            QVERIFY2(unfolded.contains(line.raw + "\r\n"), line.raw.left(80).constData());
    }

    void old() // 2.1
    {
        const QByteArray bytes = "BEGIN:VCARD\r\nVERSION:2.1\r\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:M=C3=BCller;J=C3=B6rg;;;\r\nFN;CHARSET=ISO-8859-1;ENCODING=QUOTED-PRINTABLE:J=F6rg M=FCller\r\n"
                                 "TEL;CELL;PREF:+49 170 1234567\r\nTEL;WORK;VOICE:030/123456\r\nADR;HOME;ENCODING=QUOTED-PRINTABLE;CHARSET=UTF-8:;;Hauptstra=C3=9Fe 1=0D=0A=\r\nHinterhaus;Berlin;;10115;Deutschland\r\n"
                                 "NOTE;ENCODING=QUOTED-PRINTABLE:Erste Zeile=0D=0AZweite, mit Komma; und =3D Zeichen=\r\n und Rest\r\nX-ANDROID-CUSTOM:vnd.android.cursor.item/nickname;Jo;1;;;;;;;;;;;;;\r\n"
                                 "ORG:Fa. A, B;Abteilung\r\nTITLE:C:\\neu\r\nPHOTO;ENCODING=BASE64;JPEG:/9j/4AAQSkZJRgABAQEAYABg\r\n AAD//gA7\r\n\r\nURL;WORK:http://example.org/x?a=1;b=2\r\nBDAY:19700131\r\nEND:VCARD\r\n";
        const auto read = Card::read(bytes);
        QCOMPARE(read.cards.size(), 1);
        const Card one = read.cards.first();
        QCOMPARE(one.version, "3.0");
        const QJsonObject c = Contact::read(one);
        QCOMPARE(c["last"_L1], u"Müller"_s);
        QCOMPARE(c["first"_L1], u"Jörg"_s);
        QCOMPARE(c["name"_L1], u"Jörg Müller"_s);
        QCOMPARE(row(c, "phones", 0, "kind"), u"mobile"_s);
        QVERIFY(c["phones"_L1][0]["first"_L1].toBool());
        QCOMPARE(row(c, "phones", 1, "kind"), u"work"_s);
        QCOMPARE(row(c, "addresses", 0, "street"), u"Hauptstraße 1\nHinterhaus"_s);
        QCOMPARE(row(c, "addresses", 0, "code"), u"10115"_s);
        QCOMPARE(c["notes"_L1], u"Erste Zeile\nZweite, mit Komma; und = Zeichen und Rest"_s);
        QCOMPARE(c["company"_L1], u"Fa. A, B"_s);
        QCOMPARE(c["title"_L1], u"C:\\neu"_s);
        QCOMPARE(row(c, "links", 0), u"http://example.org/x?a=1;b=2"_s);
        QCOMPARE(c["birthday"_L1], u"1970-01-31"_s);
        QCOMPARE(Contact::photo(one).bytes, QByteArray::fromBase64("/9j/4AAQSkZJRgABAQEAYABgAAD//gA7"));
        QVERIFY(one.bytes().contains("X-ANDROID-CUSTOM:vnd.android.cursor.item/nickname;Jo;1"));
        QVERIFY(!one.bytes().contains("QUOTED"));
        QVERIFY(!one.bytes().contains("CHARSET"));
        QCOMPARE(Card::one(one.bytes()).lines, one.lines);
    }

    void charsets_data()
    {
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<QString>("name");
        QTest::newRow("windows-1252, not said") << QByteArray("FN:Zo\xEB \x80 \x93x\x94") << u"Zoë € “x”"_s;
        QTest::newRow("latin1") << QByteArray("FN;CHARSET=ISO-8859-1:Zo\xEB") << u"Zoë"_s;
        QTest::newRow("shift-jis with a backslash in a letter") << QByteArray("FN;CHARSET=SHIFT_JIS:\x95\x5C\x8E\xA6") << u"表示"_s;
        QTest::newRow("koi8-r, quoted") << QByteArray("FN;CHARSET=KOI8-R;ENCODING=QUOTED-PRINTABLE:=E9=D7=C1=CE") << u"Иван"_s;
        QTest::newRow("gb2312") << QByteArray("FN;CHARSET=GB2312:\xD5\xC5\xCE\xB0") << u"张伟"_s;
        QTest::newRow("nobody knows it") << QByteArray("FN;CHARSET=X-KLINGON:Worf") << u"Worf"_s;
        QTest::newRow("it says utf-8 and isn't") << QByteArray("FN;CHARSET=UTF-8:Zo\xEB") << u"Zoë"_s;
        QTest::newRow("broken quoting") << QByteArray("FN;ENCODING=QUOTED-PRINTABLE:100=% =ZZ =4") << u"100=% =ZZ =4"_s;
    }
    void charsets()
    {
        QFETCH(QByteArray, line);
        QFETCH(QString, name);
        for (const QByteArray version : {"2.1", "3.0"}) {
            const Card one = Card::one(card(version, line));
            QCOMPARE(Contact::name(one), name);
            QVERIFY(QUtf8StringView(one.bytes()).isValidUtf8());
        }
    }

    void utf16AndOldEnds()
    {
        const QString text = QString::fromUtf8(card("3.0", "FN:Zoë 山田"));
        for (const auto way : {QStringConverter::Utf16LE, QStringConverter::Utf16BE})
            for (const auto flag : {QStringConverter::Flag::Default, QStringConverter::Flag::WriteBom}) {
                QStringEncoder to(way, flag);
                QCOMPARE(Contact::name(Card::one(to(text))), u"Zoë 山田"_s);
            }
        QCOMPARE(Contact::name(Card::one("\xEF\xBB\xBF" + text.toUtf8())), u"Zoë 山田"_s);
        QCOMPARE(Contact::name(Card::one(text.toUtf8().replace("\r\n", "\r"))), u"Zoë 山田"_s);
        QCOMPARE(Contact::name(Card::one(text.toUtf8().replace("\r\n", "\n"))), u"Zoë 山田"_s);
    }

    void agent() // a card in a card
    {
        const auto read = Card::read("BEGIN:VCARD\r\nVERSION:2.1\r\nFN:Boss\r\nAGENT:\r\nBEGIN:VCARD\r\nVERSION:2.1\r\nFN:Helper\r\nTEL:123\r\nEND:VCARD\r\nTEL:456\r\nEND:VCARD\r\n");
        QCOMPARE(read.cards.size(), 1);
        const QJsonObject c = Contact::read(read.cards.first());
        QCOMPARE(c["name"_L1], u"Boss"_s);
        QCOMPARE(c["phones"_L1].toArray().size(), 1);
        QCOMPARE(row(c, "phones", 0), u"456"_s);
        QCOMPARE(Contact::name(Card::one(read.cards.first().text("AGENT").toUtf8())), u"Helper"_s);
    }

    void broken_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<int>("cards");
        QTest::addColumn<bool>("problem");
        QTest::newRow("empty") << QByteArray() << 0 << true;
        QTest::newRow("other") << QByteArray("<html>") << 0 << true;
        QTest::newRow("binary") << QByteArray("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) << 0 << true;
        QTest::newRow("cut") << QByteArray(card("3.0", "FN:A") + "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:B") << 1 << true;
        QTest::newRow("no end in the middle") << QByteArray("BEGIN:VCARD\nVERSION:3.0\nFN:A\nBEGIN:VCARD\nVERSION:3.0\nFN:B\nEND:VCARD\n") << 2 << false;
        QTest::newRow("nothing in it") << QByteArray(card("3.0", "") + card("3.0", "FN:B")) << 1 << false;
        QTest::newRow("no version") << QByteArray("BEGIN:VCARD\nFN:A\nEND:VCARD\n") << 1 << false;
        QTest::newRow("spaces and small letters") << QByteArray("begin:vcard \nversion:3.0\nfn:A\nend:vcard\n") << 1 << false;
        QTest::newRow("no colon") << card("3.0", "FN:A\nthis goes on\nTEL") << 1 << false;
        QTest::newRow("quote without end") << card("3.0", "FN:A\nTEL;X=\"abc:123") << 1 << false;
        QTest::newRow("only an end") << QByteArray("END:VCARD\nEND:VCARD\n") << 0 << true;
    }
    void broken()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(int, cards);
        QFETCH(bool, problem);
        const auto read = Card::read(bytes);
        QCOMPARE(read.cards.size(), cards);
        QCOMPARE(!read.problem.isEmpty(), problem);
        for (const Card &one : read.cards)
            QVERIFY(Contact::read(one).contains("name"_L1));
    }

    void longHead() // the first row of a line can be without its colon
    {
        const Card one = Card::one(card("3.0", "FN:A\nX-LONG;P=" + QByteArray(200, 'x') + ":value"));
        QCOMPARE(one.lines.size(), 2);
        QCOMPARE(Card::one(one.bytes()).lines, one.lines);
    }

    void hostile() // none of these takes long
    {
        QElapsedTimer time;
        const auto quick = [&](const QByteArray &bytes) {
            time.start();
            const auto read = Card::read(bytes);
            for (const Card &one : read.cards) {
                Contact::read(one);
                Contact::essence(one);
                Contact::merge({one, one});
            }
            return time.elapsed();
        };
        QVERIFY(quick(QByteArray("BEGIN:VCARD\n").repeated(200'000)) < 5000);
        QVERIFY(quick("BEGIN:VCARD\nVERSION:2.1\nAGENT:\n" + QByteArray("BEGIN:VCARD\nAGENT:\n").repeated(100'000)) < 5000);
        QVERIFY(quick(card("3.0", "FN:A\n" + QByteArray("TEL:1\n").repeated(4'900))) < 5000);
        QVERIFY(quick(card("3.0", "FN:A\n" + QByteArray("item1.X-ABLabel:a\n").repeated(4'900))) < 5000);
        QCOMPARE(Card::read(card("3.0", "FN:A\n" + QByteArray("TEL:1\n").repeated(6'000))).bad, 1);
        QVERIFY(quick(card("3.0", "NOTE:" + QByteArray("x\n ").repeated(2'000'000))) < 5000);
        QVERIFY(quick(card("2.1", "NOTE;ENCODING=QUOTED-PRINTABLE:" + QByteArray("=C3=\n").repeated(900'000))) < 5000);
        QVERIFY(quick(card("3.0", "N:" + QByteArray(1'000'000, ';'))) < 5000);
        QVERIFY(quick(card("3.0", "TEL" + QByteArray(";TYPE=a").repeated(100'000) + ":1")) < 5000);
        QCOMPARE(Card::read(QByteArray(Card::MostBytes + 1, 'a')).cards.size(), 0);
        time.start();
        QVERIFY(!Card::read(QByteArray(Card::MostBytes + 1, 'a')).problem.isEmpty());
        QVERIFY(time.elapsed() < 1000);
    }

    void noise() // whatever is changed in a file, it neither crashes nor writes something that it reads in another way
    {
        QRandomGenerator dice(23);
        for (int i = 0; i < 4000; ++i) {
            QByteArray bytes = Full + card("2.1", "FN;ENCODING=QUOTED-PRINTABLE:=C3=BC\nTEL;CELL:1\nPHOTO;BASE64:AAAA\n BBBB\n") + card("4.0", "FN:x\nTEL;VALUE=uri:tel:+1\nBDAY:--0412");
            for (int n = dice.bounded(1, 12); n; --n) {
                const int at = dice.bounded(int(bytes.size()));
                switch (dice.bounded(4)) {
                case 0: bytes[at] = char(dice.bounded(256)); break;
                case 1: bytes.remove(at, dice.bounded(1, 60)); break;
                case 2: bytes.insert(at, ";:\r\n\\\"=, "[dice.bounded(9)]); break;
                default: bytes.insert(at, bytes.mid(dice.bounded(int(bytes.size())), 40));
                }
            }
            const auto read = Card::read(bytes);
            for (const Card &one : read.cards) {
                const Card again = Card::one(one.bytes());
                if (again.lines != one.lines)
                    QFAIL(left(one, again).join('\n') + "\n---\n" + left(again, one).join('\n'));
                QCOMPARE(Contact::read(again), Contact::read(one));
                QString problem;
                const Card now = Contact::change(one, {{u"title"_s, u"X"_s}}, &problem);
                QCOMPARE(Contact::read(now)["title"_L1], u"X"_s);
                const Card three = Contact::forServer(one), back = Card::one(three.bytes());
                if (back.lines != three.lines)
                    QFAIL(three.bytes() + "\n---\n" + left(three, back).join('\n') + "\n---\n" + left(back, three).join('\n'));
            }
        }
    }

    // ---- Changing

    void changesOnlyThat_data()
    {
        QTest::addColumn<QByteArray>("fields");
        QTest::addColumn<QByteArrayList>("gone");
        QTest::newRow("nothing") << QByteArray("{}") << QByteArrayList{"REV"};
        QTest::newRow("notes") << QByteArray(R"({"notes": "Neu"})") << QByteArrayList{"NOTE", "REV"};
        QTest::newRow("title away") << QByteArray(R"({"title": ""})") << QByteArrayList{"TITLE", "REV"};
        QTest::newRow("last name") << QByteArray(R"({"last": "Lima"})") << QByteArrayList{"N", "FN", "REV"};
        QTest::newRow("company") << QByteArray(R"({"company": "Mar"})") << QByteArrayList{"ORG", "REV"};
        QTest::newRow("birthday") << QByteArray(R"({"birthday": "1980-02-29"})") << QByteArrayList{"BDAY", "REV"};
        QTest::newRow("labels") << QByteArray(R"({"labels": ["Neu"]})") << QByteArrayList{"CATEGORIES", "REV"};
        QTest::newRow("picture away") << QByteArray(R"({"picture": ""})") << QByteArrayList{"PHOTO", "REV"};
        QTest::newRow("the same") << QByteArray(R"({"last": "Souza", "title": "Chef", "birthday": "--02-29", "labels": ["Amigos", "Trabalho, antigo"], "company": "Padaria Sol; Lua"})") << QByteArrayList{"REV"};
    }
    void changesOnlyThat()
    {
        QFETCH(QByteArray, fields);
        QFETCH(QByteArrayList, gone);
        const Card before = Card::one(Full), after = changed(before, fields.constData());
        QByteArrayList names;
        const QByteArrayList raw = left(before, after);
        for (const QByteArray &one : raw)
            names << Line{one}.name();
        std::sort(names.begin(), names.end());
        std::sort(gone.begin(), gone.end());
        QCOMPARE(names, gone);
    }

    void name()
    {
        Card one = changed(Card::one(Full), R"({"last": "Lima"})");
        QCOMPARE(Contact::name(one), u"Dra. Ana Lúcia Lima"_s); // it was made of the parts
        QVERIFY(one.bytes().contains("N:Lima;Ana;L\xC3\xBA" "cia;Dra.;\r\n"));
        one = changed(one, R"({"shown": "Ana, die Chefin"})");
        one = changed(one, R"({"first": "Anna"})");
        QCOMPARE(Contact::name(one), u"Ana, die Chefin"_s); // somebody chose it
        one = changed(one, R"({"shown": ""})");
        QCOMPARE(Contact::name(one), u"Dra. Anna Lúcia Lima"_s);
        QString problem;
        Card east = Contact::create(json(R"({"last": "山田", "first": "太郎"})"), &problem);
        QCOMPARE(Contact::name(east), u"山田太郎"_s);
        east = Contact::create(json(R"({"last": "김", "first": "민준", "phones": [{"value": "010-1234-5678"}]})"), &problem);
        QCOMPARE(Contact::name(east), u"김민준"_s);
        const Card firm = Contact::create(json(R"({"company": "ACME"})"), &problem);
        QCOMPARE(Contact::name(firm), u"ACME"_s);
        QCOMPARE(Contact::name(changed(firm, R"({"company": "ACME 2"})")), u"ACME 2"_s);
        QVERIFY(!Contact::create(json(R"({"notes": "x"})"), &problem));
        QVERIFY(!problem.isEmpty());
    }

    void entries()
    {
        const Card before = Card::one(Full);
        const QJsonObject c = Contact::read(before);
        const auto id = [&](const char *list, int at) { return row(c, list, at, "id"); };
        QString problem;
        // another number, with its types; one more; one away with its label
        Card after = Contact::change(before, {{u"phones"_s, QJsonArray{QJsonObject{{u"id"_s, id("phones", 0)}, {u"value"_s, u"+55 11 90000-0000"_s}}, QJsonObject{{u"value"_s, u"123"_s}, {u"label"_s, u"Avó"_s}}}}, {u"emails"_s, QJsonArray{QJsonObject{{u"id"_s, id("emails", 0)}, {u"gone"_s, true}}}}}, &problem);
        QVERIFY(after.bytes().contains("TEL;type=CELL;type=VOICE;type=pref:+55 11 90000-0000\r\n"));
        QVERIFY(!after.bytes().contains("Loja"));
        QJsonObject now = Contact::read(after);
        QCOMPARE(now["phones"_L1].toArray().size(), 3);
        QCOMPARE(row(now, "phones", 2, "label"), u"Avó"_s);
        QCOMPARE(now["emails"_L1].toArray().size(), 1);
        QCOMPARE(row(now, "links", 0, "kind"), u"home"_s); // other groups keep their label
        // the kind: and not what else is known of it
        after = Contact::change(before, {{u"phones"_s, QJsonArray{QJsonObject{{u"id"_s, id("phones", 0)}, {u"kind"_s, u"work"_s}, {u"label"_s, QString()}}}}}, &problem);
        QVERIFY(after.bytes().contains("TEL;TYPE=VOICE;TYPE=pref;TYPE=WORK:+55"));
        // a label of its own to a kind, and back
        after = Contact::change(before, {{u"emails"_s, QJsonArray{QJsonObject{{u"id"_s, id("emails", 0)}, {u"kind"_s, u"work"_s}, {u"label"_s, QString()}}, QJsonObject{{u"id"_s, id("emails", 1)}, {u"kind"_s, QString()}, {u"label"_s, u"Praia"_s}}}}}, &problem);
        now = Contact::read(after);
        QCOMPARE(row(now, "emails", 0, "kind"), u"work"_s);
        QCOMPARE(row(now, "emails", 1, "label"), u"Praia"_s);
        QCOMPARE(row(now, "emails", 1), u"ana.casa@example.org"_s);
        // one part of an address; the others stay as they are written
        after = Contact::change(before, {{u"addresses"_s, QJsonArray{QJsonObject{{u"id"_s, id("addresses", 0)}, {u"city"_s, u"Santos"_s}}}}}, &problem);
        QVERIFY(QByteArray(after.bytes()).replace("\r\n ", "").contains("item2.ADR;type=HOME;type=pref:;;Rua das Flores\\, 10\\nAp. 5;Santos;SP;01000-000;Brasil\r\n"));
    }

    void entriesThatMoved() // another device put one before it in the meantime
    {
        const Card before = Card::one(card("3.0", "FN:A\nTEL:111\nTEL:222\nTEL:222"));
        const QJsonObject seen = Contact::read(before);
        Card now = before;
        now.lines.insert(1, {"TEL:000"});
        now.lines.removeAt(2); // 111 is gone there
        QString problem;
        const Card after = Contact::change(now, {{u"phones"_s, QJsonArray{QJsonObject{{u"id"_s, row(seen, "phones", 2, "id")}, {u"value"_s, u"333"_s}}, QJsonObject{{u"id"_s, row(seen, "phones", 0, "id")}, {u"value"_s, u"1110"_s}}}}}, &problem);
        QStringList all;
        const QJsonArray phones = Contact::read(after)["phones"_L1].toArray();
        for (const auto &one : phones)
            all << one["value"_L1].toString();
        QCOMPARE(all, (QStringList{u"000"_s, u"222"_s, u"333"_s, u"1110"_s})); // nothing is written over what somebody else has there
    }

    void clash()
    {
        const Card now = Card::one(card("3.0", "FN:A\nNOTE:from the phone"));
        QString problem;
        bool clash = false;
        QVERIFY(!Contact::change(now, json(R"({"notes": "from here", "was": {"notes": "old"}})"), &problem, &clash));
        QVERIFY(clash);
        clash = false;
        QVERIFY(Contact::change(now, json(R"({"notes": "from here", "was": {"notes": "from the phone", "title": "x"}})"), &problem, &clash));
        QVERIFY(!clash);
    }

    void four() // 4.0 stays 4.0 when it is changed
    {
        const Card before = Card::one(card("4.0", "FN:A B\nN:B;A;;;\nTEL;VALUE=uri;TYPE=\"voice,home\":tel:+1-555\nBDAY:--0412\nPHOTO:data:image/png;base64,AAAA\nKIND:individual"));
        const QJsonObject c = Contact::read(before);
        QCOMPARE(row(c, "phones", 0), u"+1-555"_s);
        QCOMPARE(row(c, "phones", 0, "kind"), u"home"_s);
        QCOMPARE(c["birthday"_L1], u"--04-12"_s);
        QCOMPARE(Contact::photo(before).bytes, QByteArray::fromBase64("AAAA"));
        QString problem;
        const Card after = Contact::change(before, {{u"birthday"_s, u"1990-04-12"_s}, {u"anniversary"_s, u"--02-29"_s}, {u"phones"_s, QJsonArray{QJsonObject{{u"id"_s, row(c, "phones", 0, "id")}, {u"value"_s, u"+1 556"_s}}}}}, &problem);
        QCOMPARE(after.version, "4.0");
        QVERIFY(after.bytes().contains("BDAY:19900412\r\n"));
        QVERIFY(after.bytes().contains("ANNIVERSARY:--0229\r\n"));
        QVERIFY(after.bytes().contains("TEL;TYPE=\"voice,home\":+1 556\r\n"));
        // for a server: 3.0, and it says the same
        const Card three = Contact::forServer(before);
        QCOMPARE(three.version, "3.0");
        QJsonObject was = c, is = Contact::read(three);
        for (QJsonObject *one : {&was, &is})
            for (const QString &key : {u"phones"_s, u"uid"_s, u"photo"_s, u"others"_s})
                one->remove(key);
        QCOMPARE(is, was);
        QCOMPARE(row(Contact::read(three), "phones", 0), u"+1-555"_s);
        QCOMPARE(Contact::photo(three).bytes, Contact::photo(before).bytes);
        QVERIFY(three.bytes().contains("X-ADDRESSBOOKSERVER-KIND:individual"));
        QVERIFY(Contact::forServer(before, true).bytes().contains("BDAY:--0412\r\n"));
        QVERIFY(Contact::forServer(Card::one(Full), true).bytes().contains("BDAY:--0229\r\n"));
    }

    void days_data()
    {
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<QString>("day");
        QTest::newRow("3.0") << QByteArray("BDAY:1985-04-12") << u"1985-04-12"_s;
        QTest::newRow("value") << QByteArray("BDAY;VALUE=date:1985-04-12") << u"1985-04-12"_s;
        QTest::newRow("short") << QByteArray("BDAY:19850412") << u"1985-04-12"_s;
        QTest::newRow("with an hour") << QByteArray("BDAY:1985-04-12T23:20:50Z") << u"1985-04-12"_s;
        QTest::newRow("no year") << QByteArray("BDAY:--0412") << u"--04-12"_s;
        QTest::newRow("no year, long") << QByteArray("BDAY:--04-12") << u"--04-12"_s;
        QTest::newRow("no year, leap day") << QByteArray("BDAY:--0229") << u"--02-29"_s;
        QTest::newRow("apple") << QByteArray("BDAY;X-APPLE-OMIT-YEAR=1604:1604-02-29") << u"--02-29"_s;
        QTest::newRow("never was") << QByteArray("BDAY:1985-02-29") << QString();
        QTest::newRow("no day") << QByteArray("BDAY:1985-04") << QString();
        QTest::newRow("words") << QByteArray("BDAY;VALUE=text:circa 1800") << QString();
        QTest::newRow("empty") << QByteArray("BDAY:") << QString();
    }
    void days()
    {
        QFETCH(QByteArray, line);
        QFETCH(QString, day);
        const Card one = Card::one(card("3.0", "FN:A\n" + line));
        QCOMPARE(Contact::read(one)["birthday"_L1], day);
        // one that nobody understands isn't hidden, and stays when something else changes
        const Card after = changed(one, R"({"title": "x"})");
        QVERIFY(after.bytes().contains(line + "\r\n"));
        if (day.isEmpty() && !line.endsWith(':'))
            QCOMPARE(Contact::read(one)["others"_L1][0]["name"_L1], u"BDAY"_s);
        if (!day.isEmpty())
            for (const char *version : {"3.0", "4.0"}) { // written and read again
                Card fresh{version, {{"FN:A"}}};
                QString problem;
                fresh = Contact::change(fresh, {{u"birthday"_s, day}, {u"anniversary"_s, day}}, &problem);
                QCOMPARE(Contact::read(Card::one(fresh.bytes()))["birthday"_L1], day);
                QCOMPARE(Contact::read(Card::one(fresh.bytes()))["anniversary"_L1], day);
                fresh = Contact::change(fresh, {{u"anniversary"_s, QString()}}, &problem);
                QVERIFY(!fresh.bytes().contains("nniversary"));
            }
    }
    void leapDay()
    {
        const auto day = Contact::Day::read(u"--02-29"_s);
        QCOMPARE(day.in(2027), QDate(2027, 2, 28));
        QCOMPARE(day.in(2028), QDate(2028, 2, 29));
        QVERIFY(!Contact::Day::read(u"--02-30"_s).valid());
        QVERIFY(!Contact::Day::read(u"2026-13-01"_s).valid());
    }

    // ---- Words and numbers

    void flat_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("flat");
        QTest::newRow("accents") << u"ÀÉÎõü Çñ"_s << u"aeiou cn"_s;
        QTest::newRow("letters") << u"Łódź Ørsted Straße Æ İpek ılık"_s << u"lodz orsted strasse ae ipek ilik"_s;
        QTest::newRow("cyrillic") << u"ИВАН Йод"_s << u"иван иод"_s;
        QTest::newRow("greek") << u"ΓΙΏΡΓΟΣ"_s << u"γιωργοσ"_s;
        QTest::newRow("wide") << u"ＡＢＣ"_s << u"abc"_s;
        QTest::newRow("kana") << u"がっこう"_s << u"かっこう"_s;
    }
    void flat()
    {
        QFETCH(QString, text);
        QFETCH(QString, flat);
        QCOMPARE(Contact::flat(text), flat);
        QCOMPARE(Contact::flat(text.normalized(QString::NormalizationForm_D)), flat);
    }
    void phones()
    {
        QCOMPARE(Contact::digits(u"+49 (0) 30 / 123-456"_s), u"4930123456"_s);
        QCOMPARE(Contact::digits(u"0049 30 123456"_s), u"4930123456"_s);
        QCOMPARE(Contact::digits(u"030 123456"_s), u"30123456"_s);
        QCOMPARE(Contact::digits(u"+1 555 1234 ext. 99"_s), u"15551234"_s);
        QCOMPARE(Contact::digits(u"٠٣٠ ١٢٣٤٥٦"_s), u"30123456"_s);
        QVERIFY(Contact::samePhone(u"4930123456"_s, u"30123456"_s));
        QVERIFY(!Contact::samePhone(u"4930123456"_s, u"123456"_s)); // too short to know
        QVERIFY(!Contact::samePhone(u"30123456"_s, u"30123457"_s));
        QVERIFY(!Contact::samePhone(u"110"_s, u"5550110"_s));
    }

    // ---- Merging

    void merge()
    {
        const Card a = Card::one(Full);
        const Card b = Card::one(card("3.0", "UID:other\nN:Souza;Ana;;;\nFN:Ana Souza\nORG:Outra\nTITLE:Dona\nBDAY:1980-02-29\nitem1.TEL:+55 11 90000-0000\nitem1.X-ABLabel:Praia\nTEL;TYPE=HOME:5511912345678\nEMAIL:ANA@example.org\nEMAIL:nova@example.org\n"
                                                "NOTE:Outra nota\nCATEGORIES:Amigos,Vizinhos\nX-UNKNOWN:other\nPHOTO;ENCODING=b:AAAA\nX-NEW:1\nADR:;;Rua Nova;;;;"));
        const Card all = Contact::merge({a, b});
        const QJsonObject c = Contact::read(all);
        QCOMPARE(c["uid"_L1], u"F00-1"_s);
        QCOMPARE(c["name"_L1], u"Dra. Ana Lúcia Souza"_s);
        QCOMPARE(c["nick"_L1], u"Aninha,Ana Souza"_s);
        QCOMPARE(c["birthday"_L1], u"--02-29"_s);
        QCOMPARE(c["phones"_L1].toArray().size(), 3); // one of them was there in another way to write it
        QCOMPARE(row(c, "phones", 2, "label"), u"Praia"_s);
        QCOMPARE(row(c, "emails", 0, "label"), u"Loja"_s); // the groups of both had the same name
        QCOMPARE(c["emails"_L1].toArray().size(), 3);
        QCOMPARE(c["addresses"_L1].toArray().size(), 2);
        QCOMPARE(c["labels"_L1].toArray(), (QJsonArray{u"Amigos"_s, u"Trabalho, antigo"_s, u"Vizinhos"_s}));
        const QString notes = c["notes"_L1].toString();
        for (const char *one : {"Uma nota", "Outra nota", "Outra", "Dona", "1980-02-29"})
            QVERIFY2(notes.contains(QLatin1StringView(one)), one);
        QVERIFY(all.bytes().contains("X-UNKNOWN:other") && all.bytes().contains("X-NEW:1") && all.bytes().contains("PHOTO;ENCODING=b:AAAA"));
        QCOMPARE(left(a, all).size(), 3); // NICKNAME, NOTE, CATEGORIES have more in them
        QCOMPARE(Contact::essence(Contact::merge({a, a})), Contact::essence(a));
        QCOMPARE(Contact::essence(Contact::merge({all, b})), Contact::essence(all)); // the second time there is nothing new
    }

    void mergeLosesNothing() // made-up contacts in any combination: every value is somewhere in the result
    {
        QRandomGenerator dice(2323);
        const auto word = [&] { return QString::number(dice.bounded(10'000'000, 99'999'999)); };
        const auto some = [&](const QStringList &from) { return from[dice.bounded(from.size())]; };
        for (int round = 0; round < 1500; ++round) {
            QList<Card> cards;
            QStringList values;
            for (int n = dice.bounded(2, 5); n; --n) {
                const bool four = dice.bounded(4) == 0;
                QByteArray lines;
                const auto put = [&](const QString &head, const QString &value) {
                    values << value;
                    lines += (lines.isEmpty() ? "" : "\n") + head.toUtf8() + value.toUtf8();
                };
                if (dice.bounded(5)) {
                    const QString name = some({u"Ana Silva"_s, u"José"_s, u"Name"_s + word()});
                    put(u"FN:"_s, name);
                    put(u"N:"_s, name);
                }
                for (int i = dice.bounded(4); i; --i)
                    put(some({u"TEL:"_s, u"TEL;TYPE=CELL:"_s, u"a.TEL;TYPE=WORK:"_s}), some({u"+49 30 "_s, u"030 "_s, u"+1 (555) "_s, QString()}) + word());
                for (int i = dice.bounded(4); i; --i)
                    put(some({u"EMAIL:"_s, u"b.EMAIL:"_s}), some({u"same@example.org"_s, u"a"_s + word() + u"@example.org"_s}));
                for (const QString &one : {u"ORG:"_s, u"TITLE:"_s, u"ROLE:"_s, u"NOTE:"_s, u"NICKNAME:"_s, u"URL:https://"_s, u"X-THING:"_s, u"CATEGORIES:"_s, u"X-PHONETIC-LAST-NAME:"_s, u"GEO:"_s, u"IMPP:x:"_s, u"ADR:;;"_s, u"b.X-ABLabel:"_s, u"PHOTO;ENCODING=b:"_s, u"MAILER:"_s})
                    if (dice.bounded(3) == 0 && (one != "b.X-ABLabel:"_L1 || lines.contains("b.EMAIL")))
                        put(one, u"v"_s + word());
                if (dice.bounded(2))
                    put(u"BDAY:"_s, u"19%1-0%2-1%3"_s.arg(dice.bounded(10, 99)).arg(dice.bounded(1, 9)).arg(dice.bounded(10)));
                if (lines.isEmpty())
                    put(u"FN:"_s, u"Only"_s + word());
                cards << Card::one(card(four ? "4.0" : "3.0", lines));
            }
            const Card all = Contact::merge(cards);
            const QByteArray text = QByteArray(all.bytes()).replace("\r\n ", "");
            QString plain = Line::plain(text);
            for (const QString &one : std::as_const(values)) {
                bool there = plain.contains(one);
                if (!there && one.contains(u' ')) // a number that is there with its country
                    there = std::any_of(all.lines.begin(), all.lines.end(), [&](const Line &line) { return line.name() == "TEL" && Contact::samePhone(Contact::digits(line.text()), Contact::digits(one)); });
                if (!there)
                    QFAIL(qPrintable(one + u" is lost in\n"_s + plain));
            }
            QCOMPARE(Card::one(all.bytes()).lines, all.lines);
            for (const char *once : {"UID", "N", "FN", "BDAY", "VERSION"})
                QVERIFY(std::count_if(all.lines.begin(), all.lines.end(), [&](const Line &line) { return line.name() == once; }) <= 1);
        }
    }

    // ---- What a server makes of it

    void asServersWriteIt()
    {
        const Card sent = Card::one(card("3.0", "UID:1\nFN:Ana\nN:;Ana;;;\nTEL;TYPE=CELL:+49 170 1234567\nTEL;TYPE=HOME:030 1234567\nitem1.EMAIL:a@example.org\nitem1.X-ABLabel:Shop\nX-MINE:kept\nADR;TYPE=HOME:;;Street 1;Town;;;"));
        // the same in another way: nothing is lost, and nothing comes twice
        const Card same = Card::one(card("3.0", "N:;Ana;;;\nFN:Ana\nTEL;TYPE=\"MOBILE\":+491701234567\nTEL;TYPE=HOME:+49301234567\nEMAIL;TYPE=INTERNET:A@example.org\nX-MINE:kept\nADR;TYPE=HOME;LABEL=x:;;Street 1;Town;;;\nUID:google-1\nREV:2026"));
        QVERIFY(Contact::lost(same, sent).isEmpty());
        QVERIFY(Contact::holds(sent, same));
        // a number written in a way that nobody recognizes, but there are as many: it isn't doubled
        Card odd = same;
        odd.lines[2] = {"TEL:+44 999 555 000 1"};
        QVERIFY(Contact::lost(odd, sent).isEmpty());
        // one address and an unknown line are missing
        const Card less = Card::one(card("3.0", "N:;Ana;;;\nFN:Ana\nTEL:+491701234567\nTEL:+49301234567\nADR:;;Street 1;Town;;;"));
        const auto lost = Contact::lost(less, sent);
        QCOMPARE(lost.size(), 3); // with its label
        QVERIFY(!Contact::holds(sent, less));
        Card back = less;
        Contact::append(back, lost);
        QCOMPARE(row(Contact::read(back), "emails", 0, "label"), u"Shop"_s);
        QVERIFY(!Contact::holds(sent, Card::one(card("3.0", "FN:Ana\nTEL:+49 170 1234567\nTEL:030 1234567\nEMAIL:a@example.org\nEMAIL:another@example.org")))); // somebody else's
    }
    void essence()
    {
        const Card a = Card::one(card("3.0", "FN:A\nN:B;A;;;\nTEL;TYPE=HOME,VOICE:1\nitem1.EMAIL:x\nitem1.X-ABLabel:L\nREV:1\nNOTE:a\\nb"));
        const Card b = Card::one(card("3.0", "REV:2\nPRODID:x\nN:B;A\nFN:A\nTEL;type=voice;type=home:1\ng.EMAIL:x\ng.X-ABLabel:L\nNOTE:a\\Nb"));
        QCOMPARE(Contact::essence(a), Contact::essence(b));
        Card c = b;
        c.lines.last() = {"NOTE:a b"};
        QVERIFY(Contact::essence(a) != Contact::essence(c));
        QVERIFY(Contact::essence(a) != Contact::essence(Card::one(card("3.0", "FN:A\nN:B;A;;;\nTEL;TYPE=WORK,VOICE:1\nitem1.EMAIL:x\nitem1.X-ABLabel:L\nNOTE:a\\nb"))));
        QVERIFY(Contact::essence(a) != Contact::essence(Card::one(card("3.0", "FN:A\nN:B;A;;;\nTEL;TYPE=HOME,VOICE:1\nitem1.EMAIL:x\nitem1.X-ABLabel:M\nNOTE:a\\nb"))));
    }

    void photos()
    {
        const auto photo = [](const QByteArray &version, const QByteArray &line) { return Contact::photo(Card::one(card(version, "FN:A\n" + line))); };
        QCOMPARE(photo("3.0", "PHOTO;ENCODING=b;TYPE=PNG:QUJD").bytes, "ABC");
        QCOMPARE(photo("3.0", "PHOTO;VALUE=uri:https://pictures.example/a\\,b.jpg").url, QUrl(u"https://pictures.example/a,b.jpg"_s));
        QCOMPARE(photo("4.0", "PHOTO:data:image/jpeg;base64,QUJD").bytes, "ABC");
        QCOMPARE(photo("3.0", "PHOTO;VALUE=uri:data:image/jpeg\\;base64\\,QUJD").bytes, "ABC");
        for (const char *one : {"PHOTO;VALUE=uri:file:///etc/passwd", "PHOTO:", "PHOTO:garbage", "PHOTO;VALUE=uri:ftp://x/y", "PHOTO:data:nothing", "PHOTO;VALUE=uri:javascript:alert(1)"}) {
            QVERIFY(photo("3.0", one).url.isEmpty());
            QVERIFY(photo("3.0", one).bytes.isEmpty());
        }
        QString problem;
        const Card with = Contact::change(Card::one(card("3.0", "FN:A\nPHOTO:x")), {{u"picture"_s, u"iVBORw0KGgo="_s}}, &problem);
        QCOMPARE(Contact::photo(with).bytes, QByteArray::fromBase64("iVBORw0KGgo="));
        QVERIFY(with.bytes().contains("TYPE=PNG"));
    }
};

QTEST_GUILESS_MAIN(TstCard)
#include "tst_card.moc"
