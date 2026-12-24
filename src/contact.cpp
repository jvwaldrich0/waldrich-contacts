// SPDX-License-Identifier: GPL-3.0-or-later
#include "contact.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("Contact", text);
}

const QByteArrayList Kinds{"TEL", "EMAIL", "ADR", "URL", "IMPP"};
const QStringList Keys{u"phones"_s, u"emails"_s, u"addresses"_s, u"links"_s, u"chats"_s};
const QStringList AddressKeys{u"box"_s, u"extra"_s, u"street"_s, u"city"_s, u"region"_s, u"code"_s, u"country"_s};
const QStringList NameKeys{u"last"_s, u"first"_s, u"middle"_s, u"prefix"_s, u"suffix"_s};
constexpr qsizetype MostText = 100'000, MostPhoto = 5'000'000;

QByteArray lineId(const Line &line)
{
    return QCryptographicHash::hash(line.raw, QCryptographicHash::Sha1).toHex().left(12);
}

QString labelOf(const Card &card, const Line &line) // that somebody gave it
{
    const QByteArray group = line.group();
    if (group.isEmpty())
        return {};
    for (const Line &one : card.lines)
        if (one.name() == "X-ABLABEL" && one.group().compare(group, Qt::CaseInsensitive) == 0)
            return one.text().trimmed();
    return {};
}

QByteArrayList types(const Line &line)
{
    QByteArrayList out;
    const auto all = line.parameters("TYPE");
    for (const QByteArray &one : all)
        out << one.toLower();
    return out;
}

// home, work, mobile, main, fax, pager, school, other, or empty; `own` when it is a label with other words
QString kindOf(const Card &card, const Line &line, QString *own)
{
    const auto known = [](QString word) {
        word = word.toLower();
        static const QHash<QString, QString> words{{u"home"_s, u"home"_s}, {u"work"_s, u"work"_s}, {u"mobile"_s, u"mobile"_s}, {u"cell"_s, u"mobile"_s}, {u"iphone"_s, u"mobile"_s}, {u"main"_s, u"main"_s}, {u"pager"_s, u"pager"_s}, {u"school"_s, u"school"_s},
            {u"other"_s, u"other"_s}, {u"fax"_s, u"fax"_s}, {u"homefax"_s, u"fax"_s}, {u"workfax"_s, u"fax"_s}, {u"homepage"_s, u"home"_s}};
        return words.value(word);
    };
    QString label = labelOf(card, line);
    if (label.startsWith("_$!<"_L1) && label.endsWith(">!$_"_L1)) { // of Apple, and Google
        label = label.sliced(4).chopped(4);
        if (const QString kind = known(label); !kind.isEmpty())
            return kind;
    }
    if (!label.isEmpty()) {
        *own = label;
        return {};
    }
    const QByteArrayList all = types(line);
    for (const char *one : {"cell", "mobile", "fax", "pager", "main", "school", "home", "work", "other"})
        if (all.contains(one))
            return known(QString::fromLatin1(one));
    return {};
}

void setKind(Card &card, qsizetype at, const QString &kind, const QString &label)
{
    Line &line = card.lines[at];
    QList<QByteArray> left;
    const auto had = line.parameters("TYPE");
    static const QByteArrayList ours{"home", "work", "cell", "mobile", "fax", "pager", "main", "school", "other"};
    for (const QByteArray &one : had)
        if (!ours.contains(one.toLower()))
            left << one;
    static const QHash<QString, QByteArray> words{{u"home"_s, "HOME"}, {u"work"_s, "WORK"}, {u"mobile"_s, "CELL"}, {u"fax"_s, "FAX"}, {u"pager"_s, "PAGER"}, {u"main"_s, "MAIN"}, {u"school"_s, "SCHOOL"}, {u"other"_s, "OTHER"}};
    if (label.isEmpty() && words.contains(kind))
        left << words.value(kind);
    line.setParameters("TYPE", left);
    const QByteArray group = line.group();
    const auto isLabel = [&](const Line &one) { return one.name() == "X-ABLABEL" && !group.isEmpty() && one.group().compare(group, Qt::CaseInsensitive) == 0; };
    const Line wanted{(group.isEmpty() ? card.freeGroup() : group) + ".X-ABLabel:" + Line::escape(label)};
    const auto it = std::find_if(card.lines.begin(), card.lines.end(), isLabel);
    if (label.isEmpty()) {
        card.lines.removeIf(isLabel);
    } else if (it != card.lines.end()) {
        *it = wanted;
    } else {
        line.setGroup(wanted.group());
        card.lines.insert(at + 1, wanted);
    }
}

QString valueOf(const Line &line)
{
    QString text = line.text().trimmed();
    if (line.name() == "TEL" && text.startsWith("tel:"_L1, Qt::CaseInsensitive))
        text = QUrl::fromPercentEncoding(text.mid(4).toUtf8());
    if (line.name() == "EMAIL" && text.startsWith("mailto:"_L1, Qt::CaseInsensitive))
        text = QUrl::fromPercentEncoding(text.mid(7).toUtf8());
    return text;
}

void changeParts(Line &line, const QStringList &keys, const QJsonObject &fields) // the ones that aren't given stay letter by letter
{
    QByteArrayList parts = line.parts();
    while (parts.size() < keys.size())
        parts << QByteArray();
    for (qsizetype i = 0; i < keys.size(); ++i)
        if (fields.contains(keys[i]) && fields.value(keys[i]).toString().trimmed() != Line::plain(parts[i]).trimmed())
            parts[i] = Line::escape(fields.value(keys[i]).toString().trimmed());
    line.setValue(parts.join(';'));
}

