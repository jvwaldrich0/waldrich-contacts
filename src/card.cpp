// SPDX-License-Identifier: GPL-3.0-or-later
#include "card.h"

#include <QCoreApplication>
#include <QSet>
#include <QStringDecoder>

using namespace Qt::StringLiterals;

namespace
{
constexpr qsizetype LongestLine = 20'000'000; // bytes: a picture can be in it

bool same(const QByteArray &a, const char *b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

QString decoded(const QByteArray &bytes, const QByteArray &charset)
{
    if (charset.isEmpty() || same(charset, "utf-8") || same(charset, "utf8"))
        if (QUtf8StringView(bytes).isValidUtf8())
            return QString::fromUtf8(bytes);
    QStringDecoder from(charset.isEmpty() || charset.toLower().startsWith("utf") ? QByteArray("windows-1252").constData() : charset.constData());
    if (from.isValid())
        if (const QString out = from(bytes); !from.hasError())
            return out;
    return QUtf8StringView(bytes).isValidUtf8() ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
}

QByteArray unquoted(const QByteArray &from) // quoted-printable
{
    QByteArray out;
    out.reserve(from.size());
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (qsizetype i = 0; i < from.size(); ++i) {
        if (from[i] == '=' && i + 2 < from.size() && digit(from[i + 1]) >= 0 && digit(from[i + 2]) >= 0) {
            out += char(digit(from[i + 1]) * 16 + digit(from[i + 2]));
            i += 2;
        } else {
            out += from[i];
        }
    }
    return out;
}

bool isQuotedPrintable(const QByteArray &line) // looks only at what is before the value
{
    const QByteArray head = line.left(line.indexOf(':')).toUpper();
    return head.contains(";ENCODING=QUOTED-PRINTABLE") || head.contains(";QUOTED-PRINTABLE") || head.contains(";ENCODING=\"QUOTED-PRINTABLE\"");
}

bool isBase64(const QByteArray &line)
{
    const QByteArray head = line.left(line.indexOf(':')).toUpper();
    return head.contains(";ENCODING=B") || head.contains(";BASE64") || head.endsWith(";B");
}

QByteArray without(QByteArray text, const char *letters)
{
    text.removeIf([&](char c) { return strchr(letters, c) && c; });
    return text;
}

QByteArray base64Of(QByteArray value) // without what can't be of it
{
    value.removeIf([](char c) { return c <= ' ' || uchar(c) > 126; });
    return value;
}

qsizetype colonOf(const QByteArray &raw)
{
    bool quoted = false;
    qsizetype first = -1;
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] == '"')
            quoted = !quoted;
        else if (raw[i] == ':' && !quoted)
            return i;
        else if (raw[i] == ':' && first < 0)
            first = i;
    }
    return first; // a quote that never ends
}

// One line of 2.1, or with the ways of 2.1, as 3.0 has it.
Line modern(const QByteArray &raw)
{
    const qsizetype colon = colonOf(raw);
    const QByteArrayList head = raw.left(colon).split(';');
    QByteArray value = raw.mid(colon + 1), charset, out = head.first().trimmed();
    bool base64 = false, printable = false;
    for (qsizetype i = 1; i < head.size(); ++i) {
        const QByteArray one = head[i].trimmed();
        const qsizetype eq = one.indexOf('=');
        const QByteArray name = eq < 0 ? QByteArray() : one.left(eq).trimmed().toUpper();
        QByteArray is = without(one.mid(eq + 1).trimmed(), "\"");
        const QByteArray upper = is.toUpper();
        if (is.isEmpty()) {
            continue;
        } else if (name == "CHARSET") {
            charset = is;
        } else if (name == "ENCODING" || (name.isEmpty() && (upper == "QUOTED-PRINTABLE" || upper == "BASE64" || upper == "B" || upper == "7BIT" || upper == "8BIT"))) {
            printable = upper == "QUOTED-PRINTABLE";
            base64 = upper == "BASE64" || upper == "B";
        } else if (name.isEmpty()) {
            out += upper == "URL" || upper == "INLINE" || upper == "CONTENT-ID" || upper == "CID" ? ";VALUE=" + (upper == "URL" ? QByteArray("uri") : is) : ";TYPE=" + is;
        } else if (name == "VALUE" && upper == "URL") {
            out += ";VALUE=uri";
        } else {
            out += ';' + name + '=' + (strpbrk(is.constData(), ":;,") ? '"' + is + '"' : is);
        }
    }
    if (!QUtf8StringView(out).isValidUtf8())
        out = decoded(out, {}).toUtf8();
    Line line{out + ':'};
    if (base64)
        return {out + ";ENCODING=b:" + base64Of(value)};
    if (printable)
        value = unquoted(value);
    const QString text = decoded(value, charset);
    const QByteArray name = line.name();
    static const QSet<QByteArray> fields{"N", "ADR", "ORG"}, words{"FN", "NOTE", "TITLE", "ROLE", "LABEL", "NICKNAME", "MAILER", "SORT-STRING"};
    const auto escaped = [](const QString &one) { // 2.1 knows only \; and its letters stand for themselves
        QString is = one;
        return Line::escape(is.replace(u"\\;"_s, u";"_s).replace(u"\\,"_s, u","_s).replace(u"\\\\"_s, u"\\"_s));
    };
    if (fields.contains(name)) {
        QByteArrayList all;
        const QByteArrayList parts = Line::split(text.toUtf8(), ';');
        for (const QByteArray &part : parts)
            all << escaped(QString::fromUtf8(part));
        return {line.raw + all.join(';')};
    }
    if (words.contains(name))
        return {line.raw + escaped(text)};
    return {line.raw + QString(text).replace(u"\r\n"_s, u"\n"_s).replace(u"\r"_s, u"\n"_s).replace(u"\n"_s, u"\\n"_s).toUtf8()};
}
}

