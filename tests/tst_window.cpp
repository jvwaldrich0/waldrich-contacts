// SPDX-License-Identifier: GPL-3.0-or-later
#include "decoder.h"
#include "mirror.h"
#include "people.h"
#include "photos.h"

#include <QAbstractItemModelTester>
#include <QBuffer>
#include <QGuiApplication>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
QJsonObject row(qint64 id, const QString &first, const QString &last, const QString &birthday = {}, const QStringList &labels = {}, const QString &book = u"here"_s)
{
    QJsonObject out{{u"id"_s, id}, {u"book"_s, book}, {u"name"_s, QString(first + u' ' + last).trimmed()}, {u"first"_s, first}, {u"last"_s, last}};
    if (!birthday.isEmpty())
        out.insert(u"birthday"_s, birthday);
    if (!labels.isEmpty())
        out.insert(u"labels"_s, QJsonArray::fromStringList(labels));
    return out;
}
QStringList names(const People &people, int role = People::Name)
{
    QStringList out;
    for (int i = 0; i < people.count(); ++i)
        out << people.index(i).data(role).toString();
    return out;
}
QByteArray picture(QSize size, const char *format, QColor color = Qt::red)
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray out;
    QBuffer to(&out);
    to.open(QIODevice::WriteOnly);
    image.save(&to, format);
    return out;
}
}