QString composed(const Card &card) // the name as it is said
{
    const Line *line = card.line("N");
    if (!line)
        return {};
    QStringList f = line->fields();
    f.resize(5);
    const auto eastern = [](const QString &text) {
        return !text.isEmpty() && std::all_of(text.begin(), text.end(), [](QChar c) {
            const auto script = c.script();
            return script == QChar::Script_Han || script == QChar::Script_Hiragana || script == QChar::Script_Katakana || script == QChar::Script_Hangul || script == QChar::Script_Common;
        }) && text[0].script() != QChar::Script_Common;
    };
    if (eastern(f[0]) && eastern(f[1])) // the family first, and without a space
        return f[3] + f[0] + f[1] + f[4];
    return QStringList{f[3], f[1], f[2], f[0], f[4]}.join(u' ').simplified();
}

QString shownName(const Card &card)
{
    QString out = card.text("FN").simplified();
    if (out.isEmpty())
        out = composed(card);
    if (out.isEmpty())
        out = card.text("NICKNAME").simplified();
    if (out.isEmpty() && card.line("ORG"))
        out = card.line("ORG")->fields().value(0).simplified();
    for (const char *name : {"EMAIL", "TEL"})
        if (out.isEmpty() && card.line(name))
            out = valueOf(*card.line(name));
    return out.left(500);
}

QString usualName(Card card) // when nobody wrote another one
{
    card.remove("FN");
    return shownName(card);
}

const Line *anniversaryOf(const Card &card)
{
    for (const Line &one : card.lines) {
        const QByteArray name = one.name();
        if (name == "ANNIVERSARY" || name == "X-ANNIVERSARY" || name == "X-KADDRESSBOOK-X-ANNIVERSARY" || name == "X-EVOLUTION-ANNIVERSARY" || (name == "X-ABDATE" && labelOf(card, one).contains("anniversary"_L1, Qt::CaseInsensitive)))
            return &one;
    }
    return nullptr;
}

Contact::Day dayOf(const Line *line)
{
    if (!line)
        return {};
    Contact::Day day = Contact::Day::read(line->text());
    if (const QByteArray none = line->parameter("X-APPLE-OMIT-YEAR"); !none.isEmpty() && day.year == none.toInt())
        day.year = 0;
    return day;
}

void putDay(Card &card, Line line, const Contact::Day &day)
{
    line.setParameters("VALUE", {});
    line.setParameters("X-APPLE-OMIT-YEAR", {});
    if (card.version == "4.0") {
        line.setValue(day.year ? day.text().remove(u'-').toLatin1() : "--" + day.text().mid(2).remove(u'-').toLatin1());
    } else if (day.year) {
        line.setValue(day.text().toLatin1());
    } else { // 3.0 has no days without a year; this is how Apple writes it, and a leap year keeps February 29
        line.setParameters("X-APPLE-OMIT-YEAR", {"1604"});
        line.setValue(Contact::Day{1604, day.month, day.day}.text().toLatin1());
    }
    card.lines << line;
}

QStringList labelsOf(const Card &card)
{
    QStringList out;
    for (const Line &line : card.lines) {
        if (line.name() != "CATEGORIES")
            continue;
        const QByteArrayList all = Line::split(line.value(), ',');
        for (const QByteArray &one : all)
            if (const QString text = Line::plain(one).simplified(); !text.isEmpty() && !out.contains(text))
                out << text;
    }
    return out;
}

QString notesOf(const Card &card)
{
    QStringList out;
    for (const Line &line : card.lines)
        if (line.name() == "NOTE" && !line.text().trimmed().isEmpty())
            out << line.text().trimmed();
    return out.join(u"\n\n"_s);
}

bool isGroup(const Card &card)
{
    return card.text("KIND").trimmed().compare("group"_L1, Qt::CaseInsensitive) == 0 || card.text("X-ADDRESSBOOKSERVER-KIND").trimmed().compare("group"_L1, Qt::CaseInsensitive) == 0;
}

QByteArray photoKey(const Card &card)
{
    const Line *line = card.line("PHOTO");
    return line && !line->value().trimmed().isEmpty() ? QCryptographicHash::hash(line->value(), QCryptographicHash::Sha1).toHex().left(12) : QByteArray();
}

// What two lines have to have in common to say the same.
QString meaning(const Line &line)
{
    const QByteArray name = line.name();
    if (name == "EMAIL" || name == "IMPP")
        return valueOf(line).toCaseFolded();
    if (name == "URL") {
        QString text = valueOf(line).toCaseFolded();
        return text.endsWith(u'/') ? text.chopped(1) : text;
    }
    if (name == "ADR" || name == "N" || name == "ORG") {
        QStringList all;
        const QStringList fields = line.fields();
        for (const QString &one : fields)
            if (!one.isEmpty())
                all << one.simplified().toCaseFolded();
        return all.join(u'\n');
    }
    if (line.value().size() > 2000) // a picture or a key: the same bytes, folded in any way
        return QString::fromLatin1(QCryptographicHash::hash(line.value().simplified(), QCryptographicHash::Sha1).toHex());
    return line.text().trimmed();
}

