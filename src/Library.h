#pragma once

#include "Database.h"
#include "LibraryModels.h"
#include "SmartPlaylist.h"
#include "TrackModel.h"

#include <QHash>
#include <QFileSystemWatcher>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

class Scanner;

// Owns the database, the list of library folders and the background scanner,
// and exposes the result to QML as `library`.
class Library : public QObject
{
    Q_OBJECT
    Q_PROPERTY(TrackModel *tracks READ tracks CONSTANT)
    // The Library page: how its songs are ordered (default | title | artist | album | duration | added),
    // and whether it shows a flat list or the folders on disk. Remembered between runs.
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending WRITE setSortDescending NOTIFY sortChanged)
    Q_PROPERTY(QString libraryView READ libraryView WRITE setLibraryView NOTIFY libraryViewChanged)
    // The songs directly inside the folder opened with openFolder(), in the same order.
    Q_PROPERTY(TrackModel *folderTracks READ folderTracks CONSTANT)
    // The songs listened to most recently (a listen counts as described in PlayTracker), newest
    // first, each song once, at most 100.
    Q_PROPERTY(TrackModel *recent READ recent CONSTANT)
    // The Albums, Artists and Playlists pages.
    Q_PROPERTY(AlbumModel *albums READ albums CONSTANT)
    Q_PROPERTY(ArtistModel *artists READ artists CONSTANT)
    Q_PROPERTY(PlaylistModel *playlists READ playlists CONSTANT)
    // The page that is open (an album, an artist or a playlist): its tracks,
    // and for artists also their albums. Filled by openAlbum() & co.
    // Songs marked with the heart, newest first.
    Q_PROPERTY(TrackModel *favorites READ favorites CONSTANT)
    // Changes whenever a favorite is added or removed; bind to it to re-ask isFavorite().
    Q_PROPERTY(int favoritesRevision READ favoritesRevision NOTIFY favoritesChanged)
    // Changes whenever songs are marked or unmarked as instrumental; bind to it to re-ask isInstrumental().
    // Changes whenever the library is reloaded; bind to it to re-ask healthReport().
    Q_PROPERTY(int healthRevision READ healthRevision NOTIFY healthChanged)
    Q_PROPERTY(int instrumentalRevision READ instrumentalRevision NOTIFY instrumentalChanged)
    // The "No local lyrics" health check runs in the background: whether it is running, and how far (0-100).
    Q_PROPERTY(bool lyricsChecking READ lyricsChecking NOTIFY lyricsCheckChanged)
    Q_PROPERTY(int lyricsCheckProgress READ lyricsCheckProgress NOTIFY lyricsCheckChanged)
    Q_PROPERTY(TrackModel *detail READ detail CONSTANT)
    Q_PROPERTY(AlbumModel *artistAlbums READ artistAlbums CONSTANT)
    // Bumped whenever cover art may have changed; QML adds it to cover URLs so
    // its image cache does not keep showing the old picture.
    // Changes whenever a play is counted or the library changed; bind to it to re-ask stats() & co.
    Q_PROPERTY(int statsRevision READ statsRevision NOTIFY statsChanged)
    // Changes whenever a smart playlist is made, edited or deleted.
    Q_PROPERTY(int smartRevision READ smartRevision NOTIFY smartChanged)
    Q_PROPERTY(int coverRevision READ coverRevision NOTIFY coverRevisionChanged)
    Q_PROPERTY(QStringList folders READ folders NOTIFY foldersChanged)
    // Look at the library folders (and the folders inside them) and scan again by itself, a moment
    // after files were added, removed or moved. Changes made inside an existing file are not noticed.
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanDone READ scanDone NOTIFY scanProgressChanged)
    Q_PROPERTY(int scanTotal READ scanTotal NOTIFY scanProgressChanged)
    Q_PROPERTY(QString lastScanSummary READ lastScanSummary NOTIFY lastScanSummaryChanged)

