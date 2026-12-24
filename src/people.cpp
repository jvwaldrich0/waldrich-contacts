// SPDX-License-Identifier: GPL-3.0-or-later
#include "people.h"
#include "contact.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace
{
QString capital(const QString &text)
{
    return text.isEmpty() ? text : text.left(1).toUpper() + text.mid(1);
}
}

QString dayAndMonth(const QLocale &locale)
{
    const QString format = locale.dateFormat(QLocale::LongFormat);
    static const QRegularExpression day(u"\\bd{1,2}\\b"_s);
    return format.contains(u"'de'"_s) ? u"d 'de' MMMM"_s : format.indexOf(day) < format.indexOf(u"MMMM"_s) ? u"d MMMM"_s : u"MMMM d"_s;
}

People::People(const QLocale &locale, QObject *parent)
    : QAbstractListModel(parent)
    , m_locale(locale)
    , m_order(QLocale().language() == QLocale::C ? QLocale(QLocale::English) : QLocale()) // the C locale would put É after Z
    , m_today(QDate::currentDate())
{
    m_order.setCaseSensitivity(Qt::CaseInsensitive);
    m_order.setNumericMode(true);
}

QHash<int, QByteArray> People::roleNames() const
{
    return {{Id, "person"}, {Name, "name"}, {Note, "note"}, {Photo, "photo"}, {Letter, "letter"}, {Picked, "picked"}, {Phone, "phone"}, {Email, "email"}};
}

QVariant People::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_shown.size())
        return {};
    const One &one = m_shown[index.row()];
    switch (role) {
    case Id: return double(one.id);
    case Name:
    case Qt::DisplayRole: return one.name;
    case Note: return one.note;
    case Photo: return one.photo;
    case Letter: return one.letter;
    case Picked: return m_picked.contains(one.id);
    case Phone: return one.phone;
    case Email: return one.email;
    default: return {};
    }
}

People::One People::read(const QJsonObject &row, QString *sorting) const
{
    const auto text = [&](QLatin1StringView key) { return row.value(key).toString(); };
    One one;
    one.id = row.value("id"_L1).toInteger();
    one.name = text("name"_L1);
    one.photo = text("photo"_L1);
    one.book = text("book"_L1);
    one.birthday = text("birthday"_L1);
    one.phone = row.value("phones"_L1)[0]["value"_L1].toString();
    one.email = row.value("emails"_L1)[0]["value"_L1].toString();
    for (const QString &note : {text("company"_L1), one.phone, one.email})
        if (one.note.isEmpty() && note != one.name)
            one.note = note;
    const QJsonArray labels = row.value("labels"_L1).toArray();
    for (const auto &label : labels)
        one.labels << label.toString();
    // without a name of a person it is under what it is shown as
    const QString first = text("first"_L1), last = text("last"_L1);
    const QString key = (m_byLast ? last + u' ' + first : !first.isEmpty() && one.name.startsWith(first) ? first + u' ' + last : one.name).simplified();
    if (sorting)
        *sorting = key.isEmpty() ? one.name : key;
    const QString letter = Contact::flat(key.isEmpty() ? one.name : key).left(key.size() > 1 && key[0].isHighSurrogate() ? 2 : 1).toUpper();
    one.letter = !letter.isEmpty() && (letter[0].isLetter() || letter[0].isHighSurrogate()) ? letter : u"#"_s;
    return one;
}

void People::take(const QJsonArray &rows, bool byLast, const QDate &today)
{
    m_byLast = byLast;
    m_today = today;
    std::vector<std::pair<QCollatorSortKey, One>> all;
    all.reserve(rows.size());
    m_birthdays = 0;
    QMap<QString, int> labels;
    QSet<qint64> there;
    for (const auto &row : rows) {
        QString key;
        const One one = read(row.toObject(), &key);
        all.emplace_back(m_order.sortKey(key), one);
        there << one.id;
        m_birthdays += !one.birthday.isEmpty();
        for (const QString &label : one.labels)
            ++labels[label];
    }
    std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) {
        if ((a.second.letter == "#"_L1) != (b.second.letter == "#"_L1)) // numbers and signs at the end
            return b.second.letter == "#"_L1;
        return a.first < b.first;
    });
    m_all.clear();
    m_all.reserve(all.size());
    for (auto &[key, one] : all)
        m_all << std::move(one);
    m_labels.clear();
    QStringList names = labels.keys();
    std::sort(names.begin(), names.end(), m_order);
    for (const QString &name : std::as_const(names))
        m_labels << QVariantMap{{u"name"_s, name}, {u"count"_s, labels[name]}};
    if (const auto before = m_picked.size(); m_picked.intersect(there).size() != before)
        Q_EMIT pickedChanged();
    show();
}