bool says(const Line &a, const Line &b) // everything that b does
{
    if (a.name() == "TEL") {
        const QString one = valueOf(a), two = valueOf(b), first = Contact::digits(one), second = Contact::digits(two);
        const auto extension = [](const QString &text) { // what is dialled after somebody answers
            const qsizetype at = text.indexOf(QRegularExpression(u"[;,xp]|ext"_s, QRegularExpression::CaseInsensitiveOption));
            return at > 0 ? text.mid(at).remove(QRegularExpression(u"[^0-9]"_s)) : QString();
        };
        if (!first.isEmpty() && !second.isEmpty())
            return Contact::samePhone(first, second) && first.size() >= second.size() && extension(one) == extension(two); // the longer one has the country
    }
    return meaning(a) == meaning(b);
}

bool ownWays(const QByteArray &name) // that no person wrote
{
    static const QSet<QByteArray> names{"VERSION", "UID", "REV", "PRODID", "X-ABUID", "X-ABLABEL", "X-ABADR", "X-IMAGETYPE", "X-IMAGEHASH", "X-SHARED-PHOTO-DISPLAY-PREF", "CLIENTPIDMAP", "SOURCE"};
    return names.contains(name);
}

bool single(const QByteArray &name) // one contact has one
{
    static const QSet<QByteArray> names{"FN", "N", "BDAY", "PHOTO", "NOTE", "ORG", "TITLE", "ROLE", "NICKNAME", "GENDER", "KIND", "X-ADDRESSBOOKSERVER-KIND", "X-ABSHOWAS", "SORT-STRING", "X-PHONETIC-FIRST-NAME", "X-PHONETIC-LAST-NAME", "X-PHONETIC-MIDDLE-NAME", "X-PHONETIC-ORG",
        "ANNIVERSARY", "X-ANNIVERSARY", "X-GENDER", "GEO", "TZ", "CLASS", "MAILER"};
    return names.contains(name);
}

void addNote(Card &card, const QString &text)
{
    if (text.trimmed().isEmpty())
        return;
    for (Line &line : card.lines)
        if (line.name() == "NOTE") {
            const QString had = line.text().trimmed();
            if (!had.contains(text.trimmed()))
                line.setValue(Line::escape(had.isEmpty() ? text.trimmed() : had + u"\n\n"_s + text.trimmed()));
            return;
        }
    card.lines << Line{"NOTE:" + Line::escape(text.trimmed())};
}
}

// ---- Words, numbers and days

QString Contact::flat(const QString &text)
{
    QString out;
    out.reserve(text.size());
    const QString split = text.normalized(QString::NormalizationForm_KD).toCaseFolded();
    static const QHash<QChar, QString> special{{u'ø', u"o"_s}, {u'ł', u"l"_s}, {u'đ', u"d"_s}, {u'æ', u"ae"_s}, {u'œ', u"oe"_s}, {u'ı', u"i"_s}, {u'ð', u"d"_s}, {u'þ', u"th"_s}, {u'ß', u"ss"_s}};
    for (QChar c : split) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        const auto it = c.unicode() < 128 ? special.cend() : special.constFind(c);
        it == special.cend() ? out += c : out += *it;
    }
    return out;
}

QString Contact::digits(const QString &phone)
{
    QString text = phone.trimmed();
    if (const qsizetype end = text.indexOf(QRegularExpression(u"[;,xp]|ext"_s, QRegularExpression::CaseInsensitiveOption)); end > 0) // what is dialled after somebody answers
        text.truncate(end);
    if (text.startsWith(u'+') || text.startsWith("00"_L1))
        text.remove("(0)"_L1);
    QString out;
    for (QChar c : std::as_const(text))
        if (c.isDigit() && (c.digitValue() || !out.isEmpty())) // not the zeros in front: 0049, 030
            out += QChar(u'0' + c.digitValue());
    return out;
}

bool Contact::samePhone(const QString &a, const QString &b)
{
    const QString &shorter = a.size() < b.size() ? a : b, &longer = a.size() < b.size() ? b : a;
    return a == b || (shorter.size() >= 7 && longer.size() - shorter.size() <= 4 && longer.endsWith(shorter)); // one with the country and one without
}

QDate Contact::Day::in(int which) const
{
    const QDate date(which, month, day);
    return date.isValid() || month != 2 || day != 29 ? date : QDate(which, 2, 28);
}

QString Contact::Day::text() const
{
    if (!valid())
        return {};
    return (year ? u"%1-"_s.arg(year, 4, 10, u'0') : u"--"_s) + u"%1-%2"_s.arg(month, 2, 10, u'0').arg(day, 2, 10, u'0');
}

Contact::Day Contact::Day::read(const QString &given)
{
    QString text = given.trimmed().section(u'T', 0, 0);
    Day out;
    static const QRegularExpression whole(u"^(\\d{4})-?(\\d{2})-?(\\d{2})$"_s), yearless(u"^--(\\d{2})-?(\\d{2})$"_s);
    if (const auto m = whole.match(text); m.hasMatch())
        out = {m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()};
    else if (const auto m = yearless.match(text); m.hasMatch())
        out = {0, m.captured(1).toInt(), m.captured(2).toInt()};
    if (!QDate(out.year ? out.year : 1604, out.month, out.day).isValid())
        return {};
    return out;
}

// ---- Reading

QString Contact::name(const Card &card)
{
    return shownName(card);
}

