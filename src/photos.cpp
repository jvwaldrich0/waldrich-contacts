// SPDX-License-Identifier: GPL-3.0-or-later
#include "photos.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QPointer>
#include <sys/mman.h>
#include <unistd.h>

namespace
{
constexpr int Side = 512; // of a picture that is put in a contact
constexpr qint64 MostFile = 100'000'000;

class Answer : public QQuickImageResponse
{
public:
    QImage image;
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(image); }
    void give(const QImage &is)
    {
        image = is;
        Q_EMIT finished();
    }
};

QImage square(const QImage &from, int side)
{
    const int less = qMin(from.width(), from.height());
    return from.copy((from.width() - less) / 2, (from.height() - less) / 3, less, less).scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation); // a face is above the middle
}
}

Photos::Photos(const Source &source, QObject *parent)
    : QObject(parent)
    , m_source(source)
{
}

void Photos::open(const QByteArray &bytes, QSize box, const std::function<void(const QImage &)> &then)
{
    const int fd = bytes.isEmpty() ? -1 : memfd_create("waldrich-contacts", MFD_CLOEXEC);
    if (fd < 0 || ::write(fd, bytes.constData(), bytes.size()) != bytes.size()) {
        if (fd >= 0)
            close(fd);
        return then({});
    }
    lseek(fd, 0, SEEK_SET);
    m_pool.ask(fd, box, [then](const Decoder::About &, const QImage &image) { then(image); });
}

void Photos::round(qint64 id, int side, const std::function<void(const QImage &)> &then)
{
    side = qBound(16, side, 1024);
    m_source(id, [=, this, self = QPointer(this)](const QByteArray &bytes) {
        if (!self)
            return;
        open(bytes, {side * 3, side * 3}, [=](const QImage &image) { // the short side has to be enough too
            if (image.isNull())
                return then({});
            QImage out(side, side, QImage::Format_ARGB32_Premultiplied);
            out.fill(Qt::transparent);
            QPainter painter(&out);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(square(image, side));
            painter.drawEllipse(0, 0, side, side);
            painter.end();
            then(out);
        });
    });
}

void Photos::prepare(const QString &path, const std::function<void(const QByteArray &)> &then)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || file.size() > MostFile || !file.open(QIODevice::ReadOnly))
        return then({});
    open(file.readAll(), {Side * 3, Side * 3}, [then](const QImage &image) {
        if (image.isNull())
            return then({});
        const int side = qMin(Side, qMin(image.width(), image.height()));
        QImage flat(side, side, QImage::Format_RGB32); // JPEG has no transparency
        flat.fill(Qt::white);
        QPainter(&flat).drawImage(0, 0, square(image, side));
        QByteArray out;
        QBuffer to(&out);
        to.open(QIODevice::WriteOnly);
        flat.save(&to, "JPEG", 88);
        then(out);
    });
}

QQuickImageResponse *PhotoProvider::requestImageResponse(const QString &id, const QSize &wanted)
{
    auto *answer = new Answer; // it stays until it is finished
    QMetaObject::invokeMethod(m_photos, [photos = m_photos, answer = QPointer(answer), id = id.section(u'/', 0, 0).toLongLong(), side = qMax(wanted.width(), wanted.height())] {
        photos->round(id, side > 0 ? side : 96, [answer](const QImage &image) {
            if (answer)
                answer->give(image);
        });
    }, Qt::QueuedConnection);
    return answer;
}
