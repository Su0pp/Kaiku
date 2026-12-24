#include "LibraryModels.h"

#include "TrackModel.h"

#include <QHash>
#include <QSet>

#include <algorithm>

namespace {

int compareText(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive);
}

} // namespace

QStringList searchTerms(const QString &text)
{
    return TrackModel::normalize(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool matchesAll(const QString &searchKey, const QStringList &terms)
{
    for (const QString &term : terms) {
        if (!searchKey.contains(term))
            return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// grouping
// ---------------------------------------------------------------------------

QVector<Album> buildAlbums(const QVector<Track> &tracks)
{
    struct Acc {
        Album album;
        QSet<QString> artists;
        QSet<QString> albumArtists;
    };
    QHash<QString, Acc> groups;
    QVector<QString> order; // first-seen order keeps the result deterministic before sorting

    for (const Track &t : tracks) {
        const QString key = t.albumKey();
        auto it = groups.find(key);
        if (it == groups.end()) {
            it = groups.insert(key, Acc());
            order.append(key);
            it->album.key = key;
            it->album.title = t.albumTitle();
        }
        Acc &acc = *it;
        acc.album.trackCount++;
        acc.album.durationMs += t.durationMs;
        if (acc.album.year == 0 || (t.year > 0 && t.year < acc.album.year))
            acc.album.year = t.year;
        if (acc.album.coverTrackId == 0 && t.hasCover)
            acc.album.coverTrackId = t.id;
        if (!t.albumArtist.isEmpty()) {
            acc.albumArtists.insert(t.albumArtist);
            acc.album.artist = t.albumArtist;
        }
        acc.artists.insert(t.artist);
    }

    QVector<Album> out;
    out.reserve(groups.size());
    for (const QString &key : std::as_const(order)) {
        Acc &acc = groups[key];
        Album a = acc.album;
        if (acc.albumArtists.size() > 1) {
            a.artist = QStringLiteral("Various Artists"); // one album tag, several album artists
        } else if (acc.albumArtists.size() == 1) {
            a.artist = Track::joinNames(a.artist);
        } else {
            if (acc.artists.size() == 1 && !acc.artists.begin()->isEmpty())
                a.artist = Track::joinNames(*acc.artists.begin());
            else if (acc.artists.size() > 1)
                a.artist = QStringLiteral("Various Artists");
            else
                a.artist = QStringLiteral("Unknown Artist");
        }
        a.searchKey = TrackModel::normalize(a.title + QLatin1Char(' ') + a.artist);
        out.append(std::move(a));
    }

    std::sort(out.begin(), out.end(), [](const Album &x, const Album &y) {
        if (const int c = compareText(x.title, y.title))
            return c < 0;
        if (const int c = compareText(x.artist, y.artist))
            return c < 0;
        return x.key < y.key;
    });
    return out;
}

QVector<Artist> buildArtists(const QVector<Track> &tracks)
{
    struct Acc {
        Artist artist;
        QSet<QString> albums;
    };
    QHash<QString, Acc> groups;
    QHash<QString, int> albumSizes;
    for (const Track &t : tracks)
        ++albumSizes[t.albumKey()];

    for (const Track &t : tracks) {
        // a song with several credited artists counts for each of them
        const QStringList names = t.artistNames();
        for (const QString &key : names) {
            auto it = groups.find(key);
            if (it == groups.end()) {
                it = groups.insert(key, Acc());
                it->artist.key = key;
                it->artist.name = key.isEmpty() ? QStringLiteral("Unknown Artist") : key;
            }
            it->artist.trackCount++;
            it->albums.insert(t.albumKey());
            if (it->artist.coverTrackId == 0 && t.hasCover)
                it->artist.coverTrackId = t.id;
        }
    }

    QVector<Artist> out;
    out.reserve(groups.size());
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        Artist a = it->artist;
        a.albumCount = int(it->albums.size());
        a.singleCount = int(std::count_if(it->albums.cbegin(), it->albums.cend(), [&](const QString &k) { return albumSizes.value(k) == 1; }));
        a.searchKey = TrackModel::normalize(a.name);
        out.append(std::move(a));
    }
    std::sort(out.begin(), out.end(), [](const Artist &x, const Artist &y) {
        if (const int c = compareText(x.name, y.name))
            return c < 0;
        return x.key < y.key;
    });
    return out;
}

// ---------------------------------------------------------------------------
// AlbumModel
// ---------------------------------------------------------------------------

AlbumModel::AlbumModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int AlbumModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_view.size());
}

QVariant AlbumModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_view.size())
        return {};
    const Album &a = m_view.at(index.row());
    switch (role) {
    case KeyRole:          return a.key;
    case TitleRole:        return a.title;
    case ArtistRole:       return a.artist;
    case YearRole:         return a.year;
    case TrackCountRole:   return a.trackCount;
    case DurationRole:     return a.durationMs;
    case CoverTrackIdRole: return a.coverTrackId;
    case SingleRole:       return a.single();
    default:               return {};
    }
}

QHash<int, QByteArray> AlbumModel::roleNames() const
{
    return {
        {KeyRole, "albumKey"},
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {YearRole, "year"},
        {TrackCountRole, "trackCount"},
        {DurationRole, "duration"},
        {CoverTrackIdRole, "coverTrackId"},
        {SingleRole, "single"},
    };
}