Contact::Photo Contact::photo(const Card &card)
{
    const Line *line = card.line("PHOTO");
    if (!line)
        return {};
    const QByteArray value = line->value().trimmed();
    const QString text = line->text().trimmed();
    if (text.startsWith("data:"_L1, Qt::CaseInsensitive)) {
        const qsizetype comma = text.indexOf(u',');
        const QByteArray data = text.mid(comma + 1).toLatin1();
        return {comma < 0 ? QByteArray() : text.left(comma).endsWith(";base64"_L1, Qt::CaseInsensitive) ? QByteArray::fromBase64(data) : QByteArray::fromPercentEncoding(data), {}};
    }
    const QByteArray encoding = line->parameter("ENCODING").toUpper();
    if (encoding == "B" || encoding == "BASE64")
        return {QByteArray::fromBase64(value), {}};
    const QUrl url(text, QUrl::StrictMode);
    if (url.scheme() == "http"_L1 || url.scheme() == "https"_L1)
        return {{}, url};
    return {value.size() > 200 ? QByteArray::fromBase64(value) : QByteArray(), {}}; // somebody forgot to say how it is written
}

QJsonObject Contact::read(const Card &card)
{
    QJsonObject out{{u"uid"_s, card.uid()}, {u"name"_s, shownName(card)}, {u"nick"_s, card.text("NICKNAME").trimmed()}, {u"title"_s, card.text("TITLE").trimmed()}, {u"role"_s, card.text("ROLE").trimmed()}, {u"notes"_s, notesOf(card).left(MostText)},
        {u"birthday"_s, dayOf(card.line("BDAY")).text()}, {u"anniversary"_s, dayOf(anniversaryOf(card)).text()}, {u"labels"_s, QJsonArray::fromStringList(labelsOf(card))}, {u"photo"_s, QString::fromLatin1(photoKey(card))}};
    const auto fields = [&](const char *name) { return card.line(name) ? card.line(name)->fields() : QStringList(); };
    const QStringList n = fields("N"), org = fields("ORG");
    for (int i = 0; i < NameKeys.size(); ++i)
        out.insert(NameKeys[i], n.value(i));
    out.insert(u"company"_s, org.value(0));
    out.insert(u"department"_s, org.value(1));
    if (const Photo is = photo(card); !is.url.isEmpty())
        out.insert(u"photoAt"_s, is.url.host());
    QHash<QByteArray, int> seen;
    QJsonArray lists[5], others;
    const Line *anniversary = anniversaryOf(card), *photoLine = card.line("PHOTO");
    static const QSet<QByteArray> shown{"FN", "N", "NICKNAME", "TITLE", "ROLE", "NOTE", "CATEGORIES", "ORG"};
    for (const Line &line : card.lines) {
        const QByteArray name = line.name();
        if (const qsizetype kind = Kinds.indexOf(name); kind >= 0) {
            QByteArray id = lineId(line);
            if (const int again = seen[id]++)
                id += '#' + QByteArray::number(again);
            QString own;
            const QString is = kindOf(card, line, &own);
            QJsonObject row{{u"id"_s, QString::fromLatin1(id)}, {u"kind"_s, is}, {u"label"_s, own}};
            if (types(line).contains("pref") || line.parameter("PREF") == "1")
                row.insert(u"first"_s, true);
            if (name == "ADR") {
                const QStringList parts = line.fields();
                for (int i = 0; i < AddressKeys.size(); ++i)
                    row.insert(AddressKeys[i], parts.value(i));
                if (parts.join(QString()).isEmpty())
                    continue;
            } else {
                const QString value = valueOf(line);
                if (value.isEmpty())
                    continue;
                row.insert(u"value"_s, value.left(MostText));
            }
            lists[kind] << row;
        } else if (!shown.contains(name) && !ownWays(name) && &line != anniversary && &line != photoLine && !(name == "BDAY" && dayOf(&line).valid())) {
            QString own;
            kindOf(card, line, &own);
            const QString text = line.fields().join(u' ').simplified();
            const bool readable = line.parameter("ENCODING").isEmpty() && line.value().size() < 1000 && !text.startsWith("data:"_L1);
            if (!line.value().trimmed().isEmpty() && others.size() < 100)
                others << QJsonObject{{u"name"_s, own.isEmpty() ? QString::fromUtf8(name) : own}, {u"text"_s, readable ? text : QString()}};
        }
    }
    for (int i = 0; i < 5; ++i)
        out.insert(Keys[i], lists[i]);
    out.insert(u"others"_s, others);
    return out;
}

QJsonObject Contact::brief(const Card &card)
{
    const QStringList n = card.line("N") ? card.line("N")->fields() : QStringList();
    const auto spoken = [&](const char *name, const QString &usual) { // the kana of a name in kanji
        const QString text = card.text(name).trimmed();
        return text.isEmpty() ? usual : text;
    };
    QJsonArray phones, emails;
    for (const Line &line : card.lines) {
        const QByteArray name = line.name();
        if (name != "TEL" && name != "EMAIL")
            continue;
        QString own;
        const QString kind = kindOf(card, line, &own), value = valueOf(line).left(500);
        if (!value.isEmpty() && (name == "TEL" ? phones : emails).size() < 50)
            (name == "TEL" ? phones : emails) << QJsonObject{{u"value"_s, value}, {u"kind"_s, kind}, {u"label"_s, own}};
    }
    QJsonObject out{{u"name"_s, shownName(card)}, {u"first"_s, spoken("X-PHONETIC-FIRST-NAME", n.value(1)).left(200)}, {u"last"_s, spoken("X-PHONETIC-LAST-NAME", n.value(0)).left(200)}, {u"company"_s, card.line("ORG") ? card.line("ORG")->fields().value(0).left(200) : QString()}};
    const auto put = [&](const QString &key, const QJsonValue &value) {
        if (!value.toString().isEmpty() || !value.toArray().isEmpty())
            out.insert(key, value);
    };
    put(u"nick"_s, card.text("NICKNAME").trimmed().left(200));
    put(u"phones"_s, phones);
    put(u"emails"_s, emails);
    put(u"birthday"_s, dayOf(card.line("BDAY")).text());
    put(u"labels"_s, QJsonArray::fromStringList(labelsOf(card)));
    put(u"photo"_s, QString::fromLatin1(photoKey(card)));
    if (!photo(card).url.isEmpty())
        out.insert(u"away"_s, true); // the picture is somewhere else
    if (isGroup(card))
        out.insert(u"group"_s, true);
    return out;
}

