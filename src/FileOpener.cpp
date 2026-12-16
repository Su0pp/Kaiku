#include "FileOpener.h"

#include "CoverProvider.h"
#include "Library.h"
#include "Player.h"
#include "TagReader.h"
#include "TrackModel.h"

#include <QCollator>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QUrl>

#include <algorithm>

FileOpener::FileOpener(Library *library, Player *player, QObject *parent)
    : QObject(parent)
    , m_library(library)
    , m_player(player)
{
}

QVector<Track> FileOpener::tracksFor(const QStringList &pathsOrUrls) const
{
    // the library's songs by path
    QHash<QString, Track> known;
    for (const Track &t : m_library->tracks()->allTracks())
        known.insert(t.path, t);

    const QStringList &extensions = TagReader::supportedExtensions();
    QCollator coll;
    coll.setNumericMode(true);
    coll.setCaseSensitivity(Qt::CaseInsensitive);

    QStringList files;
    for (const QString &given : pathsOrUrls) {
        const QUrl url(given);
        const QString path = QDir::cleanPath(url.isLocalFile() ? url.toLocalFile() : given);
        const QFileInfo info(path);
        if (info.isDir()) {
            QStringList inside;
            QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                it.next();
                if (extensions.contains(it.fileInfo().suffix().toLower()))
                    inside << it.filePath();
            }
            std::sort(inside.begin(), inside.end(), [&](const QString &a, const QString &b) { return coll.compare(a, b) < 0; });
            files += inside;
        } else if (info.isFile() && extensions.contains(info.suffix().toLower())) {
            files << info.absoluteFilePath();
        } else {
            qWarning() << "Kaiku: open: not a song Kaiku can play:" << path << "(exists:" << info.exists() << ", suffix:" << info.suffix() << ")";
        }
    }

    QVector<Track> out;
    for (const QString &file : std::as_const(files)) {
        const auto it = known.constFind(file);
        if (it != known.constEnd()) {
            out.append(it.value());
            continue;
        }
        Track t;
        if (!TagReader::read(file, t)) {
            qWarning() << "Kaiku: open: could not read the tags of" << file;
            continue;
        }
        t.path = file;
        t.id = -qint64(qHash(file) & 0x3fffffff) - 1; // never in the library: its ids are positive
        CoverProvider::addExternal(t);
        out.append(t);
    }
    return out;
}

void FileOpener::openNow(const QStringList &pathsOrUrls)
{
    const QVector<Track> tracks = tracksFor(pathsOrUrls);
    if (!tracks.isEmpty())
        m_player->setQueue(tracks, 0);
    emit opened(int(tracks.size()), false);
}

void FileOpener::addToQueue(const QStringList &pathsOrUrls)
{
    const QVector<Track> tracks = tracksFor(pathsOrUrls);
    const bool idle = !m_player->hasCurrent();
    if (!tracks.isEmpty())
        m_player->enqueue(tracks);
    emit opened(int(tracks.size()), !idle);
}
