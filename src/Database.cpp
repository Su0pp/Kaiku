#include "Database.h"

#include <QDateTime>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {
constexpr int kSchemaVersion = 10;

// A missing tag is a null QString, which SQLite would store as NULL and then
// trip over the NOT NULL columns. Always bind a real (possibly empty) string.
QString nn(const QString &s)
{
    return s.isNull() ? QString(QLatin1String("")) : s;
}
}

Database::~Database()
{
    close();
}

bool Database::open(const QString &path, const QString &connectionName)
{
    close();

    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(path);
        if (!db.open()) {
            m_lastError = db.lastError().text();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(connectionName);
            return false;
        }
    }
    m_connection = connectionName;

    // WAL lets the UI read while the scanner writes.
    exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    exec(QStringLiteral("PRAGMA busy_timeout=5000"));
    exec(QStringLiteral("PRAGMA foreign_keys=ON")); // per connection, off by default
    return createSchema();
}

void Database::close()
{
    if (m_connection.isEmpty())
        return;
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        if (db.isOpen())
            db.close();
    }
    QSqlDatabase::removeDatabase(m_connection);
    m_connection.clear();
}

bool Database::isOpen() const
{
    return !m_connection.isEmpty() && QSqlDatabase::database(m_connection, false).isOpen();
}

bool Database::exec(const QString &sql)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (!q.exec(sql)) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

bool Database::createSchema()
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.exec(QStringLiteral("PRAGMA user_version"));
    const int version = q.next() ? q.value(0).toInt() : 0;
    q.finish();

    if (version >= kSchemaVersion)
        return true;

    // Each step upgrades from the previous version; a database from an older
    // build walks through all the steps it is missing, in one transaction.
    bool ok = transaction();
    if (version < 1) {
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS tracks ("
            " id INTEGER PRIMARY KEY,"
            " path TEXT NOT NULL UNIQUE,"
            " mtime INTEGER NOT NULL,"
            " size INTEGER NOT NULL,"
            " title TEXT NOT NULL DEFAULT '',"
            " artist TEXT NOT NULL DEFAULT '',"
            " album_artist TEXT NOT NULL DEFAULT '',"
            " album TEXT NOT NULL DEFAULT '',"
            " genre TEXT NOT NULL DEFAULT '',"
            " track_no INTEGER NOT NULL DEFAULT 0,"
            " disc_no INTEGER NOT NULL DEFAULT 0,"
            " year INTEGER NOT NULL DEFAULT 0,"
            " duration_ms INTEGER NOT NULL DEFAULT 0,"
            " bitrate INTEGER NOT NULL DEFAULT 0,"
            " sample_rate INTEGER NOT NULL DEFAULT 0,"
            " has_cover INTEGER NOT NULL DEFAULT 0,"
            " added_at INTEGER NOT NULL DEFAULT 0)"));
        ok = ok && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_tracks_album ON tracks(album)"));
        ok = ok && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_tracks_artist ON tracks(artist)"));
    }
    if (version < 2) {
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS playlists ("
            " id INTEGER PRIMARY KEY,"
            " name TEXT NOT NULL,"
            " created_at INTEGER NOT NULL DEFAULT 0)"));
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS playlist_tracks ("
            " playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,"
            " position INTEGER NOT NULL,"
            " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
            " PRIMARY KEY (playlist_id, position))"));
        ok = ok && exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_playlist_tracks_track ON playlist_tracks(track_id)"));
    }
    if (version < 3) {
        // artist tags with several values used to be read with a space between
        // them; zero the mtimes so the next scan re-reads every file
        ok = ok && exec(QStringLiteral("UPDATE tracks SET mtime = 0"));
    }
    if (version < 4) {
        // years stored as a whole date ("20260509") are now read as the year
        ok = ok && exec(QStringLiteral("UPDATE tracks SET mtime = 0"));
    }
    if (version < 5) {
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS favorites ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " added_at INTEGER NOT NULL DEFAULT 0)"));
    }
    if (version < 6) {
        // one row per listen, kept even when the song is edited; it goes with the song if the file is removed
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS plays ("
            " id INTEGER PRIMARY KEY,"
            " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
            " played_at INTEGER NOT NULL)"));
        ok = ok && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_plays_track ON plays(track_id)"));
        ok = ok && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_plays_time ON plays(played_at)"));
    }
    if (version < 7) {
        // songs marked "instrumental": no lyrics are looked up for them
        ok = ok && exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS instrumental ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE)"));
    }
    if (version < 8) {
        // the MusicBrainz release a file is tagged with; the next scan reads it from every file
        ok = ok && exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN mb_release TEXT NOT NULL DEFAULT ''"));
        ok = ok && exec(QStringLiteral("UPDATE tracks SET mtime = 0"));
    }
    if (version < 9) {
        // the order favorites were added in: added_at is in seconds, and two hearts in the same second used to
        // come out in track-id order (the table's rowid is the track id)
        ok = ok && exec(QStringLiteral("ALTER TABLE favorites ADD COLUMN seq INTEGER NOT NULL DEFAULT 0"));
    }
    if (version < 10) {
        // a name for this database (see SyncMerge)
        ok = ok && exec(QStringLiteral("CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)"));
        ok = ok && exec(QStringLiteral("INSERT OR IGNORE INTO meta (key, value) VALUES ('store', lower(hex(randomblob(16))))"));
    }
    ok = ok && exec(QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion));
    if (ok)
        return commit();

    QSqlDatabase::database(m_connection, false).rollback();
    return false;
}

