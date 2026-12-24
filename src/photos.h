// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pool.h"

#include <QQuickAsyncImageProvider>

// The pictures of the contacts, as round as they are shown. The bytes come from the service, and only the confined
// helper processes open them. Lives in the thread of the window.
class Photos : public QObject
{
    Q_OBJECT

public:
    using Bytes = std::function<void(const QByteArray &)>;
    using Source = std::function<void(qint64 id, const Bytes &then)>; // who has them
    explicit Photos(const Source &source, QObject *parent = nullptr);
    void round(qint64 id, int side, const std::function<void(const QImage &)> &then);
    void prepare(const QString &path, const std::function<void(const QByteArray &jpeg)> &then); // a file of the person, small enough for every server; empty when it isn't a picture

private:
    void open(const QByteArray &bytes, QSize box, const std::function<void(const QImage &)> &then);
    Source m_source;
    Pool m_pool{2};
};

class PhotoProvider : public QQuickAsyncImageProvider // image://photo/ID/HASH
{
public:
    explicit PhotoProvider(Photos *photos)
        : m_photos(photos)
    {
    }
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &wanted) override;

private:
    Photos *m_photos;
};
