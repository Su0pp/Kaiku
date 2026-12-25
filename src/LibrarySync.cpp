#include "Library.h"

#include <QDir>
#include <QFileInfo>
#include <algorithm>

// The library's side of a sync: what it has, and taking over what was decided (see SyncMerge, SyncService).

SyncState Library::syncState() const
{
    SyncState s;
    s.store = m_db.storeId();
    s.songs.reserve(m_byId.size());
    for (const Track &t : m_byId)
        s.songs.append({t.id, t.addedAt, t.path, t.title, t.artist, t.album, t.durationMs});
    std::sort(s.songs.begin(), s.songs.end(), [](const auto &a, const auto &b) { return a.id < b.id; });
    const QVector<qint64> favorites = m_db.favoriteIds(); // newest first
    const QHash<qint64, qint64> times = m_db.favoriteTimes();
    for (auto it = favorites.crbegin(); it != favorites.crend(); ++it)
        if (m_byId.contains(*it))
            s.favorites.append({*it, times.value(*it)});
    for (const Database::Play &p : m_plays)
        if (m_byId.contains(p.trackId))
            s.plays.append({p.trackId, p.playedAt});
    std::sort(s.plays.begin(), s.plays.end(), [](const auto &a, const auto &b) { return a.at != b.at ? a.at < b.at : a.id < b.id; });
    for (const PlaylistInfo &p : m_db.playlists())
        s.lists.append({p.id, p.createdAt, p.name, m_db.playlistTrackIds(p.id)});
    s.more = true;
    s.instrumental = QVector<qint64>(m_instrumentalSet.cbegin(), m_instrumentalSet.cend());
    std::sort(s.instrumental.begin(), s.instrumental.end());
    for (const SmartPlaylist &p : m_smart)
        s.smart.append(p.toJson());
    s.smartKnown = m_smartKnown;
    return s;
}

bool Library::applySync(const SyncChanges &changes, SyncMerge::Made *made)
{
    if (changes.isEmpty())
        return true;
    if (!m_db.applySync(changes, made)) {
        qWarning("Library: cannot take over a sync: %s", qPrintable(m_db.lastError()));
        return false;
    }
    if (!changes.heart.isEmpty() || !changes.unheart.isEmpty())
        reloadFavorites();
    if (!changes.mark.isEmpty() || !changes.unmark.isEmpty()) {
        reloadInstrumental();
        ++m_healthRevision; // "No local lyrics" leaves instrumental songs out
        emit healthChanged();
    }
    if (!changes.smart.isEmpty() || !changes.dropSmart.isEmpty()) {
        // Kept as they are, even with rules this version does not know: a definition left out here would look like
        // one that was deleted here, and be deleted on the other device as well.
        m_smart.removeIf([&](const SmartPlaylist &p) { return changes.dropSmart.contains(p.id); });
        for (const QJsonObject &o : changes.smart) {
            const SmartPlaylist p = SmartPlaylist::fromJson(o);
            if (p.id.isEmpty() || p.name.isEmpty() || p.id.startsWith(QLatin1String("builtin:")))
                continue;
            const auto have = std::find_if(m_smart.begin(), m_smart.end(), [&](const SmartPlaylist &x) { return x.id == p.id; });
            if (have != m_smart.end())
                *have = p;
            else
                m_smart.append(p);
        }
        saveSmart();
        ++m_smartRevision;
        emit smartChanged();
    }
    if (!changes.lists.isEmpty() || !changes.dropLists.isEmpty())
        reloadPlaylists();
    if (!changes.plays.isEmpty()) {
        m_plays = m_db.allPlays();
        refreshRecent();
        ++m_statsRevision;
        emit statsChanged();
    }
    if (m_detailKind == DetailKind::Playlist && changes.dropLists.contains(m_detailId)) {
        closeDetail();
        emit detailGone();
    } else if (m_detailKind == DetailKind::Playlist || m_detailKind == DetailKind::Smart) {
        refreshDetail();
    }
    return true;
}