bool Database::transaction()
{
    return QSqlDatabase::database(m_connection, false).transaction();
}

bool Database::commit()
{
    return QSqlDatabase::database(m_connection, false).commit();
}

QVector<Track> Database::allTracks() const
{
    QVector<Track> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.setForwardOnly(true);
    const bool ok = q.exec(QStringLiteral(
        "SELECT id, path, mtime, size, title, artist, album_artist, album, genre,"
        "       track_no, disc_no, year, duration_ms, bitrate, sample_rate, has_cover, added_at, mb_release"
        " FROM tracks"
        " ORDER BY COALESCE(NULLIF(album_artist, ''), NULLIF(artist, ''), '') COLLATE NOCASE,"
        "          album COLLATE NOCASE, disc_no, track_no, title COLLATE NOCASE"));
    if (!ok) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next()) {
        Track t;
        t.id = q.value(0).toLongLong();
        t.path = q.value(1).toString();
        t.mtime = q.value(2).toLongLong();
        t.size = q.value(3).toLongLong();
        t.title = q.value(4).toString();
        t.artist = q.value(5).toString();
        t.albumArtist = q.value(6).toString();
        t.album = q.value(7).toString();
        t.genre = q.value(8).toString();
        t.trackNo = q.value(9).toInt();
        t.discNo = q.value(10).toInt();
        t.year = q.value(11).toInt();
        t.durationMs = q.value(12).toLongLong();
        t.bitrate = q.value(13).toInt();
        t.sampleRate = q.value(14).toInt();
        t.hasCover = q.value(15).toInt() != 0;
        t.addedAt = q.value(16).toLongLong();
        t.mbReleaseId = q.value(17).toString();
        out.append(std::move(t));
    }
    return out;
}

QHash<QString, QPair<qint64, qint64>> Database::knownFiles() const
{
    QHash<QString, QPair<qint64, qint64>> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT path, mtime, size FROM tracks"))) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.insert(q.value(0).toString(), {q.value(1).toLongLong(), q.value(2).toLongLong()});
    return out;
}

qint64 Database::trackCount() const
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM tracks")) && q.next())
        return q.value(0).toLongLong();
    return 0;
}

