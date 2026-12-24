// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QCollator>
#include <QDate>
#include <QJsonArray>
#include <QLocale>
#include <QSet>

QString dayAndMonth(const QLocale &locale); // the format: d MMMM, MMMM d, d 'de' MMMM

// The contacts of the list: which ones, and in what order.
class People : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString scope READ scope WRITE setScope NOTIFY scopeChanged) // all, days (birthdays), book:ID, label:NAME
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int all READ all NOTIFY changed) // of every scope
    Q_PROPERTY(QVariantList labels READ labels NOTIFY changed) // [{name, count}]
    Q_PROPERTY(int birthdays READ birthdays NOTIFY changed)
    Q_PROPERTY(QVariantList picked READ picked NOTIFY pickedChanged) // ids, when there is more than one

public:
    enum Role { Id = Qt::UserRole, Name, Note, Photo, Letter, Picked, Phone, Email };
    explicit People(const QLocale &locale, QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_shown.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void take(const QJsonArray &rows, bool byLast, const QDate &today); // of the service
    void find(const QJsonArray *hits); // of a search, in their order; null: no search
    QString scope() const { return m_scope; }
    void setScope(const QString &scope);
    int count() const { return int(m_shown.size()); }
    int all() const { return int(m_all.size()); }
    QVariantList labels() const { return m_labels; }
    int birthdays() const { return m_birthdays; }
    QVariantList picked() const;

    Q_INVOKABLE double idAt(int row) const { return row >= 0 && row < m_shown.size() ? double(m_shown[row].id) : 0; }
    Q_INVOKABLE int rowOf(double id) const;
    Q_INVOKABLE QVariantMap one(double id) const; // {id, name, note, photo, book} of any scope, empty without it
    Q_INVOKABLE void pick(int row); // or not any more
    Q_INVOKABLE void pickTo(int from, int to);
    Q_INVOKABLE void pickNone();

Q_SIGNALS:
    void changed();
    void scopeChanged();
    void pickedChanged();

private:
    struct One {
        qint64 id = 0;
        QString name, note, photo, letter, book, phone, email, birthday;
        QStringList labels;
        bool operator==(const One &other) const { return id == other.id && name == other.name && note == other.note && photo == other.photo && letter == other.letter && phone == other.phone && email == other.email; }
    };
    One read(const QJsonObject &row, QString *key = nullptr) const; // key: what it is sorted by
    void show();
    QLocale m_locale;
    QCollator m_order;
    QList<One> m_all, m_hits, m_shown;
    bool m_searching = false, m_byLast = false;
    QDate m_today;
    QString m_scope = QStringLiteral("all");
    QVariantList m_labels;
    int m_birthdays = 0;
    QSet<qint64> m_picked;
};