// ---- Changing

QString Contact::newUid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

Card Contact::withUid(Card card, const QString &uid)
{
    card.put("UID", uid);
    return card;
}

Card Contact::create(const QJsonObject &fields, QString *problem)
{
    Card card{"3.0", {}};
    card.lines << Line{"PRODID:-//Vitro//Vitro Contacts " APP_VERSION "//EN"} << Line{"UID:" + newUid().toUtf8()} << Line{"N:;;;;"} << Line{"FN:"};
    const Card out = change(card, fields, problem);
    if (out && shownName(out).isEmpty()) {
        *problem = tr("A contact needs a name, a company, a number or an address.");
        return {};
    }
    return out;
}

Card Contact::change(Card card, const QJsonObject &fields, QString *problem, bool *clash)
{
    const QJsonObject before = read(card), was = fields.value("was"_L1).toObject();
    for (auto it = was.begin(); it != was.end(); ++it)
        if (fields.contains(it.key()) && before.value(it.key()) != it.value() && before.value(it.key()) != fields.value(it.key())) {
            if (clash)
                *clash = true;
            return {};
        }
    for (const auto &value : fields)
        if (value.toString().size() > (MostPhoto * 4) / 3 + 10) {
            *problem = tr("This is too long.");
            return {};
        }

    // ---- the name
    const QString usual = usualName(card), shown = card.text("FN").simplified();
    if (std::any_of(NameKeys.begin(), NameKeys.end(), [&](const QString &key) { return fields.contains(key); })) {
        if (!card.line("N"))
            card.lines.prepend({"N:;;;;"});
        for (Line &line : card.lines)
            if (line.name() == "N") {
                changeParts(line, NameKeys, fields);
                break;
            }
    }
    const auto text = [&](const char *name, const QString &key) {
        if (fields.contains(key) && fields.value(key).toString().trimmed() != before.value(key).toString())
            card.put(name, fields.value(key).toString().trimmed());
    };
    text("NICKNAME", u"nick"_s);
    text("TITLE", u"title"_s);
    text("ROLE", u"role"_s);
    text("NOTE", u"notes"_s);
    if (fields.contains("company"_L1) || fields.contains("department"_L1)) {
        if (!card.line("ORG"))
            card.lines << Line{"ORG:;"};
        for (Line &line : card.lines)
            if (line.name() == "ORG") {
                changeParts(line, {u"company"_s, u"department"_s}, fields);
                while (line.raw.endsWith(';') && !line.raw.endsWith("\\;"))
                    line.raw.chop(1);
                break;
            }
        if (card.line("ORG")->fields().join(QString()).isEmpty())
            card.lines.removeAt(card.line("ORG") - card.lines.constData());
    }

    // ---- days, labels, the picture
    const auto day = [&](const QString &key, const Line *line, const QByteArray &fresh) {
        const QString wanted = fields.value(key).toString().trimmed();
        if (!fields.contains(key) || wanted == before.value(key).toString())
            return true;
        const Day is = Day::read(wanted);
        if (!wanted.isEmpty() && !is.valid()) {
            *problem = tr("This isn't a day: %1").arg(wanted.left(50));
            return false;
        }
        Line old = line ? *line : Line{fresh};
        const qsizetype at = line ? line - card.lines.constData() : -1;
        if (at >= 0)
            card.lines.removeAt(at);
        if (wanted.isEmpty()) {
            if (const QByteArray group = old.group(); !group.isEmpty())
                card.lines.removeIf([&](const Line &one) { return one.group() == group && one.name() == "X-ABLABEL"; });
        } else {
            putDay(card, old, is);
            if (at >= 0)
                card.lines.move(card.lines.size() - 1, at);
        }
        return true;
    };
    if (!day(u"birthday"_s, card.line("BDAY"), "BDAY:"))
        return {};
    const QByteArray group = card.freeGroup();
    const bool newDay = !anniversaryOf(card);
    if (!day(u"anniversary"_s, anniversaryOf(card), card.version == "4.0" ? QByteArray("ANNIVERSARY:") : group + ".X-ABDATE:"))
        return {};
    if (newDay && card.version != "4.0" && card.lines.last().group() == group)
        card.lines << Line{group + ".X-ABLabel:_$!<Anniversary>!$_"};
    if (fields.contains("labels"_L1) && fields.value("labels"_L1) != before.value("labels"_L1)) {
        QByteArrayList all;
        const QJsonArray wanted = fields.value("labels"_L1).toArray();
        for (const auto &one : wanted)
            if (const QByteArray label = Line::escape(one.toString().simplified().left(200)); !label.isEmpty() && !all.contains(label))
                all << label;
        card.remove("CATEGORIES");
        if (!all.isEmpty())
            card.lines << Line{"CATEGORIES:" + all.join(',')};
    }
    if (fields.contains("picture"_L1)) { // JPEG or PNG in base64, or empty to take it away
        const QByteArray bytes = QByteArray::fromBase64(fields.value("picture"_L1).toString().toLatin1());
        if (bytes.size() > MostPhoto) {
            *problem = tr("This is too long.");
            return {};
        }
        card.remove("PHOTO");
        const QByteArray type = bytes.startsWith("\x89PNG") ? "png" : "jpeg";
        if (!bytes.isEmpty())
            card.lines << Line{card.version == "4.0" ? "PHOTO:data:image/" + type + ";base64," + bytes.toBase64() : "PHOTO;ENCODING=b;TYPE=" + type.toUpper() + ':' + bytes.toBase64()};
    }

    // ---- numbers, addresses
    for (int kind = 0; kind < 5; ++kind) {
        const QJsonArray wishes = fields.value(Keys[kind]).toArray();
        for (const auto &one : wishes) {
            const QJsonObject wish = one.toObject();
            const QByteArray id = wish.value("id"_L1).toString().section(u'#', 0, 0).toLatin1();
            qsizetype at = -1;
            // by what it said when the person saw it, and never by its place: another device can have added one before it
            int turn = wish.value("id"_L1).toString().section(u'#', 1, 1).toInt();
            for (qsizetype i = 0; !id.isEmpty() && i < card.lines.size() && at < 0; ++i)
                if (card.lines[i].name() == Kinds[kind] && lineId(card.lines[i]) == id && turn-- == 0)
                    at = i;
            if (wish.value("gone"_L1).toBool()) {
                if (at < 0)
                    continue;
                const QByteArray group = card.lines[at].group();
                card.lines.removeAt(at);
                if (!group.isEmpty() && std::all_of(card.lines.begin(), card.lines.end(), [&](const Line &line) { return line.group() != group || line.name().startsWith("X-AB"); }))
                    card.lines.removeIf([&](const Line &line) { return line.group() == group; });
                continue;
            }
            const bool address = Kinds[kind] == "ADR";
            const QString value = wish.value("value"_L1).toString().trimmed();
            if (at < 0) {
                Line line{Kinds[kind] + (address ? QByteArray(":;;;;;;") : ":" + (Kinds[kind] == "URL" || Kinds[kind] == "IMPP" ? QString(value).remove(u'\n').toUtf8() : Line::escape(value)))};
                if (address)
                    changeParts(line, AddressKeys, wish);
                if (address ? line.fields().join(QString()).isEmpty() : value.isEmpty())
                    continue;
                qsizetype last = -1;
                for (qsizetype i = 0; i < card.lines.size(); ++i)
                    if (card.lines[i].name() == Kinds[kind])
                        last = i;
                if (last >= 0 && last + 1 < card.lines.size() && !card.lines[last].group().isEmpty() && card.lines[last + 1].group() == card.lines[last].group())
                    ++last; // after its label
                at = last < 0 ? card.lines.size() : last + 1;
                card.lines.insert(at, line);
                setKind(card, at, wish.value("kind"_L1).toString(), wish.value("label"_L1).toString().simplified().left(200));
                continue;
            }
            Line &line = card.lines[at];
            if (address) {
                changeParts(line, AddressKeys, wish);
            } else if (wish.contains("value"_L1) && value != valueOf(line)) {
                if (line.parameter("VALUE").toLower() == "uri" && (Kinds[kind] == "TEL" || Kinds[kind] == "EMAIL"))
                    line.setParameters("VALUE", {});
                line.setValue(Kinds[kind] == "URL" || Kinds[kind] == "IMPP" ? QString(value).remove(u'\n').toUtf8() : Line::escape(value));
            }
            QString own;
            const QString is = kindOf(card, line, &own), label = wish.value("label"_L1).toString().simplified().left(200);
            if ((wish.contains("kind"_L1) || wish.contains("label"_L1)) && (wish.value("kind"_L1).toString() != is || label != own))
                setKind(card, at, wish.value("kind"_L1).toString(), label);
        }
    }

    // ---- how it is shown: what somebody wrote, or the parts of the name
    const QString wanted = fields.value("shown"_L1).toString().simplified();
    if (!wanted.isEmpty())
        card.put("FN", wanted);
    else if (shown.isEmpty() || shown == usual || fields.contains("shown"_L1))
        card.put("FN", usualName(card));
    if (card.line("REV"))
        card.set({"REV:" + QDateTime::currentDateTimeUtc().toString(u"yyyyMMdd'T'HHmmss'Z'"_s).toLatin1()});
    return card;
}

