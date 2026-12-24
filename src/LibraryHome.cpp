#include "Library.h"

#include <QDate>
#include <QRandomGenerator>
#include <QSettings>
#include <QDateTime>
#include <random>
#include <QHash>

#include <algorithm>

namespace {
QVariantMap albumCard(const Album &a)
{
    return QVariantMap{{QStringLiteral("key"), a.key},
                       {QStringLiteral("title"), a.title},
                       {QStringLiteral("subtitle"), a.artist},
                       {QStringLiteral("coverTrackId"), a.coverTrackId}};
}
} // namespace

QVariantList Library::recentlyAddedAlbums(int limit) const
{
    // when an album was added = when its newest song was; files seen before the
    // library kept that date fall back to their modification time
    struct Stamp {
        qint64 added = 0;
        qint64 mtime = 0;
    };
    QHash<QString, Stamp> stamps;
    for (const Track &t : m_model->allTracks()) {
        Stamp &s = stamps[t.albumKey()];
        s.added = std::max(s.added, t.addedAt > 0 ? t.addedAt : t.mtime);
        s.mtime = std::max(s.mtime, t.mtime);
    }
    QVector<Album> albums = m_albums->allAlbums();
    std::stable_sort(albums.begin(), albums.end(), [&stamps](const Album &a, const Album &b) {
        const Stamp sa = stamps.value(a.key);
        const Stamp sb = stamps.value(b.key);
        if (sa.added != sb.added)
            return sa.added > sb.added;
        if (sa.mtime != sb.mtime)
            return sa.mtime > sb.mtime;
        return QString::localeAwareCompare(a.title, b.title) < 0;
    });
    QVariantList out;
    for (const Album &a : std::as_const(albums)) {
        if (limit > 0 && out.size() >= limit)
            break;
        out.append(albumCard(a));
    }
    return out;
}

QVariantList Library::continueListening(int limit) const
{
    QVariantList out;
    const QVector<Track> &tracks = m_recent->allTracks();
    for (int i = 0; i < tracks.size(); ++i) {
        if (limit > 0 && out.size() >= limit)
            break;
        const Track &t = tracks.at(i);
        out.append(QVariantMap{{QStringLiteral("key"), t.id},
                               {QStringLiteral("index"), i}, // its place in the Recently played list
                               {QStringLiteral("title"), t.displayTitle()},
                               {QStringLiteral("subtitle"), Track::joinNames(t.displayArtist()) + QStringLiteral(" — ") + t.displayAlbum()},
                               {QStringLiteral("coverTrackId"), t.id}});
    }
    return out;
}

QVariantList Library::forgottenFavorites(int limit, int days) const
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const qint64 cutoff = now - qint64(std::max(0, days)) * 86400;
    const QHash<qint64, qint64> hearted = m_db.favoriteTimes();
    QHash<qint64, qint64> last;
    QHash<qint64, int> plays;
    for (const Database::Play &p : m_plays) {
        last[p.trackId] = std::max(last.value(p.trackId), p.playedAt);
        ++plays[p.trackId];
    }
    struct Cand {
        qint64 id;
        qint64 last;
        int weight;
    };
    QVector<Cand> pool;
    for (const Track &t : m_model->allTracks()) {
        const bool loved = hearted.contains(t.id);
        const int n = plays.value(t.id);
        if (!loved && n < 3)
            continue;
        const qint64 seen = std::max(last.value(t.id), hearted.value(t.id));
        if (seen <= 0 || seen > cutoff)
            continue;
        pool.append({t.id, seen, n + (loved ? 4 : 0)});
    }
    // the ones that mattered most, then the ones left longest
    std::sort(pool.begin(), pool.end(), [](const Cand &a, const Cand &b) {
        if (a.weight != b.weight)
            return a.weight > b.weight;
        if (a.last != b.last)
            return a.last < b.last;
        return a.id < b.id;
    });
    const int want = limit > 0 ? limit : int(pool.size());
    if (pool.size() > want * 3)
        pool.resize(want * 3);
    // a different pick each day, the same all day
    std::mt19937_64 rng(quint64(QDate::currentDate().toJulianDay()));
    std::shuffle(pool.begin(), pool.end(), rng);
    if (pool.size() > want)
        pool.resize(want);

    QVariantList out;
    for (const Cand &c : std::as_const(pool)) {
        const Track t = m_byId.value(c.id);
        const qint64 away = (now - c.last) / 86400;
        QString ago;
        if (away >= 365) {
            const int y = int(away / 365);
            ago = y == 1 ? tr("a year ago") : tr("%1 years ago").arg(y);
        } else {
            const int m = std::max<int>(1, int(away / 30));
            ago = m == 1 ? tr("a month ago") : tr("%1 months ago").arg(m);
        }
        out.append(QVariantMap{{QStringLiteral("key"), t.id},
                               {QStringLiteral("index"), int(out.size())},
                               {QStringLiteral("title"), t.displayTitle()},
                               {QStringLiteral("subtitle"), Track::joinNames(t.displayArtist()) + QStringLiteral(" · ") + ago},
                               {QStringLiteral("coverTrackId"), t.id}});
    }
    return out;
}

QVariantMap Library::featuredAlbum() const
{
    // albums proper first; a library of mostly singles would only ever show the same one or two, so it fills up with
    // shorter releases
    QVector<Album> candidates;
    for (const int atLeast : {3, 2, 1}) {
        candidates.clear();
        for (const Album &a : m_albums->allAlbums())
            if (a.coverTrackId > 0 && a.trackCount >= atLeast)
                candidates.append(a);
        if (candidates.size() >= 8)
            break;
    }
    if (candidates.isEmpty())
        return {};
    auto find = [&](const QString &key) {
        return std::find_if(candidates.cbegin(), candidates.cend(), [&](const Album &a) { return a.key == key; });
    };
    // another one each time Kaiku starts, and every few hours while it stays open
    constexpr qint64 kKeepMs = 3 * 60 * 60 * 1000;
    if (find(m_featuredKey) == candidates.cend() || !m_featuredSince.isValid() || m_featuredSince.elapsed() > kKeepMs) {
        // not one that was shown lately: every album gets its turn before one comes back
        QSettings settings;
        QStringList shown = settings.value(QStringLiteral("library/featuredShown")).toStringList();
        while (shown.size() > std::min<qsizetype>(candidates.size() - 1, 200))
            shown.removeFirst();
        QStringList fresh;
        for (const Album &a : std::as_const(candidates))
            if (!shown.contains(a.key))
                fresh.append(a.key);
        m_featuredKey = fresh.at(QRandomGenerator::global()->bounded(int(fresh.size())));
        m_featuredSince.start();
        shown.append(m_featuredKey);
        settings.setValue(QStringLiteral("library/featuredShown"), shown);
    }
    const Album &a = *find(m_featuredKey);
    QVariantMap m = albumCard(a);
    m.insert(QStringLiteral("artist"), a.artist);
    m.insert(QStringLiteral("year"), a.year);
    m.insert(QStringLiteral("trackCount"), a.trackCount);
    return m;
}

bool Library::isAlbumFavorite(const QString &albumKey) const
{
    bool any = false;
    for (const Track &t : m_model->allTracks()) {
        if (t.albumKey() != albumKey)
            continue;
        if (!m_favoriteSet.contains(t.id))
            return false;
        any = true;
    }
    return any;
}

void Library::setAlbumFavorite(const QString &albumKey, bool on)
{
    for (const Track &t : m_model->allTracks())
        if (t.albumKey() == albumKey)
            setFavorite(t.id, on);
}
