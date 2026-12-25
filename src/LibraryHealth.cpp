// Library health: the songs whose tags are missing or doubtful, grouped by what is wrong.
#include "Library.h"
#include "TrackModel.h"

#include <QHash>
#include <QSet>

namespace {

struct Category {
    const char *key;
    const char *title;
    const char *hint;
    bool tags; // counts against "looks complete"
};

const Category kCategories[] = {
    {"no-title", "No title", "These files have no title tag, so they show up under their file name.", true},
    {"no-artist", "No artist", "Shown as “Unknown Artist”.", true},
    {"no-album", "No album", "Files without an album are grouped by the folder they are in.", true},
    {"no-track", "No track number", "Songs on an album that have no track number, so they are not in album order.", true},
    {"no-year", "No year", "", true},
    {"no-genre", "No genre", "", true},
    {"no-cover", "No cover", "No picture in the file and no cover.jpg beside it.", true},
    {"unmatched", "Not matched on MusicBrainz", "Songs that do not remember a MusicBrainz release yet. Match them all at once here, or one by one from a song's menu.", false},
    {"duplicates", "Possible duplicates", "Songs with the same title and artist and nearly the same length.", false},
    {"no-lyrics", "No local lyrics", "No usable .lrc or Lyricsfile next to the song and no lyrics in its tags. Songs marked as instrumental are left out.", false},
};

} // namespace

QVector<Track> Library::tracksOfHealth(const QString &key) const
{
    QVector<Track> out;
    const QVector<Track> &all = m_model->allTracks();
    if (key == QLatin1String("duplicates")) {
        // songs that share a title and an artist and are within a few seconds of each other: the
        // length is bucketed, and the neighbouring bucket is looked at too
        QHash<QString, QVector<int>> buckets;
        for (int i = 0; i < all.size(); ++i) {
            const Track &t = all.at(i);
            const QString title = t.title.simplified().toLower();
            if (title.isEmpty())
                continue;
            buckets[title + QLatin1Char('|') + t.artist.simplified().toLower()].append(i);
        }
        QSet<int> picked;
        for (const QVector<int> &group : std::as_const(buckets)) {
            if (group.size() < 2)
                continue;
            for (int a = 0; a < group.size(); ++a)
                for (int b = a + 1; b < group.size(); ++b)
                    if (qAbs(all.at(group[a]).durationMs - all.at(group[b]).durationMs) <= 3000) {
                        picked.insert(group[a]);
                        picked.insert(group[b]);
                    }
        }
        for (int i = 0; i < all.size(); ++i)
            if (picked.contains(i))
                out.append(all.at(i));
        // the copies of a song next to each other
        std::stable_sort(out.begin(), out.end(), [](const Track &a, const Track &b) {
            const int c = a.title.simplified().compare(b.title.simplified(), Qt::CaseInsensitive);
            return c != 0 ? c < 0 : a.artist.compare(b.artist, Qt::CaseInsensitive) < 0;
        });
        return out;
    }
    if (key == QLatin1String("no-lyrics")) {
        for (const Track &t : all)
            if (m_noLyrics.contains(t.id) && !m_instrumentalSet.contains(t.id))
                out.append(t);
        return out;
    }
    for (const Track &t : all) {
        bool bad = false;
        if (key == QLatin1String("no-title")) bad = t.title.trimmed().isEmpty();
        else if (key == QLatin1String("no-artist")) bad = t.artist.trimmed().isEmpty();
        else if (key == QLatin1String("no-album")) bad = t.album.trimmed().isEmpty();
        else if (key == QLatin1String("no-track")) bad = t.trackNo <= 0 && !t.album.trimmed().isEmpty();
        else if (key == QLatin1String("no-year")) bad = t.year <= 0;
        else if (key == QLatin1String("no-genre")) bad = t.genre.trimmed().isEmpty();
        else if (key == QLatin1String("no-cover")) bad = !t.hasCover;
        else if (key == QLatin1String("unmatched")) bad = t.mbReleaseId.isEmpty();
        if (bad)
            out.append(t);
    }
    return out;
}

QVariantList Library::healthTrackIds(const QString &key) const
{
    QVariantList ids;
    for (const Track &t : tracksOfHealth(key))
        ids << t.id;
    return ids;
}

QVariantList Library::healthReport() const
{
    QVariantList out;
    for (const Category &c : kCategories) {
        const QString key = QLatin1String(c.key);
        out << QVariantMap{{QStringLiteral("key"), key},
                           {QStringLiteral("title"), tr(c.title)},
                           {QStringLiteral("hint"), QString::fromUtf8(c.hint).isEmpty() ? QString() : tr(c.hint)},
                           {QStringLiteral("count"), int(tracksOfHealth(key).size())},
                           {QStringLiteral("severity"), c.tags ? QStringLiteral("tags") : QStringLiteral("info")},
                           // the lyrics list has no answer until the first check has finished
                           {QStringLiteral("pending"), key == QLatin1String("no-lyrics") && !m_lyricsChecked}};
    }
    return out;
}

QVariantMap Library::healthInfo(const QString &key) const
{
    QVariantMap m{{QStringLiteral("found"), false}};
    for (const Category &c : kCategories) {
        if (key != QLatin1String(c.key))
            continue;
        const QVector<Track> tracks = tracksOfHealth(key);
        qint64 duration = 0;
        for (const Track &t : tracks)
            duration += t.durationMs;
        m = {{QStringLiteral("found"), true},
             {QStringLiteral("key"), key},
             {QStringLiteral("name"), tr(c.title)},
             {QStringLiteral("title"), tr(c.title)},
             {QStringLiteral("hint"), QString::fromUtf8(c.hint).isEmpty() ? QString() : tr(c.hint)},
             {QStringLiteral("trackCount"), int(tracks.size())},
             {QStringLiteral("duration"), duration}};
        break;
    }
    return m;
}

void Library::openHealth(const QString &key)
{
    m_detailKind = DetailKind::Health;
    m_detailKey = key;
    m_detail->setFilter(QString());
    refreshDetail();
}