// ---- For servers

Card Contact::forServer(Card card, bool google)
{
    const bool four = card.version == "4.0";
    card.version = "3.0";
    if (card.text("FN").trimmed().isEmpty()) {
        const QString name = shownName(card);
        card.remove("FN");
        card.lines.prepend({"FN:" + Line::escape(name.isEmpty() ? u"?"_s : name)});
    }
    if (!card.line("N"))
        card.lines.insert(1, {"N:;" + Line::escape(card.text("FN")) + ";;;"});
    if (!card.line("UID"))
        card.put("UID", newUid());
    QSet<QByteArray> once;
    for (Line &line : card.lines) {
        const QByteArray name = line.name();
        const auto rename = [&](const QByteArray &to) {
            const QByteArray group = line.group();
            line.raw = (group.isEmpty() ? QByteArray() : group + '.') + to + line.raw.mid((group.isEmpty() ? 0 : group.size() + 1) + name.size());
        };
        if ((name == "FN" || name == "N" || name == "UID" || name == "BDAY") && once.contains(name)) { // 4.0 can have a name in several scripts
            rename("X-VITRO-" + name);
            continue;
        }
        once << name;
        if (name == "BDAY" && dayOf(&line).valid()) {
            const Day day = dayOf(&line);
            const QByteArray had = line.value();
            if (four || (google && !day.year)) {
                Card one{google && !day.year ? "4.0" : "3.0", {}};
                putDay(one, line, day);
                line = had.contains('T') ? line : one.lines.first(); // an hour of birth stays
            }
        }
        if (!four)
            continue;
        if ((name == "PHOTO" || name == "LOGO" || name == "SOUND" || name == "KEY") && line.text().startsWith("data:"_L1, Qt::CaseInsensitive)) {
            const QString text = line.text();
            const qsizetype comma = text.indexOf(u',');
            const QString type = text.mid(5, text.indexOf(QRegularExpression(u"[;,]"_s)) - 5).section(u'/', 1);
            if (comma > 0 && text.left(comma).endsWith(";base64"_L1, Qt::CaseInsensitive)) {
                line.setValue(text.mid(comma + 1).toLatin1());
                line.setParameters("ENCODING", {"b"});
                line.setParameters("TYPE", type.isEmpty() ? QList<QByteArray>() : QList<QByteArray>{type.toUpper().toLatin1()});
            }
        } else if (name == "TEL" && line.text().startsWith("tel:"_L1, Qt::CaseInsensitive)) {
            const QString value = valueOf(line);
            line.setParameters("VALUE", {});
            line.setValue(Line::escape(value));
        } else if (name == "KIND" || name == "MEMBER") {
            rename("X-ADDRESSBOOKSERVER-" + name);
        } else if (name == "ANNIVERSARY") {
            rename("X-ANNIVERSARY");
        }
        if (line.parameter("PREF") == "1") {
            line.setParameters("PREF", {});
            line.setParameters("TYPE", line.parameters("TYPE") << "pref");
        }
    }
    return card;
}