void People::find(const QJsonArray *hits)
{
    m_searching = hits;
    m_hits.clear();
    if (hits)
        for (const auto &row : *hits) {
            m_hits << read(row.toObject());
            m_hits.last().letter.clear();
        }
    show();
}

void People::setScope(const QString &scope)
{
    if (scope == m_scope)
        return;
    m_scope = scope;
    m_picked.clear();
    Q_EMIT scopeChanged();
    Q_EMIT pickedChanged();
    show();
}

void People::show()
{
    QList<One> now;
    if (m_searching) {
        now = m_hits;
    } else if (m_scope == "days"_L1) {
        QList<QPair<QDate, One>> all;
        for (One one : std::as_const(m_all)) {
            const Contact::Day day = Contact::Day::read(one.birthday);
            if (!day.valid())
                continue;
            QDate next = day.in(m_today.year());
            if (next < m_today)
                next = day.in(m_today.year() + 1);
            const qint64 left = m_today.daysTo(next);
            QString when = left == 0 ? tr("Today") : left == 1 ? tr("Tomorrow") : m_locale.toString(next, dayAndMonth(m_locale));
            if (day.year && next.year() > day.year)
                when += u"  ·  "_s + tr("%n year(s)", nullptr, next.year() - day.year);
            one.note = when;
            one.letter = capital(m_locale.standaloneMonthName(next.month())) + (next.year() > m_today.year() ? u' ' + QString::number(next.year()) : QString());
            all.append({next, one});
        }
        std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &[date, one] : std::as_const(all))
            now << one;
    } else {
        const QString book = m_scope.startsWith("book:"_L1) ? m_scope.mid(5) : QString(), label = m_scope.startsWith("label:"_L1) ? m_scope.mid(6) : QString();
        for (const One &one : std::as_const(m_all))
            if ((book.isEmpty() || one.book == book) && (label.isEmpty() || one.labels.contains(label)))
                now << one;
    }
    // only what is another one between two that stay, so the list doesn't jump
    qsizetype head = 0, tail = 0;
    const qsizetype least = qMin(now.size(), m_shown.size());
    while (head < least && now[head].id == m_shown[head].id)
        ++head;
    while (tail < least - head && now[now.size() - 1 - tail].id == m_shown[m_shown.size() - 1 - tail].id)
        ++tail;
    qsizetype first = -1, last = -1;
    for (qsizetype i = 0; i < m_shown.size(); ++i) { // what the ones that stay say, before rows come and go
        const qsizetype to = i < head ? i : now.size() - (m_shown.size() - i);
        if ((i < head || i >= m_shown.size() - tail) && !(m_shown[i] == now[to])) {
            m_shown[i] = now[to];
            first = first < 0 ? i : first;
            last = i;
        }
    }
    if (first >= 0)
        Q_EMIT dataChanged(index(int(first)), index(int(last)));
    if (m_shown.size() > head + tail) {
        beginRemoveRows({}, int(head), int(m_shown.size() - tail - 1));
        m_shown.remove(head, m_shown.size() - head - tail);
        endRemoveRows();
    }
    if (now.size() > head + tail) {
        beginInsertRows({}, int(head), int(now.size() - tail - 1));
        m_shown = now;
        endInsertRows();
    }
    m_shown = now;
    Q_EMIT changed();
}

int People::rowOf(double id) const
{
    for (int i = 0; i < m_shown.size(); ++i)
        if (m_shown[i].id == qint64(id))
            return i;
    return -1;
}

QVariantMap People::one(double id) const
{
    for (const One &one : m_all)
        if (one.id == qint64(id))
            return {{u"id"_s, id}, {u"name"_s, one.name}, {u"note"_s, one.note}, {u"photo"_s, one.photo}, {u"book"_s, one.book}};
    return {};
}

QVariantList People::picked() const // in the order of the list
{
    QVariantList out;
    for (const One &one : m_shown)
        if (m_picked.contains(one.id))
            out << double(one.id);
    return out;
}

void People::pick(int row)
{
    if (row < 0 || row >= m_shown.size())
        return;
    if (!m_picked.remove(m_shown[row].id))
        m_picked << m_shown[row].id;
    Q_EMIT dataChanged(index(row), index(row), {Picked});
    Q_EMIT pickedChanged();
}

void People::pickTo(int from, int to)
{
    if (!count())
        return;
    from = qBound(0, from, count() - 1);
    to = qBound(0, to, count() - 1);
    for (int i = qMin(from, to); i <= qMax(from, to); ++i)
        m_picked << m_shown[i].id;
    Q_EMIT dataChanged(index(0), index(count() - 1), {Picked});
    Q_EMIT pickedChanged();
}

void People::pickNone()
{
    if (m_picked.isEmpty())
        return;
    m_picked.clear();
    if (count())
        Q_EMIT dataChanged(index(0), index(count() - 1), {Picked});
    Q_EMIT pickedChanged();
}
