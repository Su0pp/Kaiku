#include "CoverCache.h"

#include "TagReader.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUrl>

namespace {

QString coverDir()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir dir(base + QStringLiteral("/covers"));
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));
    return dir.absolutePath();
}

// Drop exported covers that have not been touched for a month. Runs once per
// process, the first time a cover is exported.
void pruneOldCovers(const QString &dirPath)
{
    static bool done = false;
    if (done)
        return;
    done = true;

    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-30);
    const QFileInfoList files = QDir(dirPath).entryInfoList(QDir::Files);
    for (const QFileInfo &fi : files) {
        if (fi.lastModified() < cutoff)
            QFile::remove(fi.absoluteFilePath());
    }
}

} // namespace

namespace CoverCache {

QString artUrl(const Track &track)
{
    if (!track.hasCover)
        return {};

    const QByteArray data = TagReader::embeddedCover(track.path);
    if (data.isEmpty()) {
        const QString folder = TagReader::folderCover(track.path);
        return folder.isEmpty() ? QString() : QUrl::fromLocalFile(folder).toString();
    }

    const QString dir = coverDir();
    pruneOldCovers(dir);

    const bool isPng = data.startsWith("\x89PNG");
    const QString hash =
        QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex().left(16));
    const QString file = dir + QLatin1Char('/') + hash + (isPng ? QStringLiteral(".png") : QStringLiteral(".jpg"));

    if (!QFile::exists(file)) {
        QFile out(file);
        if (!out.open(QIODevice::WriteOnly))
            return {};
        out.write(data);
    }
    return QUrl::fromLocalFile(file).toString();
}

} // namespace CoverCache
