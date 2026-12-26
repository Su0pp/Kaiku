#include "Library.h"
#include "HostPath.h"

#include "CoverProvider.h"
#include "Scanner.h"
#include "TagReader.h"
#include "TagWriter.h"

#include <QDir>
#include <QDirIterator>
#include <QSet>
#include <QSettings>

#include <algorithm>

Library::Library(const QString &dataDir, QObject *parent)
    : QObject(parent)
    , m_model(new TrackModel(this))
    , m_albums(new AlbumModel(this))
    , m_artists(new ArtistModel(this))
    , m_artistAlbums(new AlbumModel(this))
    , m_playlists(new PlaylistModel(this))
    , m_detail(new TrackModel(this))
    , m_favorites(new TrackModel(this))
    , m_folderTracks(new TrackModel(this))
    , m_recent(new TrackModel(this))
{
    QDir().mkpath(dataDir);
    m_dataDir = dataDir;
    m_builtinSmart = SmartPlaylist::builtins();
    loadSmart();
    m_dbPath = QDir(dataDir).filePath(QStringLiteral("library.db"));

    if (!m_db.open(m_dbPath, QStringLiteral("kaiku-main-%1").arg(quintptr(this), 0, 16)))
        qWarning("Library: cannot open database %s: %s", qPrintable(m_dbPath), qPrintable(m_db.lastError()));

    QSettings settings;
    m_folders = settings.value(QStringLiteral("library/folders")).toStringList();
    {
        const QString key = settings.value(QStringLiteral("library/sortKey"), QStringLiteral("default")).toString();
        const bool desc = settings.value(QStringLiteral("library/sortDescending"), false).toBool();
        static const QStringList keys = {"default", "title", "artist", "album", "duration", "added"};
        const QString k = keys.contains(key) ? key : QStringLiteral("default");
        m_model->setSort(k, desc);
        m_folderTracks->setSort(k, desc);
        const QString view = settings.value(QStringLiteral("library/view")).toString();
        m_libraryView = view == QLatin1String("folders") ? view : QStringLiteral("list");
    }

    m_albums->setKind(settings.value(QStringLiteral("library/albumKind")).toString());
    connect(m_albums, &AlbumModel::kindChanged, this, [this] { QSettings().setValue(QStringLiteral("library/albumKind"), m_albums->kind()); });

    qRegisterMetaType<QStringList>("QStringList");
    m_scanner = new Scanner(m_dbPath);
    m_scanner->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_scanner, &QObject::deleteLater);
    connect(m_scanner, &Scanner::progress, this, &Library::onProgress);
    connect(m_scanner, &Scanner::finished, this, &Library::onFinished);
    m_thread.start();

    // files appearing or disappearing: scan again once things have been quiet for a moment
    m_watchTimer.setSingleShot(true);
    m_watchTimer.setInterval(qEnvironmentVariableIntValue("KAIKU_WATCH_DELAY_MS") > 0 ? qEnvironmentVariableIntValue("KAIKU_WATCH_DELAY_MS") : 2500);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (m_watching)
            m_watchTimer.start();
    });
    connect(&m_watchTimer, &QTimer::timeout, this, [this] {
        if (!m_watching || m_folders.isEmpty())
            return;
        m_watchTriggered = true;
        rescan();
    });

    reload();
    refreshWatches();
}

Library::~Library()
{
    if (m_scanner)
        m_scanner->cancel();
    m_thread.quit();
    m_thread.wait();
}

void Library::reload(bool clearCoverCache)
{
    QVector<Track> tracks = m_db.allTracks();

    m_byId.clear();
    m_byId.reserve(tracks.size());
    for (const Track &t : std::as_const(tracks))
        m_byId.insert(t.id, t);

    CoverProvider::setEntries(tracks, clearCoverCache);
    m_albums->setAlbums(buildAlbums(tracks));
    m_artists->setArtists(buildArtists(tracks));
    m_model->setTracks(std::move(tracks));

    reloadPlaylists();
    reloadFavorites();
    reloadInstrumental();
    refreshDetail();
    refreshFolder();
    ++m_healthRevision;
    emit healthChanged();

    m_plays = m_db.allPlays();
    refreshRecent();
    ++m_statsRevision;
    emit statsChanged();
}