QByteArray Contact::essence(const Card &card)
{
    QByteArrayList out;
    QSet<QByteArray> labelled;
    for (const Line &line : card.lines)
        if (line.name() != "X-ABLABEL" && !line.group().isEmpty())
            labelled << line.group().toLower();
    for (const Line &line : card.lines) {
        const QByteArray name = line.name();
        static const QByteArrayList own{"REV", "PRODID", "VERSION", "X-IMAGEHASH", "X-IMAGETYPE"};
        if (own.contains(name) || (name == "X-ABLABEL" && labelled.contains(line.group().toLower())))
            continue;
        QByteArrayList head;
        for (const QByteArray &type : types(line))
            head << type;
        for (const char *one : {"LANGUAGE", "PREF", "X-SERVICE-TYPE", "X-USER", "ALTID", "X-APPLE-OMIT-YEAR", "LABEL"})
            for (const QByteArray &value : line.parameters(one))
                head << QByteArray(one) + '=' + value;
        std::sort(head.begin(), head.end());
        head.erase(std::unique(head.begin(), head.end()), head.end());
        QByteArrayList value;
        const QByteArrayList parts = line.parts();
        for (const QByteArray &part : parts)
            value << Line::plain(part).trimmed().toUtf8();
        while (!value.isEmpty() && value.last().isEmpty())
            value.removeLast();
        if (!value.isEmpty())
            out << name + '|' + head.join(',') + '|' + labelOf(card, line).toUtf8() + '|' + (line.value().size() > 2000 ? QCryptographicHash::hash(value.join(';').replace(" ", ""), QCryptographicHash::Sha1).toHex() : value.join(';').replace('\n', "\\n"));
    }
    std::sort(out.begin(), out.end());
    return out.join('\n');
}

// ---- Merging

QList<Line> Contact::missing(const Card &in, const Card &from)
{
    QList<Line> out;
    for (const Line &line : from.lines) {
        const QByteArray name = line.name();
        if (ownWays(name) || line.value().trimmed().isEmpty() || (single(name) && in.line(name.constData())))
            continue;
        if (name == "CATEGORIES") {
            QByteArrayList fresh;
            const QStringList there = labelsOf(in);
            const QByteArrayList all = Line::split(line.value(), ',');
            for (const QByteArray &one : all)
                if (const QString label = Line::plain(one).simplified(); !label.isEmpty() && !there.contains(label))
                    fresh << one;
            if (!fresh.isEmpty())
                out << Line{"CATEGORIES:" + fresh.join(',')};
            continue;
        }
        if (std::any_of(in.lines.begin(), in.lines.end(), [&](const Line &one) { return one.name() == name && says(one, line); }))
            continue;
        out << line;
        const QByteArray group = line.group();
        if (!group.isEmpty())
            for (const Line &one : from.lines) // what it is called, and the like
                if (one.name().startsWith("X-AB") && ownWays(one.name()) && one.group() == group && !out.contains(one))
                    out << one;
    }
    return out;
}

QList<Line> Contact::lost(const Card &there, const Card &sent)
{
    const auto count = [](const Card &card, const QByteArray &name) { return std::count_if(card.lines.begin(), card.lines.end(), [&](const Line &one) { return one.name() == name; }); };
    QList<Line> out = missing(there, sent);
    QSet<QByteArray> groups;
    out.removeIf([&](const Line &line) {
        const QByteArray name = line.name();
        if (!Kinds.contains(name) || count(there, name) < count(sent, name))
            return false;
        groups << line.group();
        return true;
    });
    out.removeIf([&](const Line &line) { return line.name().startsWith("X-AB") && ownWays(line.name()) && groups.contains(line.group()); });
    return out;
}