bool Database::upsert(const Track &t)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral(
        "INSERT INTO tracks (path, mtime, size, title, artist, album_artist, album, genre,"
        "                    track_no, disc_no, year, duration_ms, bitrate, sample_rate,"
        "                    has_cover, added_at, mb_release)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"
        " ON CONFLICT(path) DO UPDATE SET"
        "   mtime = excluded.mtime, size = excluded.size, title = excluded.title,"
        "   artist = excluded.artist, album_artist = excluded.album_artist,"
        "   album = excluded.album, genre = excluded.genre, track_no = excluded.track_no,"
        "   disc_no = excluded.disc_no, year = excluded.year,"
        "   duration_ms = excluded.duration_ms, bitrate = excluded.bitrate,"
        "   sample_rate = excluded.sample_rate, has_cover = excluded.has_cover,"
        "   mb_release = excluded.mb_release"));
    q.addBindValue(t.path);
    q.addBindValue(t.mtime);
    q.addBindValue(t.size);
    q.addBindValue(nn(t.title));
    q.addBindValue(nn(t.artist));
    q.addBindValue(nn(t.albumArtist));
    q.addBindValue(nn(t.album));
    q.addBindValue(nn(t.genre));
    q.addBindValue(t.trackNo);
    q.addBindValue(t.discNo);
    q.addBindValue(t.year);
    q.addBindValue(t.durationMs);
    q.addBindValue(t.bitrate);
    q.addBindValue(t.sampleRate);
    q.addBindValue(t.hasCover ? 1 : 0);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(nn(t.mbReleaseId));
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

bool Database::changePath(const QString &from, const QString &to)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("UPDATE tracks SET path = ? WHERE path = ?"));
    q.addBindValue(to);
    q.addBindValue(from);
    return q.exec() && q.numRowsAffected() == 1;
}

bool Database::mergeTrack(qint64 from, qint64 to)
{
    if (from == to)
        return false;
    bool ok = transaction();
    auto run = [&](const QString &sql) {
        QSqlQuery q(QSqlDatabase::database(m_connection, false));
        q.prepare(sql);
        q.addBindValue(to);
        q.addBindValue(from);
        return q.exec();
    };
    ok = ok && run(QStringLiteral("UPDATE playlist_tracks SET track_id = ? WHERE track_id = ?"));
    ok = ok && run(QStringLiteral("UPDATE plays SET track_id = ? WHERE track_id = ?"));
    ok = ok && run(QStringLiteral("INSERT OR IGNORE INTO favorites (track_id, added_at, seq) SELECT ?, added_at, seq FROM favorites WHERE track_id = ?"));
    ok = ok && run(QStringLiteral("INSERT OR IGNORE INTO instrumental (track_id) SELECT ? FROM instrumental WHERE track_id = ?"));
    if (ok)
        return commit();
    QSqlDatabase::database(m_connection, false).rollback();
    return false;
}

int Database::removePaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return 0;

    int removed = 0;
    transaction();
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("DELETE FROM tracks WHERE path = ?"));
    for (const QString &p : paths) {
        q.bindValue(0, p);
        if (q.exec())
            removed += q.numRowsAffected();
    }
    commit();
    return removed;
}

// ---------------------------------------------------------------------------
// playlists
// ---------------------------------------------------------------------------

QVector<PlaylistInfo> Database::playlists() const
{
    QVector<PlaylistInfo> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.setForwardOnly(true);
    const bool ok = q.exec(QStringLiteral(
        "SELECT p.id, p.name, COUNT(pt.track_id), COALESCE(SUM(t.duration_ms), 0), p.created_at"
        " FROM playlists p"
        " LEFT JOIN playlist_tracks pt ON pt.playlist_id = p.id"
        " LEFT JOIN tracks t ON t.id = pt.track_id"
        " GROUP BY p.id"
        " ORDER BY p.name COLLATE NOCASE, p.id"));
    if (!ok) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next()) {
        PlaylistInfo p;
        p.id = q.value(0).toLongLong();
        p.name = q.value(1).toString();
        p.trackCount = q.value(2).toInt();
        p.durationMs = q.value(3).toLongLong();
        p.createdAt = q.value(4).toLongLong();
        out.append(p);
    }
    return out;
}