void Library::setSortKey(const QString &key)
{
    static const QStringList keys = {"default", "title", "artist", "album", "duration", "added"};
    if (!keys.contains(key) || key == sortKey())
        return;
    m_model->setSort(key, sortDescending());
    m_folderTracks->setSort(key, sortDescending());
    QSettings().setValue(QStringLiteral("library/sortKey"), key);
    emit sortChanged();
}

void Library::setSortDescending(bool on)
{
    if (on == sortDescending())
        return;
    m_model->setSort(sortKey(), on);
    m_folderTracks->setSort(sortKey(), on);
    QSettings().setValue(QStringLiteral("library/sortDescending"), on);
    emit sortChanged();
}

void Library::setLibraryView(const QString &view)
{
    const QString v = view == QLatin1String("folders") ? view : QStringLiteral("list");
    if (v == m_libraryView)
        return;
    m_libraryView = v;
    QSettings().setValue(QStringLiteral("library/view"), v);
    emit libraryViewChanged();
}

void Library::reloadFavorites()
{
    QVector<Track> out;
    m_favoriteSet.clear();
    for (qint64 id : m_db.favoriteIds()) {
        const Track t = m_byId.value(id);
        if (t.isValid()) {
            out.append(t);
            m_favoriteSet.insert(id);
        }
    }
    m_favorites->setTracks(out);
    ++m_favoritesRevision;
    emit favoritesChanged();
}

void Library::reloadInstrumental()
{
    QSet<qint64> now;
    for (qint64 id : m_db.instrumentalIds())
        if (m_byId.contains(id))
            now.insert(id);
    if (now == m_instrumentalSet)
        return;
    m_instrumentalSet = now;
    ++m_instrumentalRevision;
    emit instrumentalChanged();
}

bool Library::allInstrumental(const QVariantList &trackIds) const
{
    if (trackIds.isEmpty())
        return false;
    for (const QVariant &v : trackIds)
        if (!m_instrumentalSet.contains(v.toLongLong()))
            return false;
    return true;
}

void Library::setInstrumental(const QVariantList &trackIds, bool on)
{
    bool changed = false;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (!m_byId.contains(id) || m_instrumentalSet.contains(id) == on)
            continue;
        if (m_db.setInstrumental(id, on)) {
            if (on)
                m_instrumentalSet.insert(id);
            else
                m_instrumentalSet.remove(id);
            changed = true;
        }
    }
    if (changed) {
        ++m_instrumentalRevision;
        emit instrumentalChanged();
        ++m_healthRevision; // "No local lyrics" leaves instrumental songs out
        emit healthChanged();
        if (m_detailKind == DetailKind::Health && m_detailKey == QLatin1String("no-lyrics"))
            refreshDetail();
    }
}

void Library::setFavorite(qint64 trackId, bool on)
{
    if (!m_byId.contains(trackId) || isFavorite(trackId) == on)
        return;
    if (m_db.setFavorite(trackId, on)) {
        reloadFavorites();
        if (m_detailKind == DetailKind::Smart)
            refreshDetail(); // a heart can move a song in or out
    }
}

void Library::bumpCoverRevision(const QList<qint64> &trackIds)
{
    if (trackIds.isEmpty()) {
        ++m_coverEpoch;
    } else {
        for (qint64 id : trackIds)
            ++m_coverVersions[id];
        CoverProvider::invalidate(trackIds);
    }
    ++m_coverRevision;
    emit coverRevisionChanged();
}

QString Library::coverVersion(qint64 trackId) const
{
    return QString::number(m_coverEpoch) + QLatin1Char('.') + QString::number(m_coverVersions.value(trackId, 0));
}

void Library::reloadPlaylists()
{
    QVector<PlaylistEntry> entries;
    const QVector<PlaylistInfo> infos = m_db.playlists();
    entries.reserve(infos.size());
    for (const PlaylistInfo &info : infos) {
        PlaylistEntry e;
        e.info = info;
        for (qint64 id : m_db.playlistTrackIds(info.id)) {
            const Track t = m_byId.value(id);
            if (t.isValid() && t.hasCover) {
                e.coverTrackId = t.id;
                break;
            }
        }
        e.searchKey = TrackModel::normalize(info.name);
        entries.append(e);
    }
    m_playlists->setEntries(std::move(entries));
    emit playlistsChanged();
}

