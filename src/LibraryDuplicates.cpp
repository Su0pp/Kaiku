// Finding duplicate songs, and removing the extra copies (see Library.h).
#include "Library.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace {

bool lossless(const QString &suffix)
{
    static const QSet<QString> formats = {QStringLiteral("flac"), QStringLiteral("wav"), QStringLiteral("ape"),
                                          QStringLiteral("wv"), QStringLiteral("alac"), QStringLiteral("aiff")};
    return formats.contains(suffix.toLower());
}

// higher is better: lossless, then bitrate, a cover, more tags filled in, the larger file
qint64 quality(const Track &t)
{
    qint64 q = lossless(QFileInfo(t.path).suffix()) ? 1'000'000'000'000LL : 0;
    q += qint64(t.bitrate) * 1'000'000LL;
    q += t.hasCover ? 500'000LL : 0;
    q += (!t.album.isEmpty() ? 1 : 0) * 50'000LL + (t.year > 0 ? 1 : 0) * 50'000LL + (t.trackNo > 0 ? 1 : 0) * 50'000LL
         + (!t.genre.isEmpty() ? 1 : 0) * 50'000LL;
    q += t.size / 4096; // a tie-breaker
    return q;
}

} // namespace

QVariantList Library::duplicateGroups() const
{
    // the same grouping as the health list, but kept apart: songs that share a title and an artist
    // form a group of the copies that are close in length to each other
    const QVector<Track> &all = m_model->allTracks();
    QHash<QString, QVector<int>> buckets;
    for (int i = 0; i < all.size(); ++i) {
        const Track &t = all.at(i);
        const QString title = t.title.simplified().toLower();
        if (title.isEmpty())
            continue;
        buckets[title + QLatin1Char('|') + t.artist.simplified().toLower()].append(i);
    }

    QVector<QVector<int>> groups;
    for (const QVector<int> &bucket : std::as_const(buckets)) {
        if (bucket.size() < 2)
            continue;
        // connected copies: each within 3 s of another of the group
        QVector<int> parent(bucket.size());
        for (int i = 0; i < parent.size(); ++i)
            parent[i] = i;
        auto find = [&](int x) {
            while (parent[x] != x)
                x = parent[x] = parent[parent[x]];
            return x;
        };
        for (int a = 0; a < bucket.size(); ++a)
            for (int b = a + 1; b < bucket.size(); ++b)
                if (qAbs(all.at(bucket[a]).durationMs - all.at(bucket[b]).durationMs) <= 3000)
                    parent[find(a)] = find(b);
        QHash<int, QVector<int>> sets;
        for (int i = 0; i < bucket.size(); ++i)
            sets[find(i)].append(bucket[i]);
        for (const QVector<int> &set : std::as_const(sets))
            if (set.size() >= 2)
                groups.append(set);
    }
    std::sort(groups.begin(), groups.end(), [&](const QVector<int> &a, const QVector<int> &b) {
        const Track &x = all.at(a.first());
        const Track &y = all.at(b.first());
        const int c = x.title.simplified().compare(y.title.simplified(), Qt::CaseInsensitive);
        return c != 0 ? c < 0 : x.artist.compare(y.artist, Qt::CaseInsensitive) < 0;
    });

    QVariantList out;
    for (QVector<int> idx : std::as_const(groups)) {
        // best first, so the kept one leads the list
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
            const qint64 qa = quality(all.at(a)), qb = quality(all.at(b));
            return qa != qb ? qa > qb : all.at(a).id < all.at(b).id;
        });
        QVariantList tracks;
        for (int n = 0; n < idx.size(); ++n) {
            const Track &t = all.at(idx.at(n));
            const QFileInfo fi(t.path);
            // the folder as seen from the library folder it is in
            QString root;
            for (const QString &f : m_folders) {
                const QString base = QDir::cleanPath(f);
                if (t.path.startsWith(base + QLatin1Char('/')) && base.size() > root.size())
                    root = base;
            }
            QString folder = fi.absolutePath();
            if (!root.isEmpty())
                folder = QFileInfo(root).fileName() + folder.mid(root.size());
            int plays = 0;
            for (const Database::Play &p : m_plays)
                if (p.trackId == t.id)
                    ++plays;
            tracks << QVariantMap{{QStringLiteral("id"), t.id},
                                  {QStringLiteral("path"), t.path},
                                  {QStringLiteral("folder"), folder},
                                  {QStringLiteral("name"), fi.fileName()},
                                  {QStringLiteral("format"), fi.suffix().toUpper()},
                                  {QStringLiteral("bitrate"), t.bitrate},
                                  {QStringLiteral("size"), t.size},
                                  {QStringLiteral("durationMs"), t.durationMs},
                                  {QStringLiteral("hasCover"), t.hasCover},
                                  {QStringLiteral("favorite"), m_favoriteSet.contains(t.id)},
                                  {QStringLiteral("plays"), plays},
                                  {QStringLiteral("keep"), n == 0}};
        }
        const Track &first = all.at(idx.first());
        out << QVariantMap{{QStringLiteral("title"), first.displayTitle()},
                           {QStringLiteral("artist"), first.displayArtist()},
                           {QStringLiteral("tracks"), tracks}};
    }
    return out;
}