// The list as the window shows it, days as they are typed, and pictures that nobody should trust.
class TestWindow : public QObject
{
    Q_OBJECT
    const QDate m_today{2026, 12, 24};

private Q_SLOTS:
    void order()
    {
        People people{QLocale(QLocale::English)};
        QAbstractItemModelTester tester(&people);
        const QJsonArray all{row(1, u"Zoe"_s, u"Abreu"_s), row(2, u"Élio"_s, u"Zanetti"_s), row(3, u"Eva"_s, u"Moura"_s), row(4, u"ana"_s, u"Borges"_s), row(5, u"Ana"_s, u"Alves"_s), row(6, {}, {}), row(7, u"Ítalo"_s, u"Costa"_s), row(8, u"4U"_s, {}), row(9, u"太郎"_s, u"山田"_s)};
        people.take(all, false, m_today);
        QCOMPARE(names(people).mid(0, 6), (QStringList{u"Ana Alves"_s, u"ana Borges"_s, u"Élio Zanetti"_s, u"Eva Moura"_s, u"Ítalo Costa"_s, u"Zoe Abreu"_s}));
        QCOMPARE(names(people, People::Letter).mid(0, 6), (QStringList{u"A"_s, u"A"_s, u"E"_s, u"E"_s, u"I"_s, u"Z"_s}));
        QCOMPARE(names(people, People::Letter).mid(7), (QStringList{u"#"_s, u"#"_s})); // the ones without a letter are the last
        QCOMPARE(names(people, People::Letter)[6], u"太"_s);
        people.take(all, true, m_today);
        QCOMPARE(names(people).mid(0, 6), (QStringList{u"Zoe Abreu"_s, u"Ana Alves"_s, u"ana Borges"_s, u"Ítalo Costa"_s, u"Eva Moura"_s, u"Élio Zanetti"_s}));
    }
    void scopes()
    {
        People people{QLocale(QLocale::English)};
        people.take({row(1, u"A"_s, u"x"_s, {}, {u"Friends"_s}), row(2, u"B"_s, u"x"_s, {}, {u"Friends"_s, u"work: big"_s}, u"there"_s), row(3, u"C"_s, u"x"_s)}, false, m_today);
        QCOMPARE(people.all(), 3);
        QCOMPARE(people.labels().size(), 2);
        QCOMPARE(people.labels()[0].toMap()[u"count"_s].toInt(), 2);
        people.setScope(u"label:work: big"_s);
        QCOMPARE(names(people), (QStringList{u"B x"_s}));
        people.setScope(u"book:here"_s);
        QCOMPARE(names(people), (QStringList{u"A x"_s, u"C x"_s}));
        const QJsonArray hits{row(3, u"C"_s, u"x"_s), row(2, u"B"_s, u"x"_s)};
        people.find(&hits); // of everything, and in this order
        QCOMPARE(names(people), (QStringList{u"C x"_s, u"B x"_s}));
        QCOMPARE(names(people, People::Letter), (QStringList{QString(), QString()}));
        people.find(nullptr);
        QCOMPARE(people.count(), 2);
    }
    void birthdays()
    {
        People people{QLocale(QLocale::English, QLocale::UnitedStates)};
        people.setScope(u"days"_s);
        people.take({row(1, u"Yesterday"_s, {}, u"1990-12-23"_s), row(2, u"Today"_s, {}, u"1996-12-24"_s), row(3, u"Leap"_s, {}, u"2000-02-29"_s), row(4, u"Unknown"_s, {}, u"--12-25"_s), row(5, u"None"_s, {}), row(6, u"Baby"_s, {}, u"2026-12-24"_s)}, false, m_today);
        QCOMPARE(names(people), (QStringList{u"Baby"_s, u"Today"_s, u"Unknown"_s, u"Leap"_s, u"Yesterday"_s}));
        QCOMPARE(people.birthdays(), 5);
        QCOMPARE(people.idAt(2), 4.); // tomorrow
        QCOMPARE(people.idAt(3), 3.);
        QCOMPARE(people.idAt(4), 1.); // in a year
        QCOMPARE(people.index(3).data(People::Note).toString().section(u' ', 0, 1), u"February 28"_s); // 2027 has no 29
        QCOMPARE(people.index(3).data(People::Letter).toString(), u"February 2027"_s);
        QVERIFY(people.index(people.rowOf(2)).data(People::Note).toString().contains(u"30"_s));
        QVERIFY(!people.index(people.rowOf(6)).data(People::Note).toString().contains(u"0"_s)); // born today: no age
        QVERIFY(!people.index(people.rowOf(4)).data(People::Note).toString().contains(u"2026"_s));
    }
    void picking()
    {
        People people{QLocale(QLocale::English)};
        QJsonArray all;
        for (int i = 1; i <= 9; ++i)
            all << row(i, QString::number(i), {});
        people.take(all, false, m_today);
        people.pick(4);
        people.pickTo(4, 6);
        QCOMPARE(people.picked(), (QVariantList{5., 6., 7.}));
        people.pick(5);
        QCOMPARE(people.picked(), (QVariantList{5., 7.}));
        all.removeAt(4); // deleted somewhere else: nothing can be done with it any more
        people.take(all, false, m_today);
        QCOMPARE(people.picked(), (QVariantList{7.}));
        people.pickTo(-5, 500);
        QCOMPARE(people.picked().size(), 8);
        people.setScope(u"days"_s);
        QCOMPARE(people.picked().size(), 0); // nothing that isn't seen is deleted
        people.pickNone();
        for (const int none : {-1, 0, 3})
            people.pick(none);
        people.pickTo(0, -1); // Ctrl+A in an empty list
        QCOMPARE(people.picked().size(), 0);
        QCOMPARE(people.idAt(3), 0.);
        QCOMPARE(people.rowOf(77), -1);
        QVERIFY(people.one(77).isEmpty());
    }
    void anyChange() // the list says exactly what changed: a view that only listens has the same
    {
        QRandomGenerator dice(7);
        People people{QLocale(QLocale::English)};
        QAbstractItemModelTester tester(&people);
        QStringList view;
        connect(&people, &People::rowsRemoved, this, [&](const QModelIndex &, int a, int b) { view.remove(a, b - a + 1); });
        connect(&people, &People::rowsInserted, this, [&](const QModelIndex &, int a, int b) { for (int i = a; i <= b; ++i) view.insert(i, names(people)[i]); });
        connect(&people, &People::dataChanged, this, [&](const QModelIndex &a, const QModelIndex &b) { for (int i = a.row(); i <= b.row(); ++i) view[i] = names(people)[i]; });
        for (int turn = 0; turn < 400; ++turn) {
            QJsonArray all;
            const int most = dice.bounded(1, 12);
            for (int id = 1; id < 12; ++id)
                if (dice.bounded(12) < most)
                    all << row(id, QChar(u'A' + dice.bounded(turn % 5 ? 3 : 26)) + QString::number(dice.bounded(3)), {});
            people.take(all, false, m_today);
            QCOMPARE(view, names(people));
            QCOMPARE(view.size(), all.size());
        }
    }
    void many()
    {
        QJsonArray all;
        for (int i = 0; i < 10000; ++i)
            all << row(i + 1, u"Name%1"_s.arg((i * 7919) % 10000), u"Ção"_s, u"--01-02"_s, {u"L%1"_s.arg(i % 20)});
        People people{QLocale(QLocale::English)};
        QElapsedTimer time;
        time.start();
        people.take(all, false, m_today);
        qInfo("10,000 sorted in %lld ms", time.elapsed());
        QVERIFY(time.elapsed() < 1500);
        QCOMPARE(people.count(), 10000);
        QCOMPARE(people.index(9).data(People::Name).toString(), u"Name9 Ção"_s); // numbers as numbers
    }