qint64 Database::createPlaylist(const QString &name)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("INSERT INTO playlists (name, created_at) VALUES (?, ?)"));
    q.addBindValue(name);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Database::renamePlaylist(qint64 id, const QString &name)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("UPDATE playlists SET name = ? WHERE id = ?"));
    q.addBindValue(name);
    q.addBindValue(id);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool Database::deletePlaylist(qint64 id)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("DELETE FROM playlists WHERE id = ?")); // entries cascade
    q.addBindValue(id);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return q.numRowsAffected() > 0;
}

QVector<qint64> Database::playlistTrackIds(qint64 id) const
{
    QVector<qint64> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT track_id FROM playlist_tracks WHERE playlist_id = ? ORDER BY position"));
    q.addBindValue(id);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append(q.value(0).toLongLong());
    return out;
}

bool Database::appendToPlaylist(qint64 id, const QVector<qint64> &trackIds)
{
    if (trackIds.isEmpty())
        return true;

    QSqlQuery count(QSqlDatabase::database(m_connection, false));
    count.prepare(QStringLiteral("SELECT COUNT(*) FROM playlist_tracks WHERE playlist_id = ?"));
    count.addBindValue(id);
    if (!count.exec() || !count.next()) {
        m_lastError = count.lastError().text();
        return false;
    }
    int position = count.value(0).toInt();
    count.finish();

    bool ok = transaction();
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("INSERT INTO playlist_tracks (playlist_id, position, track_id) VALUES (?, ?, ?)"));
    for (qint64 trackId : trackIds) {
        q.bindValue(0, id);
        q.bindValue(1, position++);
        q.bindValue(2, trackId);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            ok = false;
            break;
        }
    }
    if (ok)
        return commit();
    QSqlDatabase::database(m_connection, false).rollback();
    return false;
}

bool Database::setPlaylistTracks(qint64 id, const QVector<qint64> &trackIds)
{
    bool ok = transaction();

    QSqlQuery del(QSqlDatabase::database(m_connection, false));
    del.prepare(QStringLiteral("DELETE FROM playlist_tracks WHERE playlist_id = ?"));
    del.addBindValue(id);
    ok = ok && del.exec();

    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("INSERT INTO playlist_tracks (playlist_id, position, track_id) VALUES (?, ?, ?)"));
    int position = 0;
    for (qint64 trackId : trackIds) {
        if (!ok)
            break;
        q.bindValue(0, id);
        q.bindValue(1, position++);
        q.bindValue(2, trackId);
        ok = q.exec();
        if (!ok)
            m_lastError = q.lastError().text();
    }

    if (ok)
        return commit();
    QSqlDatabase::database(m_connection, false).rollback();
    return false;
}

// ---------------------------------------------------------------------------
// favorites
// ---------------------------------------------------------------------------

QVector<qint64> Database::favoriteIds() const
{
    QVector<qint64> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (!q.exec(QStringLiteral("SELECT track_id FROM favorites ORDER BY added_at DESC, seq DESC"))) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append(q.value(0).toLongLong());
    return out;
}

QHash<qint64, qint64> Database::favoriteTimes() const
{
    QHash<qint64, qint64> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (!q.exec(QStringLiteral("SELECT track_id, added_at FROM favorites"))) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.insert(q.value(0).toLongLong(), q.value(1).toLongLong());
    return out;
}

bool Database::setFavorite(qint64 trackId, bool on)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (on) {
        q.prepare(QStringLiteral("INSERT OR IGNORE INTO favorites (track_id, added_at, seq)"
                                 " VALUES (?, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM favorites))"));
        q.addBindValue(trackId);
        q.addBindValue(QDateTime::currentSecsSinceEpoch());
    } else {
        q.prepare(QStringLiteral("DELETE FROM favorites WHERE track_id = ?"));
        q.addBindValue(trackId);
    }
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

QVector<qint64> Database::instrumentalIds() const
{
    QVector<qint64> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (!q.exec(QStringLiteral("SELECT track_id FROM instrumental"))) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append(q.value(0).toLongLong());
    return out;
}