bool Library::toTrash(const Track &t)
{
    // a test (or a trash-less desktop) can point at a folder to move the files to
    const QString trashDir = qEnvironmentVariable("KAIKU_TRASH_DIR");
    if (trashDir.isEmpty())
        return QFile::moveToTrash(t.path);
    QDir().mkpath(trashDir);
    return QFile::rename(t.path, QDir(trashDir).filePath(QStringLiteral("%1-%2").arg(t.id).arg(QFileInfo(t.path).fileName())));
}

QHash<qint64, QString> Library::swapFiles(const QVector<FileSwap> &swaps)
{
    QHash<qint64, QString> failed;
    QList<qint64> done;
    for (const FileSwap &s : swaps) {
        const Track t = m_byId.value(s.id);
        QString why;
        bool placed = false; // only what this put there may be taken away again
        if (m_scanning)
            why = tr("The library is being scanned. Try again when it is done.");
        else if (!t.isValid() || !QFileInfo::exists(t.path))
            why = tr("The song is not there any more");
        else if (QFileInfo::exists(s.target) || !(placed = QFile::rename(s.part, s.target)))
            why = tr("A file with that name already exists");
        else if (!m_db.changePath(t.path, s.target))
            why = tr("The library could not be updated");
        else if (!toTrash(t)) {
            m_db.changePath(s.target, t.path);
            why = tr("Could not move the file to the trash");
        }
        if (why.isEmpty()) {
            done << s.id;
            continue;
        }
        // back to how it was: the old file has not moved
        QFile::remove(placed ? s.target : s.part);
        failed.insert(s.id, why);
    }
    if (!done.isEmpty()) {
        m_watchTimer.stop();
        reload(false);
        bumpCoverRevision(done);
        emit tracksEdited(done);
    }
    return failed;
}

QVariantMap Library::removeDuplicates(const QVariantList &groups)
{
    QVariantMap result{{QStringLiteral("removed"), 0}, {QStringLiteral("failed"), QVariantList()}, {QStringLiteral("error"), QString()}};
    if (m_scanning) {
        result[QStringLiteral("error")] = tr("The library is being scanned. Try again when it is done.");
        return result;
    }

    QVariantList failed;
    QStringList gonePaths;
    int removed = 0;
    for (const QVariant &gv : groups) {
        const QVariantMap g = gv.toMap();
        const qint64 keepId = g.value(QStringLiteral("keep")).toLongLong();
        const Track keep = m_byId.value(keepId);
        if (!keep.isValid() || !QFileInfo::exists(keep.path))
            continue; // never remove the copies when the one to keep is not there
        for (const QVariant &rv : g.value(QStringLiteral("remove")).toList()) {
            const qint64 id = rv.toLongLong();
            const Track t = m_byId.value(id);
            if (!t.isValid() || id == keepId)
                continue;
            auto fail = [&](const QString &why) { failed.append(QVariantMap{{QStringLiteral("path"), t.path}, {QStringLiteral("error"), why}}); };

            if (!toTrash(t)) {
                fail(tr("Could not move the file to the trash"));
                continue;
            }
            m_db.mergeTrack(id, keepId);
            gonePaths << t.path;
            ++removed;
        }
    }
    result[QStringLiteral("removed")] = removed;
    result[QStringLiteral("failed")] = failed;
    if (removed > 0) {
        m_db.removePaths(gonePaths);
        m_watchTimer.stop();
        reload(false);
        reloadFavorites();
        reloadPlaylists();
        reloadInstrumental();
        emit favoritesChanged();
        emit instrumentalChanged();
        emit statsChanged();
        emit playlistsChanged();
    }
    return result;
}