// ---- Lines

qsizetype Line::colon() const
{
    return colonOf(raw);
}

QByteArray Line::group() const
{
    qsizetype end = 0;
    while (end < raw.size() && raw[end] != ':' && raw[end] != ';')
        ++end;
    const QByteArray all = raw.left(end);
    return all.left(qMax<qsizetype>(0, all.lastIndexOf('.')));
}

QByteArray Line::name() const
{
    qsizetype end = 0;
    while (end < raw.size() && raw[end] != ':' && raw[end] != ';')
        ++end;
    const QByteArray all = raw.left(end).toUpper();
    return all.mid(all.lastIndexOf('.') + 1).trimmed();
}

QByteArray Line::value() const
{
    return raw.mid(colon() + 1);
}

void Line::setValue(const QByteArray &value)
{
    raw = raw.left(colon() + 1) + value;
}

void Line::setGroup(const QByteArray &to)
{
    const qsizetype had = group().size();
    raw = (to.isEmpty() ? QByteArray() : to + '.') + raw.mid(had ? had + 1 : 0);
}

QList<QPair<QByteArray, QByteArray>> Line::head() const
{
    QList<QPair<QByteArray, QByteArray>> out;
    const QByteArray all = raw.left(colon());
    bool quoted = false;
    for (qsizetype i = 0, from = -1; i <= all.size(); ++i) {
        if (i < all.size() && all[i] == '"')
            quoted = !quoted;
        if (i < all.size() && (all[i] != ';' || quoted))
            continue;
        if (from >= 0) {
            const QByteArray one = all.mid(from, i - from);
            const qsizetype eq = one.indexOf('=');
            out.emplaceBack(eq < 0 ? QByteArray() : one.left(eq).trimmed(), one.mid(eq + 1).trimmed());
        }
        from = i + 1;
    }
    return out;
}

QList<QByteArray> Line::parameters(const char *name) const
{
    QList<QByteArray> out;
    const auto all = head();
    for (const auto &[key, value] : all) {
        if (!same(key, name) && !(key.isEmpty() && same("TYPE", name))) // some write the types without a name also in 3.0
            continue;
        bool quoted = false;
        const bool types = same("TYPE", name); // "voice,home" are two of them, also in quotes
        QByteArray part;
        for (char c : value + ',') {
            if (c == '"') {
                quoted = !quoted;
            } else if (c == ',' && (!quoted || types)) {
                if (!part.isEmpty())
                    out << std::exchange(part, {});
            } else {
                part += c;
            }
        }
        if (part.size() > 1) // a quote that never ends
            out << part.chopped(1);
    }
    return out;
}

void Line::setParameters(const char *name, const QList<QByteArray> &values)
{
    const QByteArray value = this->value(), before = group();
    QByteArray start = (before.isEmpty() ? QByteArray() : before + '.') + this->name();
    const auto all = head();
    for (const auto &[key, is] : all)
        if (!same(key, name) && !(key.isEmpty() && same("TYPE", name)))
            start += ';' + (key.isEmpty() ? is : key + '=' + is);
    for (const QByteArray &one : values)
        start += ';' + QByteArray(name) + '=' + (strpbrk(one.constData(), ":;, ") ? '"' + without(one, "\"\r\n") + '"' : without(one, "\"\r\n"));
    raw = start + ':' + value;
}

