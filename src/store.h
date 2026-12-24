// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "contact.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSqlDatabase>
#include <QVariantList>

class QSqlQuery;

struct Folder { // an address book
    QString id, account, name, kind; // local, dav
    QString href; // of dav
    bool readOnly = false, hidden = false;
    QString token, tag; // of the server: what we have seen of it
    QString state; // of the last synchronization: empty, or what is wrong
    QJsonObject doubt; // the server says that most of it is gone, and nobody confirmed that yet
};

struct Account {
    QString id, kind, name, url, user, home; // the password is in the keyring
    bool plain = false; // without encryption, because the person said so
};

struct Item { // a contact
    qint64 id = 0;
    QString folder, uid, href, tag;
    QByteArray card;
    QByteArray base; // what the server had when it was changed here
    bool dirty = false, gone = false; // changed here, or deleted here: the server doesn't know yet
    qint64 rev = 0; // another one with each change
    QString refused; // why the server doesn't take it
    QByteArray theirs; // it was changed there too, and the person has to choose
    QString theirTag;
    QByteArray kept; // lines that the server left out: they are only here, and in `card` too
    bool trying = false; // sent as a new one to a server that gives the names, and no answer came: it can be there already
    qint64 after = 0; // deleted because that one has everything of it: the server learns it after that one arrived
};

struct Before { // to undo
    qint64 id = 0;
    Item item; // item.id 0: there was none
    QByteArray left; // the essence of what it became
};

// The contacts, on the disk: a database, a twin of it, and a copy of each day.
// A change is whole and on the disk when commit() is true; else everything is as it was before begin().
class Store : public QObject
{
    Q_OBJECT

public:
    static constexpr int Copies = 14; // days
    explicit Store(const QString &folder, QObject *parent = nullptr);
    ~Store() override;
    enum Opened { Failed, Fine, FromTwin, FromCopy, Empty }; // Empty: it was damaged and there was nothing to go back to
    Opened open(const QDate &today, qint64 now);
    QString problem() const { return m_problem; }
    QDate copyOf() const { return m_copyOf; } // with FromCopy

    void begin();
    bool commit(); // tells what changed
    void rollback();
    void backup(const QDate &today);
    bool snapshot(const QString &name); // before something big

    QList<Folder> folders() const { return m_small.folders; }
    const Folder *folder(const QString &id) const;
    void save(const Folder &folder);
    void dropFolder(const QString &id); // with everything in it
    QList<Account> accounts() const { return m_small.accounts; }
    const Account *account(const QString &id) const;
    void save(const Account &account);
    void dropAccount(const QString &id);

    Item item(qint64 id) const; // id 0 when there is none
    QList<Item> withUid(const QString &folder, const QString &uid) const; // also the ones that are gone
    QHash<QString, QString> tags(const QString &folder) const; // href to tag
    Item withHref(const QString &folder, const QString &href) const;
    QList<qint64> waiting(const QString &folder) const; // dirty, without those that wait for the person or were refused
    QList<qint64> conflicts() const;
    QList<qint64> refused() const;
    int count(const QString &folder) const;
    int unsent(const QString &account) const;
    qint64 add(Item item); // these compute what the search needs
    void change(Item item);
    void drop(qint64 id);

    struct Row {
        qint64 id = 0;
        QString folder;
        QJsonObject brief;
    };
    QList<Row> rows() const; // of all books, without groups
    QList<Row> search(const QString &words) const; // in books that are shown; numbers in any way to write them
    QList<qint64> all(const QString &folder) const;

    // Pictures that are somewhere else, when the person asked for one
    QByteArray picture(const QByteArray &key) const;
    void savePicture(const QByteArray &key, const QByteArray &bytes);

    struct Undo {
        QString token, kind; // add, change, remove, merge, move, import
        QString title;
        qint64 at = 0;
        int count = 0;
        bool operator==(const Undo &) const = default;
    };
    static constexpr int MostUndos = 60;
    QList<Undo> undos() const { return m_small.undos; } // the last one first
    QList<Before> undone(const QString &token) const;
    void save(const Undo &undo, const QList<Before> &before);
    void dropUndo(QString token);

    QString meta(const QString &key) const { return m_small.meta.value(key); }
    void setMeta(const QString &key, const QString &value);

    struct Notice {
        QString id, kind;
        QJsonObject what;
        qint64 at = 0;
    };
    QList<Notice> notices() const { return m_small.notices; }
    void notice(const QString &kind, const QJsonObject &what, qint64 at); // one of each kind and name
    void dropNotice(QString id); // not a reference: it can be the one of the list that it is taken from

Q_SIGNALS:
    void itemsChanged(const QList<qint64> &ids);
    void changed();

private:
    bool run(const QString &sql, const QVariantList &values = {});
    static bool runOn(QSqlDatabase &db, const QString &sql, const QVariantList &values, QString *problem);
    QSqlQuery ask(const QString &sql, const QVariantList &values = {}) const;
    static bool connect(const QString &path, const QString &name, QString *problem);
    static bool good(const QString &path, const QString &name);
    static void close(const QString &name);
    bool copyTo(const QString &path);
    void readSmall();
    void write(const Item &item);
    void makeTwin();

    QString m_dir, m_file, m_name, m_twin, m_problem;
    QDate m_copyOf;
    int m_depth = 0;
    bool m_failed = false, m_hasTwin = false;
    QList<QPair<QString, QVariantList>> m_done; // of this change, for the twin
    QList<qint64> m_touched;
    struct Small { // what is always in memory
        QList<Folder> folders;
        QList<Account> accounts;
        QList<Notice> notices;
        QHash<QString, QString> meta;
        QList<Undo> undos;
    } m_small, m_before; // before the change that is being made
};