public:
    // dataDir is where library.db lives.
    explicit Library(const QString &dataDir, QObject *parent = nullptr);
    ~Library() override;

    TrackModel *tracks() const { return m_model; }
    TrackModel *folderTracks() const { return m_folderTracks; }
    TrackModel *recent() const { return m_recent; }
    QString sortKey() const { return m_model->sortKey(); }
    bool sortDescending() const { return m_model->sortDescending(); }
    void setSortKey(const QString &key);
    void setSortDescending(bool on);
    QString libraryView() const { return m_libraryView; }
    void setLibraryView(const QString &view);
    AlbumModel *albums() const { return m_albums; }
    ArtistModel *artists() const { return m_artists; }
    PlaylistModel *playlists() const { return m_playlists; }
    TrackModel *detail() const { return m_detail; }
    TrackModel *favorites() const { return m_favorites; }
    int favoritesRevision() const { return m_favoritesRevision; }
    int instrumentalRevision() const { return m_instrumentalRevision; }
    int healthRevision() const { return m_healthRevision; }

    // Library health: what is missing or doubtful in the tags. Categories, in this order, as
    // {key, title, hint, count, severity: "tags"|"info"}; healthInfo(key) adds duration, trackCount.
    Q_INVOKABLE QVariantList healthReport() const;
    Q_INVOKABLE QVariantMap healthInfo(const QString &key) const;
    Q_INVOKABLE void openHealth(const QString &key);
    // Looks (in the background, in all songs) for songs without lyrics of their own: no usable
    // Lyricsfile or .lrc next to them and none in their tags. The result is the "No local lyrics"
    // health list; songs marked as instrumental are left out of it. Does nothing while it runs.
    Q_INVOKABLE void checkLyrics();
    bool lyricsChecking() const { return m_lyricsChecking; }
    int lyricsCheckProgress() const;
    QVector<Track> tracksOfHealth(const QString &key) const;
    // The ids of the songs on a health list (for things that work through it, such as fetching lyrics).
    Q_INVOKABLE QVariantList healthTrackIds(const QString &key) const;
    AlbumModel *artistAlbums() const { return m_artistAlbums; }

    // An invalid Track (id 0) if the id is unknown.
    Track trackById(qint64 id) const { return m_byId.value(id); }
    // The files of these songs (ids from the QML), in the order given; songs that are gone are left out.
    Q_INVOKABLE QStringList pathsForIds(const QVariantList &ids) const;
    QStringList folders() const { return m_folders; }
    // Changes whenever any cover may have changed; read it in a binding to re-ask coverVersion().
    int coverRevision() const { return m_coverRevision; }
    // The "?v=" of a cover URL: changes only when *that* track's cover did (or after a rescan found
    // changed files), so the other covers keep their loaded images when one song is edited.
    Q_INVOKABLE QString coverVersion(qint64 trackId) const;
    int statsRevision() const { return m_statsRevision; }
    bool watching() const { return m_watching; }
    void setWatching(bool on);
    // How many folders are being watched right now.
    int watchedFolderCount() const { return int(m_watcher.directories().size()); }
    bool scanning() const { return m_scanning; }
    int scanDone() const { return m_scanDone; }
    int scanTotal() const { return m_scanTotal; }
    QString lastScanSummary() const { return m_summary; }
    QString dbPath() const { return m_dbPath; }

    // --- folder view (LibraryFolders.cpp) --------------------------------------
    // The folders inside `dir` ("" = the library folders themselves): [{name, path, count}], by name,
    // count = songs in it and below. Songs directly in the folder go to folderTracks().
    Q_INVOKABLE QVariantList folderEntries(const QString &dir) const;
    // recursive: folderTracks() holds every song under `dir`, not only the ones directly in it (the folder tree)
    Q_INVOKABLE void openFolder(const QString &dir, bool recursive = false);
    // From the library folder down to `dir`: [{name, path}].
    Q_INVOKABLE QVariantList folderCrumbs(const QString &dir) const;

    // --- listening statistics (LibraryStats.cpp) ------------------------------
    // Counts one listen of the song (at `playedAt`, seconds since epoch; 0 = now).
    Q_INVOKABLE void recordPlay(qint64 trackId, qint64 playedAt = 0);
    // {songs, albums, artists, durationMs, sizeBytes, totalPlays,
    //  formats: [{name, count}] (most used first),
    //  hours: 24 play counts by local hour of day,
    //  activity: one entry per day of the last 90 days, oldest first:
    //            {dow: 0 = Monday..6, month: 1..12, day, count}}
    Q_INVOKABLE QVariantMap stats() const;
    // Most played first, only what was played at least once; limit <= 0 = all. Every entry is
    // {key, title, subtitle, coverTrackId, plays}; the key is the song id, the album key or the artist name.
    Q_INVOKABLE QVariantList topSongs(int limit = 0) const;
    Q_INVOKABLE QVariantList topAlbums(int limit = 0) const;
    Q_INVOKABLE QVariantList topArtists(int limit = 0) const;

    // Your year in music, from the listens of one calendar year (local time):
    // {year, years: years with listens, newest first,
    //  plays, listeningMs, songs/albums/artists: how many different ones were heard,
    //  discoveries: songs heard for the first time that year,
    //  topSongs/topAlbums/topArtists: up to 5 each, as the lists above (plays of that year only),
    //  topGenre: {name, plays} or {},
    //  months: 12 play counts, topMonth: 0..11 or -1,
    //  hours: 24 play counts,
    //  busiestDay: {date: "yyyy-MM-dd", plays} or {}, activeDays, longestStreak (days in a row with a listen),
    //  firstSong: {title, subtitle, coverTrackId, date, time: "HH:mm"} or {}}
    // year <= 0: the newest year with listens (or this year when there are none).
    // month 1..12: only that month of the year, with days: a play count for each of its days; `months` and `topMonth`
    // still tell about the whole year, discoveries are the songs first heard in that month.
    // day 1..31 (with a month): only that day; `days` still tells about the whole month.
    Q_INVOKABLE QVariantMap yearInReview(int year = 0, int month = 0, int day = 0) const;
    const QVector<Database::Play> &plays() const { return m_plays; }

    // The Home page. All of these are lists of {key|id, title, subtitle, coverTrackId} maps; ask
    // again when statsRevision changes.
    // Albums, the ones whose songs the library saw most recently first.
    Q_INVOKABLE QVariantList recentlyAddedAlbums(int limit = 0) const;
    // Songs you listened to lately (the Recently played list), newest first.
    Q_INVOKABLE QVariantList continueListening(int limit = 0) const;
    // Songs you loved and lost track of: hearted or played three times or more, and not heard (nor hearted)
    // for `days` days. The ones you cared about most come first in the pool; which of the pool is shown
    // changes daily. Cards are {key, index, title, subtitle, coverTrackId}; `index` is the place in the list.
    Q_INVOKABLE QVariantList forgottenFavorites(int limit = 20, int days = 30) const;
    // One album to show off, another one at each start and every few hours, without repeats until all had their turn: {key, title, artist, year, trackCount, coverTrackId},
    // empty when the library has no album with a cover.
    Q_INVOKABLE QVariantMap featuredAlbum() const;
    // The heart of an album: on when every song of it is a favorite; setting it hearts or un-hearts them all.
    // Smart playlists: the built-in ones first, then your own. The cards are {id, name, builtin,
    // trackCount, duration, coverTrackId}; they depend on plays, favorites and the library, so ask again
    // when statsRevision, favoritesRevision or smartRevision change.
    Q_INVOKABLE QVariantList smartPlaylistCards() const;
    // {found, id, name, description, builtin, matchAll, rules, sort, limit, trackCount, duration, coverTrackId}
    Q_INVOKABLE QVariantMap smartInfo(const QString &id) const;
    // Opens it as the detail page.
    // All songs of an audio format, as statsInfo() names them ("M4A"); several with | between them.
    Q_INVOKABLE void openFormat(const QString &key);
    Q_INVOKABLE QVariantMap formatInfo(const QString &key) const;
    QVector<Track> tracksOfFormat(const QString &key) const;

    Q_INVOKABLE void openSmart(const QString &id);
    // Saves your own smart playlist (with an id: replaces it; without: makes a new one). Returns the id,
    // or an empty string when the name is empty or the rules make no sense.
    Q_INVOKABLE QString saveSmartPlaylist(const QVariantMap &definition);
    Q_INVOKABLE bool deleteSmartPlaylist(const QString &id);
    // For the editor: {valid, count} - whether the rules make sense and how many songs they match now.
    Q_INVOKABLE QVariantMap previewSmartPlaylist(const QVariantMap &definition) const;
    int smartRevision() const { return m_smartRevision; }
    QVector<Track> tracksOfSmart(const QString &id) const;
    QVector<Track> selectSmart(const SmartPlaylist &playlist) const;

    Q_INVOKABLE bool isAlbumFavorite(const QString &albumKey) const;
    Q_INVOKABLE void setAlbumFavorite(const QString &albumKey, bool on);

    // --- tag editing ---------------------------------------------------------
    // What the edit dialog shows for these tracks: {count, title, artist, albumArtist,
    // album, genre, year, trackNo, discNo, mbReleaseId, mixed: [field names whose values differ],
    // coverTrackId, hasCover}. A mixed field has an empty value.
    Q_INVOKABLE QVariantMap tagInfo(const QVariantList &trackIds) const;
    // Writes the tags into the files. `edit` holds only the fields to change
    // (title, artist, albumArtist, album, genre: strings; year, trackNo, discNo:
    // numbers or ""), plus coverFile (a file path or file: URL) or removeCover.
    // Returns {written: n, failed: [{path, error}], error: ""}.
    Q_INVOKABLE QVariantMap saveTags(const QVariantList &trackIds, const QVariantMap &edit);
    // Like saveTags, but each song also has edits of its own: items = [{id, edit: {...}}], and `common`
    // (the same fields as `edit`, cover included) goes to every one of them. One reload at the end.
    Q_INVOKABLE QVariantMap saveTagsEach(const QVariantList &items, const QVariantMap &common);
    // Changes to many songs at once. `op` is one of
    //   {kind: "replace", field: title|artist|albumArtist|album|genre, find, replace, matchCase, regex}
    //   {kind: "number", start: 1}                 track numbers 1, 2, 3 ... in the order of trackIds, again for every album
    //   {kind: "tidy", fields: [...], spaces: bool, case: none|title|upper|lower}
    // bulkTagPlan says what would change, without writing: {error, selected, songs, changes: [{id, name,
    // field, old, new}]}; bulkTagApply writes it (the result of saveTagsEach: written, failed, error).
    Q_INVOKABLE QVariantMap bulkTagPlan(const QVariantList &trackIds, const QVariantMap &op) const;
    Q_INVOKABLE QVariantMap bulkTagApply(const QVariantList &trackIds, const QVariantMap &op);

    // --- duplicate songs (LibraryDuplicates.cpp) -------------------------------------
    // The groups of the "Possible duplicates" health list (same title and artist, lengths within 3 s):
    // [{title, artist, tracks: [{id, path, folder, name, format, bitrate, size, durationMs, hasCover,
    //   favorite, plays, keep}]}]. Exactly one copy per group has keep = true: the best one (lossless
    // over lossy, then bitrate, a cover, size).
    Q_INVOKABLE QVariantList duplicateGroups() const;
    // Moves the files to the trash and removes the songs, keeping `keep` in each group:
    // groups = [{keep: id, remove: [id, ...]}]. Favorites, plays, playlist places and the instrumental
    // mark of a removed copy go to the kept one. Returns {removed, failed: [{path, error}], error}.
    // Nothing is deleted for good: when a file cannot be moved to the trash it stays, and so does its song.
    // A converted song takes the place of the old file: `part` becomes `target` (in the same folder, same name, other
    // ending), the old file goes to the trash, and the song keeps its id with everything that hangs on it.
    // Returns what went wrong, per id; those songs are as they were. Not while scanning.
    struct FileSwap { qint64 id = 0; QString part, target; };
    QHash<qint64, QString> swapFiles(const QVector<FileSwap> &swaps);
    static bool toTrash(const Track &t); // (KAIKU_TRASH_DIR: into that folder instead)
    Q_INVOKABLE QVariantMap removeDuplicates(const QVariantList &groups);

    // --- search everything at once (LibrarySearch.cpp) ---------------------------------
    // Songs, albums, artists and playlists that match every word of `query`, best matches (those
    // that start with it) first, at most `limit` of each:
    // {songs: [{id, title, artist, album}], albums: [{key, title, artist, year, coverTrackId}],
    //  artists: [{key, name, trackCount, coverTrackId}], playlists: [{id, name, trackCount}], count}.
    Q_INVOKABLE QVariantMap globalSearch(const QString &query, int limit = 6) const;

    // What `kaiku --ctl play/enqueue "text"` means: kind is "song", "album", "artist", "playlist" or "" (automatic: a
    // playlist, album or artist whose name is exactly the text, else the songs that match). An existing file path
    // means that song. Best matches first; `what` gets a name for the answer ("album Night Drive").
    QVector<Track> resolveRequest(const QString &kind, const QString &text, QString *what = nullptr) const;

    // --- renaming and moving files (LibraryRename.cpp) ----------------------------
    // Names for the files from a pattern such as "%albumartist%/%album%/%track% - %title%" (tokens:
    // artist, albumartist, album, title, track, disc, year, genre). Folders are made inside the
    // library folder the song is in; the extension stays. Returns, for each song in order,
    // {id, from, to (paths relative to the library folder), status: move | same | conflict | error, reason}.
    Q_INVOKABLE QVariantList renamePlan(const QVariantList &trackIds, const QString &pattern) const;
    // Does it: every "move" row of that plan. Songs keep their id (favorites, playlists and plays stay).
    // Returns {moved, failed: [{path, error}], error}. Refuses while a scan is running.
    Q_INVOKABLE QVariantMap renameApply(const QVariantList &trackIds, const QString &pattern);
    // The pattern last used (remembered between runs).
    Q_INVOKABLE QString renamePattern() const;
    Q_INVOKABLE void setRenamePattern(const QString &pattern);

    // Android's folder picker answers with a content:// address for a folder on the shared
    // storage; this is the path of that same folder ("" for anything else).
    static QString pathFromAndroidTreeUrl(const QUrl &url);
    Q_INVOKABLE void addFolder(const QUrl &url);
    Q_INVOKABLE void addFolderPath(const QString &path);
    // Will songs in this folder show up, because it is one of the library folders or inside one? (see HostPath.h)
    Q_INVOKABLE bool coversFolder(const QString &path) const;
    // A path as the user knows it: the real one for a folder that came through the Flatpak's file dialog.
    Q_INVOKABLE QString shownPath(const QString &path) const;
    Q_INVOKABLE void removeFolder(const QString &path);
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void cancelScan();

    // --- detail pages --------------------------------------------------------
    Q_INVOKABLE void openAlbum(const QString &albumKey);
    Q_INVOKABLE void openArtist(const QString &artistKey);
    Q_INVOKABLE void openPlaylist(qint64 playlistId);
    Q_INVOKABLE void closeDetail();
    // Header data for those pages: title/name, artist, year, trackCount,
    // duration, coverTrackId (0 = none), found.
    Q_INVOKABLE QVariantMap albumInfo(const QString &albumKey) const;
    Q_INVOKABLE QVariantMap artistInfo(const QString &artistKey) const;
    Q_INVOKABLE QVariantMap playlistInfo(qint64 playlistId) const;
    // For "go to album / artist" from a track row.
    Q_INVOKABLE QString albumKeyOf(qint64 trackId) const;
    Q_INVOKABLE QString artistKeyOf(qint64 trackId) const;   // the first credited artist
    Q_INVOKABLE QStringList artistsOf(qint64 trackId) const;
    // The artists as shown on the song's row (the track's artists, else the album artist), for clickable names.
    Q_INVOKABLE QStringList shownArtistsOf(qint64 trackId) const; // every credited artist (never the empty name)
    // False for compilations, which have no artist page of their own.
    Q_INVOKABLE bool albumHasSingleArtist(const QString &albumKey) const;

    // --- favorites -----------------------------------------------------------
    // Instrumental songs have no words: lyrics are not looked up for them.
    Q_INVOKABLE bool isInstrumental(qint64 trackId) const { return m_instrumentalSet.contains(trackId); }
    Q_INVOKABLE void setInstrumental(const QVariantList &trackIds, bool on);

    // Playlists as .m3u8 files and a backup file of everything that is yours (LibraryPortable.cpp).
    Q_INVOKABLE QVariantMap exportPlaylist(qint64 playlistId, const QString &file, bool relative) const;
    Q_INVOKABLE QVariantMap importPlaylist(const QString &file);
    Q_INVOKABLE QVariantMap backupWrite(const QString &file) const;
    Q_INVOKABLE QVariantMap backupInspect(const QString &file);  // what a restore would add, nothing changes
    Q_INVOKABLE QVariantMap backupRestore(const QString &file);  // adds what is missing, never removes
    // A file URL for a save dialog to start from: the Music or Documents folder plus a name.
    Q_INVOKABLE QUrl suggestedFile(const QString &where, const QString &name) const;
    Q_INVOKABLE bool allInstrumental(const QVariantList &trackIds) const;
    Q_INVOKABLE bool isFavorite(qint64 trackId) const { return m_favoriteSet.contains(trackId); }
    Q_INVOKABLE void setFavorite(qint64 trackId, bool on);
    Q_INVOKABLE void toggleFavorite(qint64 trackId) { setFavorite(trackId, !isFavorite(trackId)); }

    // --- sync with your other devices (LibrarySync.cpp, SyncService) ----------
    SyncState syncState() const;
    // Takes over what a sync decided, all of it or nothing; `made` gets the ids of new playlists.
    bool applySync(const SyncChanges &changes, SyncMerge::Made *made);
    // A file's path from its library folder on ("Artist/Album/01.flac"), for its place on another device.
    QString pathInLibrary(const QString &path) const;
    // What can be chosen to send there: [{kind: favorites|playlist|smart|album, key, title, subtitle, coverTrackId, count}]
    Q_INVOKABLE QVariantList sendChoices() const;
    // The songs behind some of those ([{kind, key}]), each once.
    Q_INVOKABLE QVariantList sendTracks(const QVariantList &choices) const;
    Q_INVOKABLE double sizeOf(const QVariantList &trackIds) const; // bytes

    // --- playlists -----------------------------------------------------------
    Q_INVOKABLE qint64 createPlaylist(const QString &name); // returns the id, 0 on failure
    Q_INVOKABLE bool renamePlaylist(qint64 playlistId, const QString &name);
    Q_INVOKABLE bool deletePlaylist(qint64 playlistId);
    Q_INVOKABLE void addToPlaylist(qint64 playlistId, const QVariantList &trackIds);
    // Adds everything the model currently shows (an album page, say).
    Q_INVOKABLE void addModelToPlaylist(qint64 playlistId, TrackModel *model);
    // Songs dropped into a playlist: in front of `position` (at the end if it is past the last song).
    Q_INVOKABLE void insertIntoPlaylist(qint64 playlistId, const QVariantList &trackIds, int position);
    Q_INVOKABLE void removeFromPlaylist(qint64 playlistId, int position);
    Q_INVOKABLE void movePlaylistTrack(qint64 playlistId, int from, int to);