QByteArrayList Line::split(const QByteArray &value, char at)
{
    QByteArrayList out;
    qsizetype from = 0;
    for (qsizetype i = 0; i < value.size(); ++i) {
        if (value[i] == '\\') {
            ++i;
        } else if (value[i] == at) {
            out << value.mid(from, i - from);
            from = i + 1;
        }
    }
    return out << value.mid(from);
}

QByteArrayList Line::parts() const
{
    return split(value(), ';');
}

QStringList Line::fields() const
{
    QStringList out;
    const QByteArrayList all = parts();
    for (const QByteArray &one : all)
        out << plain(one).trimmed();
    return out;
}

QString Line::plain(const QByteArray &from)
{
    QByteArray out;
    out.reserve(from.size());
    for (qsizetype i = 0; i < from.size(); ++i) {
        if (from[i] != '\\' || i + 1 == from.size()) {
            out += from[i];
            continue;
        }
        const char next = from[++i];
        out += next == 'n' || next == 'N' ? '\n' : next;
    }
    return QString::fromUtf8(out);
}

QByteArray Line::escape(const QString &text)
{
    QByteArray out;
    const QByteArray from = QString(text).replace(u"\r\n"_s, u"\n"_s).replace(u'\r', u'\n').toUtf8();
    for (char c : from) {
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (c == '\\' || c == ';' || c == ',')
            out += '\\';
        if (uchar(c) >= 32 || c == '\t')
            out += c;
    }
    return out;
}

// ---- Cards

const Line *Card::line(const char *name) const
{
    for (const Line &one : lines)
        if (one.name() == name)
            return &one;
    return nullptr;
}

QString Card::text(const char *name) const
{
    const Line *one = line(name);
    return one ? one->text() : QString();
}

void Card::remove(const char *name)
{
    lines.removeIf([&](const Line &one) { return one.name() == name; });
}

void Card::set(const Line &what)
{
    const QByteArray name = what.name();
    bool done = false;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (lines[i].name() != name)
            continue;
        if (done)
            lines.removeAt(i--);
        else
            lines[i] = what;
        done = true;
    }
    if (!done)
        lines << what;
}

void Card::put(const char *name, const QString &text)
{
    if (text.isEmpty())
        return remove(name);
    set({QByteArray(name) + ':' + Line::escape(text)});
}

QByteArray Card::freeGroup() const
{
    QSet<QByteArray> used;
    for (const Line &one : lines)
        used << one.group().toLower();
    for (int n = 1;; ++n)
        if (const QByteArray name = "item" + QByteArray::number(n); !used.contains(name))
            return name;
}

QByteArray Card::bytes() const
{
    QByteArray out = "BEGIN:VCARD\r\nVERSION:" + version + "\r\n";
    for (const Line &one : lines) { // folded at 75 bytes, never inside of a letter
        const QByteArray &line = one.raw;
        qsizetype at = 0;
        while (line.size() - at > (at ? 74 : 75)) {
            qsizetype end = at + (at ? 74 : 75);
            while (end > at + 1 && (uchar(line[end]) & 0xC0) == 0x80)
                --end;
            out += line.mid(at, end - at) + "\r\n ";
            at = end;
        }
        out += line.mid(at) + "\r\n";
    }
    return out + "END:VCARD\r\n";
}

Card Card::one(const QByteArray &bytes)
{
    return read(bytes).cards.value(0);
}