    // ---- Days
    void days()
    {
        Mirror mirror;
        for (const QString &day : {u"1985-04-12"_s, u"--04-12"_s, u"2000-02-29"_s, u"--02-29"_s, u"1899-12-31"_s, u"2031-01-02"_s}) {
            QCOMPARE(mirror.readDay(mirror.typed(day)), day);
            QVERIFY2(!mirror.write(day).contains(u"--"_s), qPrintable(mirror.write(day)));
            QCOMPARE(mirror.write(day).contains(day.left(4)), !day.startsWith(u'-'));
        }
        QCOMPARE(mirror.readDay(u" 1985-04-12 "_s), u"1985-04-12"_s); // so in every locale
        QCOMPARE(mirror.readDay(u"1985/4/2"_s), u"1985-04-02"_s);
        for (const QString &wrong : {u""_s, u"x"_s, u"12"_s, u"30/30/2000"_s, u"2023-02-29"_s, u"1/2/3/4"_s, u"0/0"_s, u"99999999999/1/2000"_s, u"00/00/0000"_s})
            QCOMPARE(mirror.readDay(wrong), QString());
        const QString locale = qEnvironmentVariable("LC_ALL");
        if (locale.startsWith("pt_BR"_L1)) {
            QCOMPARE(mirror.readDay(u"12/4/85"_s), u"1985-04-12"_s);
            QCOMPARE(mirror.readDay(u"12.4"_s), u"--04-12"_s);
            QCOMPARE(mirror.write(u"1985-04-12"_s), u"12 de abril de 1985"_s);
            QCOMPARE(mirror.write(u"--04-12"_s), u"12 de abril"_s);
        } else if (locale.startsWith("en_US"_L1)) {
            QCOMPARE(mirror.readDay(u"4/12/85"_s), u"1985-04-12"_s);
            QCOMPARE(mirror.write(u"1985-04-12"_s), u"April 12, 1985"_s);
        }
        QCOMPARE(mirror.until(QDate::currentDate().toString(u"--MM-dd"_s)), QDate::currentDate().toString(u"MM-dd"_s) == "02-29"_L1 ? mirror.until(u"--02-29"_s) : 0);
        QCOMPARE(mirror.turns(QDate::currentDate().addYears(-40).toString(Qt::ISODate)), 40);
        QCOMPARE(mirror.turns(u"--04-12"_s), 0);
        QCOMPARE(mirror.until(u"nonsense"_s), -1);
    }