signals:
    void watchingChanged();
    void foldersChanged();
    void scanningChanged();
    void scanProgressChanged();
    void lastScanSummaryChanged();
    void scanFinished(int added, int updated, int removed);
    void coverRevisionChanged();
    void statsChanged();
    void sortChanged();
    void libraryViewChanged();
    // Tracks whose tags were edited (their rows are already updated).
    void tracksEdited(const QList<qint64> &ids);
    void playlistsChanged();
    void favoritesChanged();
    void instrumentalChanged();
    void healthChanged();
    void lyricsCheckChanged();
    // The open detail page lost its subject (its playlist was deleted, say).
    void detailGone();
    void smartChanged();
    // Something went wrong that the person should hear about (shown as a toast).
    void problem(const QString &message);

private slots:
    void refreshWatches();
    void onProgress(int done, int total);
    void onFinished(int added, int updated, int removed, bool cancelled);

private:
    enum class DetailKind { None, Album, Artist, Playlist, Smart, Health, Format };

    void reload(bool clearCoverCache = true);
    void bumpCoverRevision(const QList<qint64> &trackIds = {}); // none = every cover
    void reloadPlaylists();
    QString uniquePlaylistName(const QString &wanted) const;
    QVariantMap backupRead(const QString &file, bool apply);
    void reloadFavorites();
    void reloadInstrumental();
    void refreshDetail();
    QVector<Track> tracksOfAlbum(const QString &albumKey) const;
    QVector<Track> tracksOfArtist(const QString &artistKey) const;
    QVector<Track> tracksOfPlaylist(qint64 playlistId) const;
    void saveFolders();
    void loadSmart();
    void saveSmart();
    const SmartPlaylist *findSmart(const QString &id) const;
    QVector<SmartPlaylist> allSmart() const;
    void startScan();

    QVector<Database::Play> m_plays; // every counted listen, oldest first
    int m_statsRevision = 0;
    int m_coverRevision = 0;
    int m_coverEpoch = 0;                 // bumped when all covers may have changed
    QHash<qint64, int> m_coverVersions;   // per track, bumped when its cover was edited
    QString m_dbPath;
    Database m_db;
    TrackModel *m_model;
    AlbumModel *m_albums;
    ArtistModel *m_artists;
    AlbumModel *m_artistAlbums;
    PlaylistModel *m_playlists;
    TrackModel *m_detail;
    TrackModel *m_favorites;
    TrackModel *m_folderTracks;
    TrackModel *m_recent;
    void refreshRecent();
    QString m_folderPath;
    bool m_folderRecursive = false;
    QString m_libraryView = QStringLiteral("list");
    void refreshFolder();
    QSet<qint64> m_favoriteSet;
    QSet<qint64> m_instrumentalSet;
    int m_instrumentalRevision = 0;
    int m_healthRevision = 0;
    QSet<qint64> m_noLyrics;          // result of the last lyrics check
    bool m_lyricsChecked = false;     // a check has finished at least once
    bool m_lyricsChecking = false;
    int m_lyricsTotal = 0;
    std::shared_ptr<QAtomicInt> m_lyricsDone = std::make_shared<QAtomicInt>(0);
    QTimer *m_lyricsTimer = nullptr;
    int m_favoritesRevision = 0;
    QHash<qint64, Track> m_byId;
    DetailKind m_detailKind = DetailKind::None;
    QString m_detailKey;
    qint64 m_detailId = 0;
    QStringList m_folders;
    QString m_dataDir;
    QVector<SmartPlaylist> m_smart;   // your own, in the order they were made
    QVector<SmartPlaylist> m_builtinSmart;
    int m_smartRevision = 0;
    bool m_smartKnown = false; // their file was there, or has been written since

    QThread m_thread;
    Scanner *m_scanner = nullptr;
    bool m_scanning = false;
    bool m_rescanQueued = false;
    bool m_watching = true;
    bool m_watchTriggered = false; // the scan under way was started by a change on disk
    QFileSystemWatcher m_watcher;
    QTimer m_watchTimer;           // waits for the changes to stop coming
    int m_scanDone = 0;
    int m_scanTotal = 0;
    QString m_summary;

    // the featured album of the moment (see featuredAlbum())
    mutable QString m_featuredKey;
    mutable QElapsedTimer m_featuredSince;
};
