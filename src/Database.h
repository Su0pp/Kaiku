#pragma once

#include "SyncMerge.h"
#include "Track.h"

#include <QHash>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

struct PlaylistInfo {
    qint64 id = 0;
    QString name;
    int trackCount = 0;
    qint64 durationMs = 0;
    qint64 createdAt = 0;
};

// SQLite storage for the library. One Database object owns one connection, and
// a connection must only be used from the thread that opened it, so the
// scanner opens its own.
class Database
{
public:
    Database() = default;
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool open(const QString &path, const QString &connectionName);
    void close();
    bool isOpen() const;

    bool transaction();
    bool commit();

    // Sorted by album artist, album, disc, track number, title.
    QVector<Track> allTracks() const;
    // path -> (mtime, size) for every indexed file.
    QHash<QString, QPair<qint64, qint64>> knownFiles() const;
    qint64 trackCount() const;

    // Inserts or updates by path. The row id stays stable across updates, so
    // playlists can safely refer to it.
    bool upsert(const Track &track);
    int removePaths(const QStringList &paths);
    // A file was moved or renamed: the row (and so the id, favorites, playlists, plays) stays.
    bool changePath(const QString &from, const QString &to);
    // Everything that hangs on song `from` (playlist places, favorite, plays, instrumental mark) is
    // handed to song `to`, ready for `from` to be removed.
    bool mergeTrack(qint64 from, qint64 to);

    // --- playlists ---------------------------------------------------------
    // Entries are (position, track id); the same track may appear twice. They
    // disappear together with their track (foreign key), and positions are
    // always 0..n-1.
    QVector<PlaylistInfo> playlists() const; // sorted by name
    qint64 createPlaylist(const QString &name); // 0 on failure
    bool renamePlaylist(qint64 id, const QString &name);
    bool deletePlaylist(qint64 id);
    QVector<qint64> playlistTrackIds(qint64 id) const;
    bool appendToPlaylist(qint64 id, const QVector<qint64> &trackIds);
    bool setPlaylistTracks(qint64 id, const QVector<qint64> &trackIds); // replace all

    // --- favorites ---------------------------------------------------------
    // Newest first. A favorite disappears together with its track.
    QVector<qint64> favoriteIds() const;
    QHash<qint64, qint64> favoriteTimes() const; // song id -> when it was hearted (seconds since epoch)
    bool setFavorite(qint64 trackId, bool on);

    // --- instrumental ------------------------------------------------------
    QVector<qint64> instrumentalIds() const;
    bool setInstrumental(qint64 trackId, bool on);

    // --- plays -------------------------------------------------------------
    struct Play {
        qint64 trackId = 0;
        qint64 playedAt = 0; // seconds since epoch
    };
    bool addPlay(qint64 trackId, qint64 playedAt);
    QVector<Play> allPlays() const; // oldest first

    // --- sync ----------------------------------------------------------------
    // A random name for this database file, made when it was created.
    QString storeId() const;
    // All changes of a sync, or none. `made` gets the new playlists by their key.
    bool applySync(const SyncChanges &changes, SyncMerge::Made *made);

    QString lastError() const { return m_lastError; }

private:
    bool createSchema();
    bool exec(const QString &sql);

    QString m_connection;
    mutable QString m_lastError;
};