    // ---- Pictures
    void confined()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath(u"mine"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        QProcess self;
        self.start(QCoreApplication::applicationFilePath(), {u"--confined"_s, file.fileName()});
        QVERIFY(self.waitForFinished());
        QCOMPARE(self.readAllStandardOutput().trimmed(), QByteArray("confined"));
        QVERIFY(file.exists());
    }
    void round()
    {
        QHash<qint64, QByteArray> bytes{{1, picture({300, 200}, "PNG")}, {2, picture({40, 900}, "JPEG", Qt::blue)}, {3, "not a picture"}, {4, {}}};
        Photos photos([&](qint64 id, const Photos::Bytes &then) { then(bytes.value(id)); });
        QHash<qint64, QImage> got;
        for (const qint64 id : {1, 2, 3, 4, 5})
            photos.round(id, 64, [&got, id](const QImage &image) { got.insert(id, image); });
        QTRY_COMPARE(got.size(), 5);
        QCOMPARE(got[1].size(), QSize(64, 64));
        QCOMPARE(got[1].pixelColor(0, 0).alpha(), 0); // round
        QVERIFY(got[1].pixelColor(32, 32).red() > 240);
        QCOMPARE(got[2].size(), QSize(64, 64));
        QVERIFY(got[2].pixelColor(32, 32).blue() > 240);
        QVERIFY(got[3].isNull() && got[4].isNull() && got[5].isNull());
    }
    void hostile() // whatever is in a contact, the window goes on
    {
        QByteArray huge = picture({8, 8}, "PNG"); // it says that it has 60000 x 60000
        huge.replace(16, 8, QByteArray::fromHex("0000ea600000ea60"));
        QList<QByteArray> all{huge, QByteArray(3'000'000, 'A'), "\x89PNG\r\n\x1a\n", "GIF89a", "<svg xmlns='http://www.w3.org/2000/svg'><image href='file:///etc/passwd'/></svg>", QByteArray(1, '\0')};
        const QByteArray good = picture({200, 200}, "JPEG");
        QRandomGenerator dice(3);
        for (int i = 0; i < 60; ++i) {
            QByteArray one = good.left(i % 3 ? good.size() : dice.bounded(int(good.size())));
            for (int n = 0; n < 6 && !one.isEmpty(); ++n)
                one[dice.bounded(int(one.size()))] = char(dice.bounded(256));
            all << one;
        }
        all << good;
        Photos photos([&](qint64 id, const Photos::Bytes &then) { then(all.value(id)); });
        int done = 0;
        QImage last;
        for (int i = 0; i < all.size(); ++i)
            photos.round(i, 48, [&, i](const QImage &image) { ++done; if (i == all.size() - 1) last = image; });
        QTRY_COMPARE_WITH_TIMEOUT(done, all.size(), 40000);
        QCOMPARE(last.size(), QSize(48, 48));
    }
    void prepared() // what goes into a contact
    {
        QTemporaryDir dir;
        const auto put = [&](const QString &name, const QByteArray &bytes) { QFile file(dir.filePath(name)); [[maybe_unused]] const bool open = file.open(QIODevice::WriteOnly); file.write(bytes); return file.fileName(); };
        Photos photos([](qint64, const Photos::Bytes &then) { then({}); });
        const auto prepare = [&](const QString &path) { QByteArray out = "?"; photos.prepare(path, [&](const QByteArray &jpeg) { out = jpeg; }); [&] { QTRY_VERIFY(out != "?"); }(); return out; };
        const QByteArray jpeg = prepare(put(u"a.png"_s, picture({3000, 2000}, "PNG")));
        QCOMPARE(QImage::fromData(jpeg).size(), QSize(512, 512));
        QVERIFY(jpeg.startsWith("\xff\xd8") && jpeg.size() < 100000);
        QCOMPARE(QImage::fromData(prepare(put(u"small.png"_s, picture({90, 60}, "PNG")))).size(), QSize(60, 60)); // never larger than it was
        QCOMPARE(prepare(put(u"text"_s, "hello")), QByteArray());
        QCOMPARE(prepare(dir.path()), QByteArray());
        QCOMPARE(prepare(dir.filePath(u"none"_s)), QByteArray());
        mkfifo(qPrintable(dir.filePath(u"pipe"_s)), 0600);
        QCOMPARE(prepare(dir.filePath(u"pipe"_s)), QByteArray()); // and it doesn't wait for one
    }
};

static int confinedSelf(const char *mine)
{
    const auto open1 = [](const char *path, int flags) { const int fd = open(path, flags, 0600); if (fd >= 0) close(fd); return fd >= 0; };
    if (!open1(mine, O_RDONLY) || !Decoder::confine()) { // could before, can't after
        puts("nothing to see");
        return 1;
    }
    QByteArray can;
    for (const int family : {AF_INET, AF_INET6, AF_UNIX, AF_NETLINK})
        if (socket(family, SOCK_STREAM, 0) >= 0 || socket(family, SOCK_DGRAM, 0) >= 0)
            can += "socket ";
    if (open1(mine, O_RDONLY))
        can += "read ";
    if (open1(mine, O_WRONLY) || open1((QByteArray(mine) + ".new").constData(), O_WRONLY | O_CREAT))
        can += "write ";
    if (!unlink(mine))
        can += "delete ";
    if (!kill(getppid(), 0))
        can += "signal ";
    fflush(stdout);
    char *none[] = {nullptr};
    char name[] = "true";
    char *arguments[] = {name, nullptr};
    execve("/usr/bin/true", arguments, none);
    puts(can.isEmpty() ? "confined" : can.constData());
    return can.isEmpty() ? 0 : 1;
}

int main(int argc, char *argv[])
{
    if (argc == 2 && !qstrcmp(argv[1], "--decoder"))
        return Decoder::run(argc, argv);
    if (argc == 3 && !qstrcmp(argv[1], "--confined"))
        return confinedSelf(argv[2]);
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/none"); // the one of the person has their contacts
    QGuiApplication app(argc, argv);
    TestWindow tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_window.moc"