// ---- sending music (SyncTransfer) -----------------------------------------

QString Library::pathInLibrary(const QString &path) const
{
    QString root;
    for (const QString &f : m_folders) {
        const QString r = QDir::cleanPath(f);
        if (path.startsWith(r + QLatin1Char('/')) && r.size() > root.size())
            root = r;
    }
    return root.isEmpty() ? QFileInfo(path).fileName() : path.mid(root.size() + 1);
}

QVariantList Library::sendChoices() const
{
    QVariantList out;
    const auto add = [&](const char *kind, const QVariant &key, const QString &title, const QString &subtitle, qint64 cover, int count) {
        if (count > 0)
            out.append(QVariantMap{{QStringLiteral("kind"), QLatin1String(kind)}, {QStringLiteral("key"), key}, {QStringLiteral("title"), title},
                                   {QStringLiteral("subtitle"), subtitle}, {QStringLiteral("coverTrackId"), cover}, {QStringLiteral("count"), count}});
    };
    const auto songs = [](qsizetype n) { return n == 1 ? tr("1 song") : tr("%1 songs").arg(n); };
    const auto coverOf = [](const QVector<Track> &tracks) {
        for (const Track &t : tracks)
            if (t.hasCover)
                return t.id;
        return tracks.isEmpty() ? qint64(0) : tracks.first().id;
    };
    const QVector<Track> hearts = m_favorites->allTracks();
    add("favorites", QString(), tr("Favorites"), songs(hearts.size()), coverOf(hearts), int(hearts.size()));
    for (const PlaylistInfo &p : m_db.playlists()) {
        const QVector<Track> tracks = tracksOfPlaylist(p.id);
        add("playlist", QString::number(p.id), p.name, songs(tracks.size()), coverOf(tracks), int(tracks.size()));
    }
    for (const SmartPlaylist &p : m_smart) {
        const QVector<Track> tracks = tracksOfSmart(p.id);
        add("smart", p.id, p.name, songs(tracks.size()), coverOf(tracks), int(tracks.size()));
    }
    // albums, in the library's order (by artist, then album)
    QStringList order;
    QHash<QString, QVector<Track>> albums;
    for (const Track &t : m_model->allTracks()) {
        const QString key = t.albumKey();
        if (!albums.contains(key))
            order.append(key);
        albums[key].append(t);
    }
    for (const QString &key : std::as_const(order)) {
        const QVector<Track> &tracks = albums[key];
        const QString artist = Track::joinNames(tracks.first().artistKey());
        add("album", key, tracks.first().albumTitle(), (artist.isEmpty() ? QString() : artist + QStringLiteral(" · ")) + songs(tracks.size()),
            coverOf(tracks), int(tracks.size()));
    }
    return out;
}

QVariantList Library::sendTracks(const QVariantList &choices) const
{
    QVariantList out;
    QSet<qint64> have;
    const auto add = [&](const QVector<Track> &tracks) {
        for (const Track &t : tracks) {
            if (have.contains(t.id))
                continue;
            have.insert(t.id);
            out.append(t.id);
        }
    };
    for (const QVariant &v : choices) {
        const QVariantMap c = v.toMap();
        const QString kind = c.value(QStringLiteral("kind")).toString(), key = c.value(QStringLiteral("key")).toString();
        if (kind == QLatin1String("favorites"))
            add(m_favorites->allTracks());
        else if (kind == QLatin1String("playlist"))
            add(tracksOfPlaylist(key.toLongLong()));
        else if (kind == QLatin1String("smart"))
            add(tracksOfSmart(key));
        else if (kind == QLatin1String("album"))
            add(tracksOfAlbum(key));
    }
    return out;
}

double Library::sizeOf(const QVariantList &trackIds) const
{
    double sum = 0;
    for (const QVariant &v : trackIds)
        sum += double(m_byId.value(v.toLongLong()).size);
    return sum;
}