Card::Read Card::read(const QByteArray &given)
{
    Read out;
    const auto tr = [](const char *text) { return QCoreApplication::translate("Card", text); };
    if (given.size() > MostBytes) {
        out.problem = tr("The file is too big: at most %1 contacts and %2 MB.").arg(MostCards).arg(MostBytes / 1'000'000);
        return out;
    }
    QByteArray bytes = given;
    if (bytes.startsWith("\xFF\xFE") || bytes.startsWith("\xFE\xFF") || (bytes.size() > 3 && (!bytes[0] != !bytes[1]))) { // UTF-16
        QStringDecoder from(bytes.startsWith("\xFF\xFE") || !bytes[1] ? QStringConverter::Utf16LE : QStringConverter::Utf16BE);
        bytes = QString(from(bytes)).toUtf8();
    }
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    bytes.replace('\0', "");
    if (!bytes.contains('\n')) // of an old Mac
        bytes.replace('\r', '\n');

    QByteArrayList rows; // of the card that is open
    int depth = 0;
    bool seen = false, cut = false;
    const auto close = [&] {
        const QByteArrayList all = std::exchange(rows, {});
        if (all.size() > MostLines * 200) { // of 75 bytes
            ++out.bad;
            return;
        }
        Card card;
        for (const QByteArray &row : all)
            if (row.size() < 100 && row.toUpper().startsWith("VERSION") && card.version.isEmpty())
                card.version = row.mid(row.indexOf(':') + 1).trimmed();
        const bool old = card.version != "3.0" && card.version != "4.0";
        QByteArrayList whole;
        bool longLine = false;
        for (const QByteArray &row : all) {
            QByteArray *last = whole.isEmpty() ? nullptr : &whole.last();
            const bool folded = row.startsWith(' ') || row.startsWith('\t');
            if (last && last->endsWith('=') && isQuotedPrintable(*last)) { // it goes on in the next one
                last->chop(1);
                *last += folded && !old ? row.mid(1) : row;
            } else if (last && folded) {
                *last += isBase64(*last) ? row.trimmed() : old ? row : row.mid(1);
            } else if (!row.trimmed().isEmpty()) {
                whole << row;
            }
            longLine = longLine || (!whole.isEmpty() && whole.last().size() > LongestLine); // last may be gone: the list grew
        }
        QByteArrayList joined;
        for (const QByteArray &row : std::as_const(whole)) {
            if (joined.isEmpty() || row.contains(':'))
                joined << row;
            else // somebody forgot to fold it
                joined.last() += isBase64(joined.last()) ? row.trimmed() : (isQuotedPrintable(joined.last()) ? "=0A" : "\\n") + row;
        }
        whole = joined;
        if (longLine || whole.size() > MostLines) {
            ++out.bad;
            return;
        }
        for (qsizetype i = 0; i < whole.size(); ++i) {
            QByteArray &raw = whole[i];
            raw.replace('\r', "");
            Line line{raw};
            const QByteArray name = line.name();
            if (name == "VERSION" || name.isEmpty())
                continue;
            if (name == "AGENT" && line.value().trimmed().isEmpty()) { // of 2.1: a whole card in the next lines. In 3.0 it is a text
                QByteArray inside;
                int open = 0;
                for (++i; i < whole.size(); ++i) {
                    inside += whole[i] + '\n';
                    const QByteArray is = whole[i].trimmed().toUpper();
                    open += is == "BEGIN:VCARD" ? 1 : is == "END:VCARD" ? -1 : 0;
                    if (open <= 0)
                        break;
                }
                card.lines << Line{"AGENT:" + Line::escape(decoded(inside, {}))};
                continue;
            }
            if (old || isQuotedPrintable(raw) || !line.parameter("CHARSET").isEmpty())
                line = modern(raw);
            else if (isBase64(raw))
                line.setValue(base64Of(line.value()));
            if (!QUtf8StringView(line.raw).isValidUtf8())
                line.raw = decoded(line.raw, {}).toUtf8();
            static const QSet<QByteArray> frame{"BEGIN", "END", "VERSION", {}};
            if (!line.raw.contains(':') || frame.contains(line.name().trimmed()))
                continue;
            card.lines << line;
        }
        card.version = old ? QByteArray("3.0") : card.version;
        if (card)
            out.cards << card;
        else
            ++out.bad;
    };
    for (qsizetype at = 0; at < bytes.size();) {
        qsizetype end = bytes.indexOf('\n', at);
        if (end < 0)
            end = bytes.size();
        qsizetype stop = end;
        while (stop > at && bytes[stop - 1] == '\r')
            --stop;
        const QByteArray row = bytes.mid(at, stop - at);
        at = end + 1;
        const QByteArray word = row.size() < 40 ? row.trimmed().toUpper() : QByteArray();
        if (word == "BEGIN:VCARD") {
            seen = true;
            const bool agent = depth && !rows.isEmpty() && (depth > 1 || Line{rows.last()}.name() == "AGENT");
            if (depth && !agent) { // the one before never ended
                close();
                depth = 0;
            }
            if (depth++)
                rows << row;
        } else if (word == "END:VCARD" && depth) {
            if (--depth)
                rows << row;
            else
                close();
        } else if (depth) {
            rows << row;
        }
        if (out.cards.size() > MostCards) {
            out.cards.clear();
            out.problem = tr("The file is too big: at most %1 contacts and %2 MB.").arg(MostCards).arg(MostBytes / 1'000'000);
            return out;
        }
    }
    cut = depth > 0;
    if (cut) {
        ++out.bad;
        out.problem = tr("The file ends in the middle of a contact.");
    } else if (!seen) {
        out.problem = tr("This isn't a file of contacts.");
    }
    return out;
}
