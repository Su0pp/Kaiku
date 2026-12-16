// The search box that looks everywhere (see Library.h).
#include "Library.h"

#include <QFileInfo>

#include <algorithm>

namespace {

// 0 = the name starts with what was typed, 1 = a word of it does, 2 = it is somewhere inside
int rank(const QString &name, const QStringList &terms)
{
    const QString n = TrackModel::normalize(name);
    if (terms.isEmpty())
        return 2;
    if (n.startsWith(terms.first()))
        return 0;
    if (n.contains(QLatin1Char(' ') + terms.first()))
        return 1;
    return 2;
}

template<typename T>
QVariantList best(QVector<QPair<int, T>> &found, int limit, const std::function<QVariantMap(const T &)> &toMap)
{
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QVariantList out;
    for (const auto &f : std::as_const(found)) {
        if (out.size() >= limit)
            break;
        out << toMap(f.second);
    }
    return out;
}

} // namespace

QVariantMap Library::globalSearch(const QString &query, int limit) const
{
    QVariantMap out{{QStringLiteral("songs"), QVariantList()}, {QStringLiteral("albums"), QVariantList()},
                    {QStringLiteral("artists"), QVariantList()}, {QStringLiteral("playlists"), QVariantList()},
                    {QStringLiteral("count"), 0}};
    const QStringList terms = TrackModel::normalize(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (terms.isEmpty())
        return out;
    limit = std::max(1, limit);

    QVector<QPair<int, Track>> songs;
    for (const Track &t : m_model->allTracks())
        if (matchesAll(t.searchKey, terms))
            songs.append({rank(t.displayTitle(), terms), t});
    QVector<QPair<int, Album>> albums;
    for (const Album &a : m_albums->allAlbums())
        if (matchesAll(a.searchKey, terms))
            albums.append({rank(a.title, terms), a});
    QVector<QPair<int, Artist>> artists;
    for (const Artist &a : m_artists->allArtists())
        if (matchesAll(a.searchKey, terms))
            artists.append({rank(a.name, terms), a});
    QVector<QPair<int, PlaylistEntry>> lists;
    for (const PlaylistEntry &p : m_playlists->entries())
        if (matchesAll(p.searchKey, terms))
            lists.append({rank(p.info.name, terms), p});

    out[QStringLiteral("count")] = int(songs.size() + albums.size() + artists.size() + lists.size());
    out[QStringLiteral("songs")] = best<Track>(songs, limit, [](const Track &t) {
        return QVariantMap{{QStringLiteral("id"), t.id}, {QStringLiteral("title"), t.displayTitle()},
                           {QStringLiteral("artist"), t.displayArtist()}, {QStringLiteral("album"), t.displayAlbum()}};
    });
    out[QStringLiteral("albums")] = best<Album>(albums, limit, [](const Album &a) {
        return QVariantMap{{QStringLiteral("key"), a.key}, {QStringLiteral("title"), a.title}, {QStringLiteral("artist"), a.artist},
                           {QStringLiteral("year"), a.year}, {QStringLiteral("coverTrackId"), a.coverTrackId}};
    });
    out[QStringLiteral("artists")] = best<Artist>(artists, limit, [](const Artist &a) {
        return QVariantMap{{QStringLiteral("key"), a.key}, {QStringLiteral("name"), a.name},
                           {QStringLiteral("trackCount"), a.trackCount}, {QStringLiteral("coverTrackId"), a.coverTrackId}};
    });
    out[QStringLiteral("playlists")] = best<PlaylistEntry>(lists, limit, [](const PlaylistEntry &p) {
        return QVariantMap{{QStringLiteral("id"), p.info.id}, {QStringLiteral("name"), p.info.name},
                           {QStringLiteral("trackCount"), p.info.trackCount}, {QStringLiteral("coverTrackId"), p.coverTrackId}};
    });
    return out;
}

QVector<Track> Library::resolveRequest(const QString &kind, const QString &text, QString *what) const
{
    auto say = [&](const QString &w) {
        if (what)
            *what = w;
    };
    const QString wanted = text.trimmed();
    if (wanted.isEmpty())
        return {};
    // a file of the library
    if (kind.isEmpty() || kind == QLatin1String("song")) {
        const QFileInfo fi(wanted);
        if (fi.isAbsolute() && fi.exists()) {
            const QString canon = fi.canonicalFilePath();
            for (const Track &t : m_model->allTracks())
                if (t.path == wanted || t.path == canon) {
                    say(QStringLiteral("song %1").arg(t.displayTitle()));
                    return {t};
                }
        }
    }
    const QStringList terms = TrackModel::normalize(wanted).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (terms.isEmpty())
        return {};
    const QString exact = TrackModel::normalize(wanted);

    auto playlist = [&](bool onlyExact) -> QVector<Track> {
        const PlaylistEntry *pick = nullptr;
        int pickRank = 99;
        for (const PlaylistEntry &p : m_playlists->entries()) {
            const bool isExact = TrackModel::normalize(p.info.name) == exact;
            if (onlyExact ? !isExact : !matchesAll(p.searchKey, terms))
                continue;
            const int r = isExact ? -1 : rank(p.info.name, terms);
            if (r < pickRank) {
                pick = &p;
                pickRank = r;
            }
        }
        if (!pick)
            return {};
        say(QStringLiteral("playlist %1").arg(pick->info.name));
        return tracksOfPlaylist(pick->info.id);
    };
    auto album = [&](bool onlyExact) -> QVector<Track> {
        const Album *pick = nullptr;
        int pickRank = 99;
        for (const Album &a : m_albums->allAlbums()) {
            const bool isExact = TrackModel::normalize(a.title) == exact;
            if (onlyExact ? !isExact : !matchesAll(a.searchKey, terms))
                continue;
            const int r = isExact ? -1 : rank(a.title, terms);
            if (r < pickRank) {
                pick = &a;
                pickRank = r;
            }
        }
        if (!pick)
            return {};
        say(QStringLiteral("album %1").arg(pick->title));
        return tracksOfAlbum(pick->key);
    };
    auto artist = [&](bool onlyExact) -> QVector<Track> {
        const Artist *pick = nullptr;
        int pickRank = 99;
        for (const Artist &a : m_artists->allArtists()) {
            const bool isExact = TrackModel::normalize(a.name) == exact;
            if (onlyExact ? !isExact : !matchesAll(a.searchKey, terms))
                continue;
            const int r = isExact ? -1 : rank(a.name, terms);
            if (r < pickRank) {
                pick = &a;
                pickRank = r;
            }
        }
        if (!pick)
            return {};
        say(QStringLiteral("artist %1").arg(pick->name));
        return tracksOfArtist(pick->key);
    };
    auto songs = [&]() -> QVector<Track> {
        QVector<QPair<int, Track>> found;
        for (const Track &t : m_model->allTracks())
            if (matchesAll(t.searchKey, terms))
                found.append({rank(t.displayTitle(), terms), t});
        std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        QVector<Track> out;
        for (const auto &f : std::as_const(found))
            out.append(f.second);
        if (!out.isEmpty())
            say(out.size() == 1 ? QStringLiteral("song %1").arg(out.first().displayTitle()) : QStringLiteral("%1 songs").arg(out.size()));
        return out;
    };

    if (kind == QLatin1String("playlist")) return playlist(false);
    if (kind == QLatin1String("album")) return album(false);
    if (kind == QLatin1String("artist")) return artist(false);
    if (kind == QLatin1String("song")) return songs();
    // automatic: a name that is exactly what was said, else the songs
    for (auto &&tryExact : {std::function<QVector<Track>()>([&] { return playlist(true); }),
                            std::function<QVector<Track>()>([&] { return album(true); }),
                            std::function<QVector<Track>()>([&] { return artist(true); })}) {
        const QVector<Track> found = tryExact();
        if (!found.isEmpty())
            return found;
    }
    return songs();
}