void AlbumModel::setFilter(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    m_terms = searchTerms(text);
    rebuildView();
    emit filterChanged();
}

void AlbumModel::setKind(const QString &kind)
{
    const QString k = kind == QLatin1String("albums") || kind == QLatin1String("singles") ? kind : QStringLiteral("all");
    if (k == m_kind)
        return;
    m_kind = k;
    rebuildView();
    emit kindChanged();
    emit countChanged(); // kindCount
}

void AlbumModel::setAlbums(QVector<Album> albums)
{
    m_all = std::move(albums);
    const int singles = int(std::count_if(m_all.cbegin(), m_all.cend(), [](const Album &a) { return a.single(); }));
    const bool changed = singles != m_singles;
    m_singles = singles;
    rebuildView();
    if (changed)
        emit countChanged();
}

void AlbumModel::rebuildView()
{
    QVector<Album> view;
    if (m_terms.isEmpty() && m_kind == QLatin1String("all")) {
        view = m_all;
    } else {
        const bool all = m_kind == QLatin1String("all"), singles = m_kind == QLatin1String("singles");
        for (const Album &a : std::as_const(m_all)) {
            if ((all || a.single() == singles) && (m_terms.isEmpty() || matchesAll(a.searchKey, m_terms)))
                view.append(a);
        }
    }
    const int oldCount = count(), oldTotal = totalCount();
    beginResetModel();
    m_view = std::move(view);
    endResetModel();
    if (oldCount != count() || oldTotal != totalCount())
        emit countChanged();
}

// ---------------------------------------------------------------------------
// ArtistModel
// ---------------------------------------------------------------------------

ArtistModel::ArtistModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ArtistModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_view.size());
}

QVariant ArtistModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_view.size())
        return {};
    const Artist &a = m_view.at(index.row());
    switch (role) {
    case KeyRole:          return a.key;
    case NameRole:         return a.name;
    case AlbumCountRole:   return a.albumCount;
    case SingleCountRole:  return a.singleCount;
    case TrackCountRole:   return a.trackCount;
    case CoverTrackIdRole: return a.coverTrackId;
    default:               return {};
    }
}

QHash<int, QByteArray> ArtistModel::roleNames() const
{
    return {
        {KeyRole, "artistKey"},
        {NameRole, "name"},
        {AlbumCountRole, "albumCount"},
        {SingleCountRole, "singleCount"},
        {TrackCountRole, "trackCount"},
        {CoverTrackIdRole, "coverTrackId"},
    };
}

void ArtistModel::setFilter(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    m_terms = searchTerms(text);
    rebuildView();
    emit filterChanged();
}

void ArtistModel::setArtists(QVector<Artist> artists)
{
    m_all = std::move(artists);
    rebuildView();
}

void ArtistModel::rebuildView()
{
    QVector<Artist> view;
    if (m_terms.isEmpty()) {
        view = m_all;
    } else {
        for (const Artist &a : std::as_const(m_all)) {
            if (matchesAll(a.searchKey, m_terms))
                view.append(a);
        }
    }
    const int oldCount = count(), oldTotal = totalCount();
    beginResetModel();
    m_view = std::move(view);
    endResetModel();
    if (oldCount != count() || oldTotal != totalCount())
        emit countChanged();
}

// ---------------------------------------------------------------------------
// PlaylistModel
// ---------------------------------------------------------------------------

PlaylistModel::PlaylistModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int PlaylistModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant PlaylistModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const PlaylistEntry &e = m_entries.at(index.row());
    switch (role) {
    case IdRole:           return e.info.id;
    case NameRole:         return e.info.name;
    case TrackCountRole:   return e.info.trackCount;
    case DurationRole:     return e.info.durationMs;
    case CoverTrackIdRole: return e.coverTrackId;
    default:               return {};
    }
}

QHash<int, QByteArray> PlaylistModel::roleNames() const
{
    return {
        {IdRole, "playlistId"},
        {NameRole, "name"},
        {TrackCountRole, "trackCount"},
        {DurationRole, "duration"},
        {CoverTrackIdRole, "coverTrackId"},
    };
}

void PlaylistModel::setEntries(QVector<PlaylistEntry> entries)
{
    const int oldCount = count();
    beginResetModel();
    m_entries = std::move(entries);
    endResetModel();
    if (oldCount != count())
        emit countChanged();
}

const PlaylistEntry *PlaylistModel::find(qint64 id) const
{
    for (const PlaylistEntry &e : m_entries) {
        if (e.info.id == id)
            return &e;
    }
    return nullptr;
}

namespace {
template <typename List, typename Text>
QVariantList runsOf(const List &rows, Text text)
{
    QVariantList out;
    QString last;
    for (int row = 0; row < rows.size(); ++row) {
        const QString letter = TrackModel::indexLetter(text(rows.at(row)));
        if (letter != last) {
            out.append(QVariantMap{{QStringLiteral("letter"), letter}, {QStringLiteral("row"), row}});
            last = letter;
        }
    }
    return out;
}
} // namespace

QVariantList AlbumModel::letterIndex() const
{
    return runsOf(m_view, [](const Album &a) { return a.title; });
}

QVariantList ArtistModel::letterIndex() const
{
    return runsOf(m_view, [](const Artist &a) { return a.name; });
}