// ---------------------------------------------------------------------------
// detail pages
// ---------------------------------------------------------------------------

namespace {

bool trackOrder(const Track &a, const Track &b)
{
    if (a.discNo != b.discNo)
        return a.discNo < b.discNo;
    if (a.trackNo != b.trackNo)
        return a.trackNo < b.trackNo;
    if (const int c = a.displayTitle().compare(b.displayTitle(), Qt::CaseInsensitive))
        return c < 0;
    return a.path < b.path;
}

} // namespace

QVector<Track> Library::tracksOfAlbum(const QString &albumKey) const
{
    QVector<Track> out;
    for (const Track &t : m_model->allTracks()) {
        if (t.albumKey() == albumKey)
            out.append(t);
    }
    std::sort(out.begin(), out.end(), trackOrder);
    return out;
}

QVector<Track> Library::tracksOfArtist(const QString &artistKey) const
{
    QVector<Track> out;
    for (const Track &t : m_model->allTracks()) {
        if (t.artistNames().contains(artistKey))
            out.append(t);
    }
    std::sort(out.begin(), out.end(), [](const Track &a, const Track &b) {
        if (const int c = a.albumTitle().compare(b.albumTitle(), Qt::CaseInsensitive))
            return c < 0;
        if (a.albumKey() != b.albumKey())
            return a.albumKey() < b.albumKey();
        return trackOrder(a, b);
    });
    return out;
}

QVector<Track> Library::tracksOfPlaylist(qint64 playlistId) const
{
    QVector<Track> out;
    for (qint64 id : m_db.playlistTrackIds(playlistId)) {
        const Track t = m_byId.value(id);
        if (t.isValid())
            out.append(t);
    }
    return out;
}

void Library::refreshDetail()
{
    switch (m_detailKind) {
    case DetailKind::None:
        return;
    case DetailKind::Album: {
        const QVector<Track> tracks = tracksOfAlbum(m_detailKey);
        if (tracks.isEmpty()) { // renamed or removed under us
            closeDetail();
            emit detailGone();
            return;
        }
        m_detail->setTracks(tracks);
        return;
    }
    case DetailKind::Artist: {
        const QVector<Track> tracks = tracksOfArtist(m_detailKey);
        if (tracks.isEmpty()) {
            closeDetail();
            emit detailGone();
            return;
        }
        m_detail->setTracks(tracks);
        QSet<QString> keys;
        for (const Track &t : tracks)
            keys.insert(t.albumKey());
        QVector<Album> albums;
        for (const Album &a : m_albums->allAlbums()) {
            if (keys.contains(a.key))
                albums.append(a);
        }
        m_artistAlbums->setAlbums(std::move(albums));
        return;
    }
    case DetailKind::Health:
        m_detail->setTracks(tracksOfHealth(m_detailKey));
        return;
    case DetailKind::Format:
        m_detail->setTracks(tracksOfFormat(m_detailKey));
        break;
    case DetailKind::Smart:
        if (!findSmart(m_detailKey)) {
            closeDetail();
            emit detailGone();
            return;
        }
        m_detail->setTracks(tracksOfSmart(m_detailKey));
        return;
    case DetailKind::Playlist:
        if (!m_playlists->find(m_detailId)) {
            closeDetail();
            emit detailGone();
            return;
        }
        m_detail->setTracks(tracksOfPlaylist(m_detailId));
        return;
    }
}

void Library::openAlbum(const QString &albumKey)
{
    m_detailKind = DetailKind::Album;
    m_detailKey = albumKey;
    m_detail->setFilter(QString());
    refreshDetail();
}

void Library::openArtist(const QString &artistKey)
{
    m_detailKind = DetailKind::Artist;
    m_detailKey = artistKey;
    m_detail->setFilter(QString());
    m_artistAlbums->setFilter(QString());
    refreshDetail();
}

void Library::openPlaylist(qint64 playlistId)
{
    m_detailKind = DetailKind::Playlist;
    m_detailId = playlistId;
    m_detail->setFilter(QString());
    refreshDetail();
}

