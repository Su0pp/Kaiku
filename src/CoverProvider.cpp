#include "CoverProvider.h"

#include "TagReader.h"

#include <QBuffer>
#include <QCache>
#include <QFile>
#include <QHash>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QUrlQuery>
#include <QMutexLocker>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QWriteLocker>

#include <algorithm>
#include <atomic>

namespace {

struct Entry {
    QString path;
    QString albumKey;
    bool hasCover = false;
};

QReadWriteLock g_registryLock;
std::atomic<int> g_requests{0};
QHash<qint64, Entry> g_registry;
// songs from outside the library (dropped or opened files): kept apart, setEntries() does not touch them
QHash<qint64, Entry> g_external;

QMutex g_cacheLock;
// Scaled images, keyed by track + size + corner radius.
QCache<QString, QImage> g_cache(48 * 1024); // cost is in KiB -> ~48 MiB

// JPEG can be decoded at 1/2, 1/4 or 1/8 of its size, which is several times quicker and takes a fraction of the memory:
// so ask for the smallest of those that is still half as large again as `side` (the smooth scaling after it does the rest).
QImage readScaled(QIODevice *device, int side)
{
    QImageReader reader(device);
    const QSize size = reader.size();
    if (side > 0 && size.isValid() && reader.format() == "jpeg") {
        int by = 1;
        while (by < 8 && std::min(size.width(), size.height()) / (by * 2) * 2 >= side * 3)
            by *= 2;
        if (by > 1)
            reader.setScaledSize(QSize((size.width() + by - 1) / by, (size.height() + by - 1) / by));
    }
    return reader.read();
}

// side: how large it is going to be shown (0 = as it is)
QImage loadCover(const Entry &e, int side)
{
    QImage img;
    QByteArray data = TagReader::embeddedCover(e.path);
    if (!data.isEmpty()) {
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        img = readScaled(&buffer, side);
    }
    if (img.isNull()) {
        QFile f(TagReader::folderCover(e.path));
        if (!f.fileName().isEmpty() && f.open(QIODevice::ReadOnly))
            img = readScaled(&f, side);
    }
    return img;
}

} // namespace

CoverProvider::CoverProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading)
{
}

void CoverProvider::setEntries(const QVector<Track> &tracks, bool clearCache)
{
    QHash<qint64, Entry> map;
    map.reserve(tracks.size());
    for (const Track &t : tracks)
        map.insert(t.id, Entry{t.path, t.coverKey(), t.hasCover});

    {
        QWriteLocker lock(&g_registryLock);
        g_registry = std::move(map);
    }
    // Tags or art may have changed on disk: forget the decoded images.
    if (clearCache) {
        QMutexLocker cacheLock(&g_cacheLock);
        g_cache.clear();
    }
}

void CoverProvider::addExternal(const Track &track)
{
    QWriteLocker lock(&g_registryLock);
    g_external.insert(track.id, Entry{track.path, track.coverKey(), track.hasCover});
}

void CoverProvider::invalidate(const QList<qint64> &trackIds)
{
    QMutexLocker cacheLock(&g_cacheLock);
    const QList<QString> keys = g_cache.keys();
    for (qint64 id : trackIds) {
        const QString prefix = QStringLiteral("#%1@").arg(id); // see Track::coverKey()
        for (const QString &k : keys)
            if (k.startsWith(prefix))
                g_cache.remove(k);
    }
}

