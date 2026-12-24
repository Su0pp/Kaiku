#include "Library.h"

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