void Library::closeDetail()
{
    m_detailKind = DetailKind::None;
    m_detailKey.clear();
    m_detailId = 0;
    m_detail->setTracks({});
    m_artistAlbums->setAlbums({});
}

QVariantMap Library::albumInfo(const QString &albumKey) const
{
    QVariantMap m;
    m.insert(QStringLiteral("found"), false);
    for (const Album &a : m_albums->allAlbums()) {
        if (a.key != albumKey)
            continue;
        m.insert(QStringLiteral("found"), true);
        m.insert(QStringLiteral("title"), a.title);
        m.insert(QStringLiteral("artist"), a.artist);
        m.insert(QStringLiteral("year"), a.year);
        m.insert(QStringLiteral("trackCount"), a.trackCount);
        m.insert(QStringLiteral("duration"), a.durationMs);
        m.insert(QStringLiteral("coverTrackId"), a.coverTrackId);
        m.insert(QStringLiteral("hasSingleArtist"), albumHasSingleArtist(albumKey));
        for (const Track &t : m_model->allTracks()) {
            if (t.albumKey() == albumKey) {
                // only a link target when the album names exactly one artist
                const QStringList names = Track::splitNames(t.artistKey());
                m.insert(QStringLiteral("artistKey"), names.size() == 1 ? names.first() : QString());
                // every artist of the album, each one a link (only when all songs agree on them)
                m.insert(QStringLiteral("artistNames"),
                         m.value(QStringLiteral("hasSingleArtist")).toBool() ? names : QStringList());
                break;
            }
        }
        break;
    }
    return m;
}

QVariantMap Library::artistInfo(const QString &artistKey) const
{
    QVariantMap m;
    m.insert(QStringLiteral("found"), false);
    // computed from the tracks, because the artist model may be filtered
    int tracks = 0;
    qint64 cover = 0;
    QSet<QString> albums;
    for (const Track &t : m_model->allTracks()) {
        if (!t.artistNames().contains(artistKey))
            continue;
        tracks++;
        albums.insert(t.albumKey());
        if (!cover && t.hasCover)
            cover = t.id;
    }
    if (tracks == 0)
        return m;
    m.insert(QStringLiteral("found"), true);
    m.insert(QStringLiteral("name"), artistKey.isEmpty() ? QStringLiteral("Unknown Artist") : artistKey);
    m.insert(QStringLiteral("albumCount"), int(albums.size()));
    int singles = 0;
    for (const Album &a : m_albums->allAlbums())
        singles += a.single() && albums.contains(a.key);
    m.insert(QStringLiteral("singleCount"), singles);
    m.insert(QStringLiteral("trackCount"), tracks);
    m.insert(QStringLiteral("coverTrackId"), cover);
    return m;
}

QVariantMap Library::playlistInfo(qint64 playlistId) const
{
    QVariantMap m;
    m.insert(QStringLiteral("found"), false);
    if (const PlaylistEntry *e = m_playlists->find(playlistId)) {
        m.insert(QStringLiteral("found"), true);
        m.insert(QStringLiteral("id"), e->info.id);
        m.insert(QStringLiteral("name"), e->info.name);
        m.insert(QStringLiteral("trackCount"), e->info.trackCount);
        m.insert(QStringLiteral("duration"), e->info.durationMs);
        m.insert(QStringLiteral("coverTrackId"), e->coverTrackId);
    }
    return m;
}

QString Library::albumKeyOf(qint64 trackId) const
{
    return m_byId.value(trackId).albumKey();
}

QString Library::artistKeyOf(qint64 trackId) const
{
    return m_byId.value(trackId).artistNames().first();
}

QStringList Library::artistsOf(qint64 trackId) const
{
    QStringList out = m_byId.value(trackId).artistNames();
    out.removeAll(QString());
    return out;
}

QStringList Library::shownArtistsOf(qint64 trackId) const
{
    const Track t = m_byId.value(trackId);
    QStringList names = Track::splitNames(t.artist);
    if (names.isEmpty())
        names = Track::splitNames(t.albumArtist);
    return names;
}