bool Database::setInstrumental(qint64 trackId, bool on)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(on ? QStringLiteral("INSERT OR IGNORE INTO instrumental (track_id) VALUES (?)")
                 : QStringLiteral("DELETE FROM instrumental WHERE track_id = ?"));
    q.addBindValue(trackId);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

bool Database::addPlay(qint64 trackId, qint64 playedAt)
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    q.prepare(QStringLiteral("INSERT INTO plays (track_id, played_at) VALUES (?, ?)"));
    q.addBindValue(trackId);
    q.addBindValue(playedAt);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

QVector<Database::Play> Database::allPlays() const
{
    QVector<Play> out;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (!q.exec(QStringLiteral("SELECT track_id, played_at FROM plays ORDER BY played_at, id"))) {
        m_lastError = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append({q.value(0).toLongLong(), q.value(1).toLongLong()});
    return out;
}

// ---------------------------------------------------------------------------
// sync
// ---------------------------------------------------------------------------

QString Database::storeId() const
{
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    if (q.exec(QStringLiteral("SELECT value FROM meta WHERE key = 'store'")) && q.next())
        return q.value(0).toString();
    return {};
}

bool Database::applySync(const SyncChanges &c, SyncMerge::Made *made)
{
    if (!transaction())
        return false;
    QSqlQuery q(QSqlDatabase::database(m_connection, false));
    bool ok = true;
    const auto run = [&](const QString &sql, const QVariantList &values) {
        if (!ok)
            return;
        q.prepare(sql);
        for (const QVariant &v : values)
            q.addBindValue(v);
        ok = q.exec();
        if (!ok)
            m_lastError = q.lastError().text();
    };
    // (a song that went away in the meantime is passed over: SELECT ... FROM tracks finds nothing)
    for (const SyncState::Stamp &f : c.heart)
        run(QStringLiteral("INSERT OR IGNORE INTO favorites (track_id, added_at, seq)"
                           " SELECT id, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM favorites) FROM tracks WHERE id = ?"), {f.at, f.id});
    for (qint64 id : c.unheart)
        run(QStringLiteral("DELETE FROM favorites WHERE track_id = ?"), {id});
    for (const SyncState::Stamp &p : c.plays)
        run(QStringLiteral("INSERT INTO plays (track_id, played_at) SELECT id, ? FROM tracks WHERE id = ?"), {p.at, p.id});
    for (qint64 id : c.dropLists) {
        run(QStringLiteral("DELETE FROM playlist_tracks WHERE playlist_id = ?"), {id});
        run(QStringLiteral("DELETE FROM playlists WHERE id = ?"), {id});
    }
    for (qint64 id : c.mark)
        run(QStringLiteral("INSERT OR IGNORE INTO instrumental (track_id) SELECT id FROM tracks WHERE id = ?"), {id});
    for (qint64 id : c.unmark)
        run(QStringLiteral("DELETE FROM instrumental WHERE track_id = ?"), {id});
    SyncMerge::Made created;
    for (const SyncChanges::List &l : c.lists) {
        qint64 id = l.id;
        if (id) {
            run(QStringLiteral("UPDATE playlists SET name = ? WHERE id = ?"), {l.name, id});
            run(QStringLiteral("DELETE FROM playlist_tracks WHERE playlist_id = ?"), {id});
        } else {
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            run(QStringLiteral("INSERT INTO playlists (name, created_at) VALUES (?, ?)"), {l.name, now});
            id = q.lastInsertId().toLongLong();
            created.insert(l.key, {id, now});
        }
        int position = 0;
        for (qint64 song : l.songs)
            run(QStringLiteral("INSERT INTO playlist_tracks (playlist_id, position, track_id)"
                               " SELECT p.id, ?, t.id FROM playlists p, tracks t WHERE p.id = ? AND t.id = ?"), {position++, id, song});
    }
    if (ok && commit()) {
        if (made)
            *made = created;
        return true;
    }
    QSqlDatabase::database(m_connection, false).rollback();
    return false;
}