bool Contact::holds(const Card &sent, const Card &there)
{
    if (flat(shownName(sent)) != flat(shownName(there)) || !lost(sent, there).isEmpty())
        return false;
    const QList<Line> left = lost(there, sent);
    return std::none_of(left.begin(), left.end(), [](const Line &line) { return line.name() == "TEL" || line.name() == "EMAIL"; });
}

void Contact::append(Card &to, const QList<Line> &lines)
{
    QHash<QByteArray, QByteArray> groups;
    for (Line line : lines) {
        if (const QByteArray group = line.group(); !group.isEmpty()) {
            if (!groups.contains(group))
                groups.insert(group, to.freeGroup());
            line.setGroup(groups.value(group));
        }
        if (line.name() == "CATEGORIES")
            if (const auto it = std::find_if(to.lines.begin(), to.lines.end(), [](const Line &one) { return one.name() == "CATEGORIES"; }); it != to.lines.end()) {
                it->raw += (it->value().trimmed().isEmpty() ? QByteArray() : QByteArray(",")) + line.value();
                continue;
            }
        to.lines << line;
    }
}

Card Contact::merge(const QList<Card> &given)
{
    QList<Card> cards = given;
    if (std::any_of(cards.begin(), cards.end(), [&](const Card &one) { return one.version != cards.first().version; }))
        for (Card &one : cards)
            one = forServer(one);
    Card out = cards.first();
    for (qsizetype i = 1; i < cards.size(); ++i) {
        const Card &other = cards[i];
        const Card had = out;
        // ---- what a contact has once, and is another here
        const QString name = other.text("FN").simplified().isEmpty() ? composed(other) : other.text("FN").simplified(), mine = shownName(had);
        const bool nameless = had.text("FN").trimmed().isEmpty() && composed(had).isEmpty();
        QStringList nicks = out.text("NICKNAME").split(u',', Qt::SkipEmptyParts);
        const auto nick = [&](const QString &text) {
            const QString is = text.simplified();
            if (is.isEmpty() || flat(is) == flat(mine) || std::any_of(nicks.begin(), nicks.end(), [&](const QString &one) { return flat(one.simplified()) == flat(is); }))
                return;
            nicks << is;
            QByteArrayList all;
            for (const QString &one : std::as_const(nicks))
                all << Line::escape(one.simplified());
            out.set({"NICKNAME:" + all.join(',')});
        };
        if (!nameless) {
            nick(name);
            if (flat(composed(other)) != flat(name))
                nick(composed(other));
        }
        const QStringList other_nicks = other.text("NICKNAME").split(u',', Qt::SkipEmptyParts);
        for (const QString &one : other_nicks)
            nick(one);
        QStringList notes;
        const auto note = [&](const QString &what, const QString &text) {
            if (!text.trimmed().isEmpty())
                notes << what.arg(text.trimmed());
        };
        const auto differs = [&](const char *key) { return had.line(key) && other.line(key) && !had.line(key)->value().trimmed().isEmpty() && !says(*had.line(key), *other.line(key)); };
        if (differs("ORG"))
            note(tr("Company: %1"), other.line("ORG")->fields().join(u", "_s));
        if (differs("TITLE"))
            note(tr("Job: %1"), other.text("TITLE"));
        if (differs("ROLE"))
            note(tr("Role: %1"), other.text("ROLE"));
        if (differs("BDAY") && dayOf(had.line("BDAY")).text() != dayOf(other.line("BDAY")).text())
            note(tr("Birthday: %1"), dayOf(other.line("BDAY")).valid() ? dayOf(other.line("BDAY")).text() : other.text("BDAY"));
        for (const Line &line : other.lines) // the rest of these has no words, so the line itself stays
            if (const QByteArray key = line.name(); single(key) && key != "FN" && key != "N" && key != "BDAY" && key != "ORG" && key != "TITLE" && key != "ROLE" && key != "NOTE" && key != "NICKNAME" && differs(key.constData()) && std::none_of(out.lines.begin(), out.lines.end(), [&](const Line &there) { return there.name() == key && says(there, line); }))
                out.lines << line;
        const QString other_notes = notesOf(other);
        if (!other_notes.isEmpty() && other_notes != notesOf(had))
            notes << other_notes;
        // ---- and all the rest
        QList<Line> fresh = missing(had, other);
        fresh.removeIf([&](const Line &line) { return line.name() == "NOTE" || line.name() == "NICKNAME" || (nameless ? false : line.name() == "FN" || line.name() == "N"); });
        if (nameless) {
            out.remove("FN");
            out.remove("N");
            for (const char *key : {"N", "FN"})
                if (const Line *line = other.line(key); line)
                    out.lines.prepend(*line);
            fresh.removeIf([](const Line &line) { return line.name() == "FN" || line.name() == "N"; });
        }
        append(out, fresh);
        for (const Line &line : other.lines) { // the same address with another label
            if (!Kinds.contains(line.name()) || fresh.contains(line))
                continue;
            const QString label = labelOf(other, line);
            for (qsizetype at = 0; !label.isEmpty() && at < out.lines.size(); ++at) {
                if (out.lines[at].name() != line.name() || !says(out.lines[at], line))
                    continue;
                if (const QString there = labelOf(out, out.lines[at]); there.isEmpty())
                    setKind(out, at, {}, label);
                else if (there != label)
                    notes << line.fields().join(u' ').simplified() + u": "_s + label;
                break;
            }
        }
        for (const QString &one : std::as_const(notes))
            addNote(out, one);
    }
    return out;
}