bool Library::albumHasSingleArtist(const QString &albumKey) const
{
    QString first;
    bool seen = false;
    for (const Track &t : m_model->allTracks()) {
        if (t.albumKey() != albumKey)
            continue;
        if (!seen) {
            first = t.artistKey();
            seen = true;
        } else if (t.artistKey() != first) {
            return false;
        }
    }
    return seen;
}

// ---------------------------------------------------------------------------
// playlists
// ---------------------------------------------------------------------------

qint64 Library::createPlaylist(const QString &name)
{
    const QString clean = name.trimmed().isEmpty() ? tr("New playlist") : name.trimmed();
    const qint64 id = m_db.createPlaylist(clean);
    if (id > 0)
        reloadPlaylists();
    return id;
}

bool Library::renamePlaylist(qint64 playlistId, const QString &name)
{
    const QString clean = name.trimmed();
    if (clean.isEmpty() || !m_db.renamePlaylist(playlistId, clean))
        return false;
    reloadPlaylists();
    return true;
}

bool Library::deletePlaylist(qint64 playlistId)
{
    if (!m_db.deletePlaylist(playlistId))
        return false;
    reloadPlaylists();
    if (m_detailKind == DetailKind::Playlist && m_detailId == playlistId) {
        closeDetail();
        emit detailGone();
    }
    return true;
}

void Library::addToPlaylist(qint64 playlistId, const QVariantList &trackIds)
{
    QVector<qint64> ids;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (m_byId.contains(id))
            ids.append(id);
    }
    if (ids.isEmpty() || !m_db.appendToPlaylist(playlistId, ids))
        return;
    reloadPlaylists();
    if (m_detailKind == DetailKind::Playlist && m_detailId == playlistId)
        refreshDetail();
}

void Library::insertIntoPlaylist(qint64 playlistId, const QVariantList &trackIds, int position)
{
    QVector<qint64> add;
    for (const QVariant &v : trackIds)
        if (m_byId.contains(v.toLongLong()))
            add.append(v.toLongLong());
    if (add.isEmpty())
        return;
    QVector<qint64> ids = m_db.playlistTrackIds(playlistId);
    if (position < 0 || position >= ids.size()) {
        addToPlaylist(playlistId, trackIds);
        return;
    }
    for (int i = 0; i < add.size(); ++i)
        ids.insert(position + i, add.at(i));
    if (!m_db.setPlaylistTracks(playlistId, ids))
        return;
    reloadPlaylists();
    if (m_detailKind == DetailKind::Playlist && m_detailId == playlistId)
        refreshDetail();
}

void Library::addModelToPlaylist(qint64 playlistId, TrackModel *model)
{
    if (!model)
        return;
    QVariantList ids;
    for (const Track &t : model->viewTracks())
        ids << t.id;
    addToPlaylist(playlistId, ids);
}

void Library::removeFromPlaylist(qint64 playlistId, int position)
{
    QVector<qint64> ids = m_db.playlistTrackIds(playlistId);
    if (position < 0 || position >= ids.size())
        return;
    ids.removeAt(position);
    if (!m_db.setPlaylistTracks(playlistId, ids))
        return;
    reloadPlaylists();
    if (m_detailKind == DetailKind::Playlist && m_detailId == playlistId)
        refreshDetail();
}

void Library::movePlaylistTrack(qint64 playlistId, int from, int to)
{
    QVector<qint64> ids = m_db.playlistTrackIds(playlistId);
    if (from < 0 || from >= ids.size() || to < 0 || to >= ids.size() || from == to)
        return;
    ids.move(from, to);
    if (!m_db.setPlaylistTracks(playlistId, ids))
        return;
    reloadPlaylists(); // the first cover may be another one now; and sync wants to know
    if (m_detailKind == DetailKind::Playlist && m_detailId == playlistId)
        refreshDetail();
}

void Library::setWatching(bool on)
{
    if (m_watching == on)
        return;
    m_watching = on;
    if (!on)
        m_watchTimer.stop();
    refreshWatches();
    emit watchingChanged();
    if (on)
        rescan(); // whatever changed while nobody was looking
}