// Centre-crops to a square, scales to `side` (if > 0) and rounds the corners.
// `fraction` is the corner radius relative to the side length (0.5 = circle).
// Doing this here keeps the QML free of masks and effects, which would need
// a newer Qt or an extra module.
static QImage roundedSquare(const QImage &src, int side, double fraction)
{
    const int edge = std::min(src.width(), src.height());
    QImage square = src.copy((src.width() - edge) / 2, (src.height() - edge) / 2, edge, edge);
    if (side > 0 && side != edge)
        square = square.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    QImage out(square.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const double r = fraction * square.width();
    QPainterPath clip;
    clip.addRoundedRect(QRectF(QPointF(0, 0), QSizeF(square.size())), r, r);
    p.setClipPath(clip);
    p.drawImage(0, 0, square);
    return out;
}

// A heavily blurred, small copy of the cover for backgrounds: shrink first (so
// the blur is cheap and wide), then three box blur passes (close to a gaussian).
static QImage blurred(const QImage &src)
{
    QImage img = src.scaled(96, 96, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = img.width(), h = img.height(), r = 7;
    QVector<QRgb> tmp(w * h);
    auto pass = [&](bool horizontal) {
        const int lines = horizontal ? h : w, len = horizontal ? w : h;
        for (int l = 0; l < lines; ++l) {
            for (int i = 0; i < len; ++i) {
                int a = 0, rr = 0, g = 0, b = 0, cnt = 0;
                for (int k = -r; k <= r; ++k) {
                    const int j = std::clamp(i + k, 0, len - 1);
                    const QRgb c = horizontal ? reinterpret_cast<const QRgb *>(img.constScanLine(l))[j]
                                              : reinterpret_cast<const QRgb *>(img.constScanLine(j))[l];
                    a += qAlpha(c); rr += qRed(c); g += qGreen(c); b += qBlue(c); ++cnt;
                }
                const QRgb o = qRgba(rr / cnt, g / cnt, b / cnt, a / cnt);
                if (horizontal) tmp[l * w + i] = o; else tmp[i * w + l] = o;
            }
        }
        for (int y = 0; y < h; ++y)
            std::copy(tmp.constData() + y * w, tmp.constData() + (y + 1) * w, reinterpret_cast<QRgb *>(img.scanLine(y)));
    };
    for (int n = 0; n < 3; ++n) {
        pass(true);
        pass(false);
    }
    return img;
}

// Lets the left part of a square picture fade out (for a cover that melts into a backdrop on its left).
static QImage fadedLeft(QImage img, double part)
{
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int n = int(img.width() * part);
    for (int y = 0; y < img.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < n; ++x) {
            const double t = double(x) / n;
            const int a = int(255 * t * t * (3 - 2 * t) + 0.5);
            const QRgb c = line[x];
            line[x] = qRgba(qRed(c) * a / 255, qGreen(c) * a / 255, qBlue(c) * a / 255, qAlpha(c) * a / 255);
        }
    }
    return img;
}

int CoverProvider::requestCount()
{
    return g_requests.load();
}

QImage CoverProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    ++g_requests;
    // "<trackId>" or "<trackId>?r=<corner radius as a fraction of the side>"
    const QString idPart = id.section(QLatin1Char('?'), 0, 0);
    const QUrlQuery query(id.section(QLatin1Char('?'), 1));
    const double round = std::clamp(query.queryItemValue(QStringLiteral("r")).toDouble(), 0.0, 0.5);
    // "sq=1": the square middle of the cover, as everywhere else (wide pictures often have plain bars at the sides);
    // "fade=0.6": the left 60% fades in from nothing
    const bool squareOnly = query.queryItemValue(QStringLiteral("sq")) == QLatin1String("1");
    const double fade = std::clamp(query.queryItemValue(QStringLiteral("fade")).toDouble(), 0.0, 1.0);
    const bool blur = query.queryItemValue(QStringLiteral("blur")) == QLatin1String("1");

    // "file-<path as hex>-<version>": a picture by itself (an artist's, see ArtistPictures)
    const bool isFile = idPart.startsWith(QLatin1String("file-"));
    bool ok = false;
    const qint64 trackId = idPart.toLongLong(&ok);
    if (!ok && !isFile)
        return {};

    Entry entry;
    if (isFile) {
        entry.path = QString::fromUtf8(QByteArray::fromHex(idPart.section(QLatin1Char('-'), 1, 1).toLatin1()));
        entry.albumKey = idPart;
    } else {
        QReadLocker lock(&g_registryLock);
        const Entry *found = nullptr;
        if (const auto it = g_registry.constFind(trackId); it != g_registry.constEnd())
            found = &*it;
        else if (const auto ext = g_external.constFind(trackId); ext != g_external.constEnd())
            found = &*ext;
        if (!found || !found->hasCover)
            return {};
        entry = *found;
    }

    const QString key = QStringLiteral("%1@%2x%3r%4%5%6f%7")
                            .arg(entry.albumKey)
                            .arg(requestedSize.width())
                            .arg(requestedSize.height())
                            .arg(round)
                            .arg(blur ? QStringLiteral("b") : QString())
                            .arg(squareOnly ? QStringLiteral("s") : QString())
                            .arg(fade);
    {
        QMutexLocker lock(&g_cacheLock);
        if (QImage *cached = g_cache.object(key)) {
            if (size)
                *size = cached->size();
            return *cached;
        }
    }

    QImage img;
    if (isFile) {
        QImageReader reader(entry.path);
        reader.setAutoTransform(true);
        img = reader.read();
        // the square out of a portrait: nearer the top, where the face is
        if (img.height() > img.width())
            img = img.copy(0, int((img.height() - img.width()) * 0.2), img.width(), img.width());
    } else {
        // (wide pictures are cut to a square: the shorter side is what counts)
        img = loadCover(entry, blur ? 96 : requestedSize.isValid() ? std::max(requestedSize.width(), requestedSize.height()) : 0);
    }
    if (img.isNull())
        return {};

    if (squareOnly && img.width() != img.height()) {
        const int edge = std::min(img.width(), img.height());
        img = img.copy((img.width() - edge) / 2, (img.height() - edge) / 2, edge, edge);
    }
    if (blur) {
        img = blurred(img);
    } else if (round > 0.0) {
        img = roundedSquare(img, requestedSize.isValid() ? std::min(requestedSize.width(), requestedSize.height()) : 0,
                            round);
    } else if (requestedSize.isValid()
               && (img.width() > requestedSize.width() || img.height() > requestedSize.height())) {
        img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (fade > 0.0)
        img = fadedLeft(img, fade);

    {
        QMutexLocker lock(&g_cacheLock);
        g_cache.insert(key, new QImage(img), int(img.sizeInBytes() / 1024) + 1);
    }

    if (size)
        *size = img.size();
    return img;
}