// Every folder under the library folders needs its own watch (a watch sees only what is directly
// inside). inotify has a limited supply of watches, so a huge tree is only watched in part.
void Library::refreshWatches()
{
    constexpr int kMaxWatched = 4000;
    if (!m_watching) {
        const QStringList old = m_watcher.directories();
        if (!old.isEmpty())
            m_watcher.removePaths(old);
        return;
    }
    QStringList dirs;
    for (const QString &root : std::as_const(m_folders)) {
        if (!QFileInfo(root).isDir())
            continue;
        dirs << root;
        QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext() && dirs.size() < kMaxWatched)
            dirs << it.next();
    }
    // stop watching what is no longer wanted (a removed folder); watches already in place are kept
    const QSet<QString> wanted(dirs.cbegin(), dirs.cend());
    QStringList drop;
    for (const QString &d : m_watcher.directories())
        if (!wanted.contains(d))
            drop << d;
    if (!drop.isEmpty())
        m_watcher.removePaths(drop);
    if (!dirs.isEmpty())
        m_watcher.addPaths(dirs);
}

void Library::saveFolders()
{
    QSettings settings;
    settings.setValue(QStringLiteral("library/folders"), m_folders);
}

QString Library::pathFromAndroidTreeUrl(const QUrl &url)
{
    if (url.scheme() != QLatin1String("content") || url.authority() != QLatin1String("com.android.externalstorage.documents"))
        return {};
    // content://com.android.externalstorage.documents/tree/primary%3AMusic[/document/primary%3AMusic%2FSub]
    const QString path = url.path(QUrl::FullyDecoded);
    const int doc = path.lastIndexOf(QLatin1String("/document/"));
    const QString id = doc >= 0 ? path.mid(doc + 10) : path.startsWith(QLatin1String("/tree/")) ? path.mid(6) : QString();
    const int colon = id.indexOf(QLatin1Char(':'));
    if (colon <= 0)
        return {};
    const QString volume = id.left(colon);
    const QString root = volume == QLatin1String("primary") ? QStringLiteral("/storage/emulated/0") : QStringLiteral("/storage/") + volume;
    return QDir::cleanPath(root + QLatin1Char('/') + id.mid(colon + 1));
}

void Library::addFolder(const QUrl &url)
{
    if (!url.isLocalFile()) {
        const QString path = pathFromAndroidTreeUrl(url);
        if (!path.isEmpty()) {
            addFolderPath(path);
            return;
        }
    }
    addFolderPath(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void Library::addFolderPath(const QString &path)
{
    if (path.isEmpty())
        return;
    const QString clean = HostPath::usable(QDir::cleanPath(QDir(path).absolutePath()));
    for (const QString &f : std::as_const(m_folders))
        if (f == clean || HostPath::real(f) == HostPath::real(clean))
            return;
    if (QFileInfo::exists(clean) && !QFileInfo(clean).isDir()) { // a folder that does not exist yet (Downloads) is fine
        emit problem(tr("Can't add %1: it isn't a folder").arg(clean));
        return;
    }
    m_folders << clean;
    saveFolders();
    emit foldersChanged();
    refreshWatches();
    rescan();
}

bool Library::coversFolder(const QString &path) const
{
    return std::any_of(m_folders.cbegin(), m_folders.cend(), [&](const QString &f) { return HostPath::isInside(path, f); });
}

QString Library::shownPath(const QString &path) const
{
    return HostPath::real(path);
}

void Library::removeFolder(const QString &path)
{
    if (!m_folders.removeOne(path))
        return;
    saveFolders();
    emit foldersChanged();
    refreshWatches();
    rescan(); // drops the rows that are no longer under any folder
}

void Library::rescan()
{
    if (m_scanning) {
        m_rescanQueued = true;
        return;
    }
    startScan();
}

void Library::cancelScan()
{
    m_rescanQueued = false;
    if (m_scanning && m_scanner)
        m_scanner->cancel();
}

void Library::startScan()
{
    m_scanning = true;
    m_scanDone = 0;
    m_scanTotal = 0;
    emit scanningChanged();
    emit scanProgressChanged();
    QMetaObject::invokeMethod(m_scanner, "scan", Qt::QueuedConnection, Q_ARG(QStringList, m_folders));
}

void Library::onProgress(int done, int total)
{
    m_scanDone = done;
    m_scanTotal = total;
    emit scanProgressChanged();
}

void Library::onFinished(int added, int updated, int removed, bool cancelled)
{
    m_scanning = false;
    reload(updated > 0 || removed > 0); // unchanged files keep their decoded covers
    if (updated > 0) // files changed behind our back: their covers may have too
        bumpCoverRevision();

    if (cancelled) {
        m_summary = tr("Scan cancelled");
    } else if (added == 0 && updated == 0 && removed == 0) {
        m_summary = tr("Library is up to date");
    } else {
        QStringList parts;
        if (added)
            parts << tr("%n added", nullptr, added);
        if (updated)
            parts << tr("%n updated", nullptr, updated);
        if (removed)
            parts << tr("%n removed", nullptr, removed);
        m_summary = parts.join(QStringLiteral(", "));
    }

    emit scanningChanged();
    emit lastScanSummaryChanged();
    emit scanFinished(added, updated, removed);

    // new folders may have appeared; and a file that was still being copied when it was read gets
    // another look: keep going until a scan caused by a change finds nothing new
    refreshWatches();
    if (m_watchTriggered && !cancelled && (added > 0 || updated > 0))
        m_watchTimer.start();
    m_watchTriggered = false;

    if (m_rescanQueued) {
        m_rescanQueued = false;
        startScan();
    }
}

// ---------------------------------------------------------------------------
// tag editing
// ---------------------------------------------------------------------------

QVariantMap Library::tagInfo(const QVariantList &trackIds) const
{
    QVector<Track> tracks;
    for (const QVariant &v : trackIds) {
        const Track t = m_byId.value(v.toLongLong());
        if (t.isValid())
            tracks.append(t);
    }

    QVariantMap m;
    m.insert(QStringLiteral("count"), int(tracks.size()));
    if (tracks.isEmpty())
        return m;

    QStringList mixed;
    auto text = [&](const char *name, auto get) {
        const QString first = get(tracks.first());
        for (const Track &t : tracks) {
            if (get(t) != first) {
                mixed << QLatin1String(name);
                m.insert(QLatin1String(name), QString());
                return;
            }
        }
        m.insert(QLatin1String(name), first);
    };
    auto number = [&](const char *name, auto get) {
        text(name, [&](const Track &t) { const int n = get(t); return n > 0 ? QString::number(n) : QString(); });
    };
    text("title", [](const Track &t) { return t.title; });
    text("artist", [](const Track &t) { return t.artist; });
    text("albumArtist", [](const Track &t) { return t.albumArtist; });
    text("album", [](const Track &t) { return t.album; });
    text("genre", [](const Track &t) { return t.genre; });
    number("year", [](const Track &t) { return t.year; });
    number("trackNo", [](const Track &t) { return t.trackNo; });
    number("discNo", [](const Track &t) { return t.discNo; });
    m.insert(QStringLiteral("mixed"), mixed);
    // the MusicBrainz release they are all tagged with (empty: none, or not the same one)
    {
        QString rel = tracks.first().mbReleaseId;
        for (const Track &t : tracks)
            if (t.mbReleaseId != rel)
                rel.clear();
        m.insert(QStringLiteral("mbReleaseId"), rel);
    }

    qint64 cover = 0;
    for (const Track &t : tracks) {
        if (t.hasCover) {
            cover = t.id;
            break;
        }
    }
    m.insert(QStringLiteral("coverTrackId"), cover);
    m.insert(QStringLiteral("hasCover"), cover != 0);
    return m;
}

namespace {
// the TagEdit an `edit` map describes (see Library::saveTags); the cover is prepared when given
bool buildTagEdit(const QVariantMap &edit, TagEdit &e, QString *error)
{
    auto str = [&](const char *key, std::optional<QString> &field) {
        if (edit.contains(QLatin1String(key)))
            field = edit.value(QLatin1String(key)).toString().trimmed();
    };
    auto num = [&](const char *key, std::optional<int> &field) {
        if (edit.contains(QLatin1String(key)))
            field = std::max(0, edit.value(QLatin1String(key)).toString().trimmed().toInt());
    };
    str("title", e.title);
    str("artist", e.artist);
    str("albumArtist", e.albumArtist);
    str("album", e.album);
    str("genre", e.genre);
    str("mbReleaseId", e.mbReleaseId);
    str("mbRecordingId", e.mbRecordingId);
    str("mbReleaseGroupId", e.mbReleaseGroupId);
    str("rgTrackGain", e.rgTrackGain);
    str("rgTrackPeak", e.rgTrackPeak);
    str("rgAlbumGain", e.rgAlbumGain);
    str("rgAlbumPeak", e.rgAlbumPeak);
    num("year", e.year);
    num("trackNo", e.trackNo);
    num("discNo", e.discNo);

    if (edit.value(QStringLiteral("removeCover")).toBool()) {
        e.cover = TagEdit::Cover::Remove;
    } else if (const QString file = edit.value(QStringLiteral("coverFile")).toString(); !file.isEmpty()) {
        const QString path = file.startsWith(QLatin1String("file:")) ? QUrl(file).toLocalFile() : file;
        QString why;
        if (!TagWriter::prepareCover(path, &e.coverData, &e.coverMime, &why)) {
            *error = why;
            return false;
        }
        e.cover = TagEdit::Cover::Replace;
    }
    return true;
}
} // namespace

QVariantMap Library::saveTags(const QVariantList &trackIds, const QVariantMap &edit)
{
    QVariantList items;
    for (const QVariant &v : trackIds)
        items << QVariantMap{{QStringLiteral("id"), v}};
    return saveTagsEach(items, edit);
}

QVariantMap Library::saveTagsEach(const QVariantList &items, const QVariantMap &common)
{
    QVariantMap result;
    QVariantList failed;
    result.insert(QStringLiteral("written"), 0);
    result.insert(QStringLiteral("error"), QString());

    // the cover is read and shrunk once, whichever songs it goes to
    TagEdit shared;
    QString why;
    if (!buildTagEdit(common, shared, &why)) {
        result.insert(QStringLiteral("error"), why);
        return result;
    }

    QList<qint64> done;
    bool coverChanged = false;
    for (const QVariant &iv : items) {
        const QVariantMap item = iv.toMap();
        Track t = m_byId.value(item.value(QStringLiteral("id")).toLongLong());
        if (!t.isValid())
            continue;

        QVariantMap own = common;
        own.remove(QStringLiteral("coverFile"));
        own.remove(QStringLiteral("removeCover"));
        const QVariantMap extra = item.value(QStringLiteral("edit")).toMap();
        for (auto it = extra.begin(); it != extra.end(); ++it)
            own.insert(it.key(), it.value());
        TagEdit e;
        if (!buildTagEdit(own, e, &why)) {
            failed.append(QVariantMap{{QStringLiteral("path"), t.path}, {QStringLiteral("error"), why}});
            continue;
        }
        e.cover = shared.cover;
        e.coverData = shared.coverData;
        e.coverMime = shared.coverMime;
        if (e.isEmpty())
            continue;

        if (!TagWriter::write(t.path, e, &why)) {
            failed.append(QVariantMap{{QStringLiteral("path"), t.path}, {QStringLiteral("error"), why}});
            continue;
        }
        // read the file back, so the library shows what is really in it
        const qint64 id = t.id;
        const QFileInfo fi(t.path);
        if (!TagReader::read(t.path, t)) {
            failed.append(QVariantMap{{QStringLiteral("path"), t.path}, {QStringLiteral("error"), QStringLiteral("written, but could not be read back")}});
            continue;
        }
        t.id = id;
        t.mtime = fi.lastModified().toSecsSinceEpoch();
        t.size = fi.size();
        if (m_db.upsert(t)) {
            done.append(id);
            coverChanged = coverChanged || e.cover != TagEdit::Cover::Keep;
        }
    }

    result.insert(QStringLiteral("written"), int(done.size()));
    result.insert(QStringLiteral("failed"), failed);
    if (!done.isEmpty()) {
        // Only the songs that were edited are touched: the other covers keep their images, and a
        // song whose cover was not changed (a new title, say) keeps its own too.
        reload(false);
        if (coverChanged)
            bumpCoverRevision(done);
        emit tracksEdited(done);
    }
    return result;
}

QStringList Library::pathsForIds(const QVariantList &ids) const
{
    QStringList out;
    for (const QVariant &v : ids) {
        const Track t = m_byId.value(v.toLongLong());
        if (!t.path.isEmpty())
            out << t.path;
    }
    return out;
}
