#include "Library.h"

#include <QDate>
#include <QDateTime>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <functional>

namespace {
constexpr int kActivityDays = 90;

QString formatOf(const QString &path)
{
    QString ext = QFileInfo(path).suffix().toUpper();
    if (ext == QLatin1String("MP4"))
        ext = QStringLiteral("M4A");
    return ext.isEmpty() ? QStringLiteral("?") : ext;
}

struct Counted {
    QString key;
    QString title;
    QString subtitle;
    qint64 cover = 0;
    int plays = 0;
};

QVariantList toList(QVector<Counted> rows, int limit)
{
    std::sort(rows.begin(), rows.end(), [](const Counted &a, const Counted &b) {
        if (a.plays != b.plays)
            return a.plays > b.plays;
        return QString::localeAwareCompare(a.title, b.title) < 0;
    });
    QVariantList out;
    for (const Counted &c : std::as_const(rows)) {
        if (c.plays <= 0)
            continue;
        if (limit > 0 && out.size() >= limit)
            break;
        out.append(QVariantMap{{QStringLiteral("key"), c.key},
                               {QStringLiteral("title"), c.title},
                               {QStringLiteral("subtitle"), c.subtitle},
                               {QStringLiteral("coverTrackId"), c.cover},
                               {QStringLiteral("plays"), c.plays}});
    }
    return out;
}
} // namespace

void Library::refreshRecent()
{
    constexpr int kRecentLimit = 100;
    // newest first, even when plays were added out of order
    QVector<int> order(m_plays.size());
    for (int i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) { return m_plays.at(a).playedAt > m_plays.at(b).playedAt; });
    QVector<Track> out;
    QSet<qint64> seen;
    for (int i : std::as_const(order)) {
        const qint64 id = m_plays.at(i).trackId;
        if (seen.contains(id))
            continue;
        const Track t = m_byId.value(id);
        if (!t.isValid())
            continue;
        seen.insert(id);
        out.append(t);
        if (out.size() >= kRecentLimit)
            break;
    }
    m_recent->setTracks(std::move(out), false);
}

void Library::recordPlay(qint64 trackId, qint64 playedAt)
{
    if (!m_byId.contains(trackId))
        return;
    if (playedAt <= 0)
        playedAt = QDateTime::currentSecsSinceEpoch();
    if (!m_db.addPlay(trackId, playedAt)) {
        qWarning("Library: cannot record a play: %s", qPrintable(m_db.lastError()));
        return;
    }
    m_plays.append({trackId, playedAt});
    refreshRecent();
    if (m_detailKind == DetailKind::Smart)
        refreshDetail(); // the play may move a song in or out
    ++m_statsRevision;
    emit statsChanged();
}

QVariantMap Library::stats() const
{
    const QVector<Track> &tracks = m_model->allTracks();
    qint64 duration = 0;
    qint64 bytes = 0;
    QHash<QString, int> formats;
    for (const Track &t : tracks) {
        duration += t.durationMs;
        bytes += t.size;
        ++formats[formatOf(t.path)];
    }
    QVector<QPair<QString, int>> sorted;
    for (auto it = formats.cbegin(); it != formats.cend(); ++it)
        sorted.append({it.key(), it.value()});
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    QVariantList formatList;
    for (const auto &f : std::as_const(sorted))
        formatList.append(QVariantMap{{QStringLiteral("name"), f.first}, {QStringLiteral("count"), f.second}});

    // plays by local hour, and by local day for the last kActivityDays days
    QVector<int> hours(24, 0);
    const QDate today = QDate::currentDate();
    const QDate first = today.addDays(-(kActivityDays - 1));
    QVector<int> perDay(kActivityDays, 0);
    int total = 0;
    for (const Database::Play &p : m_plays) {
        if (!m_byId.contains(p.trackId))
            continue;
        ++total;
        const QDateTime when = QDateTime::fromSecsSinceEpoch(p.playedAt);
        ++hours[when.time().hour()];
        const qint64 day = first.daysTo(when.date());
        if (day >= 0 && day < kActivityDays)
            ++perDay[int(day)];
    }
    QVariantList hourList;
    for (int h : std::as_const(hours))
        hourList.append(h);
    QVariantList activity;
    for (int i = 0; i < kActivityDays; ++i) {
        const QDate d = first.addDays(i);
        activity.append(QVariantMap{{QStringLiteral("dow"), d.dayOfWeek() - 1},
                                    {QStringLiteral("month"), d.month()},
                                    {QStringLiteral("day"), d.day()},
                                    {QStringLiteral("count"), perDay.at(i)}});
    }

    return {{QStringLiteral("songs"), int(tracks.size())},
            {QStringLiteral("albums"), m_albums->totalCount() - m_albums->singleCount()},
            {QStringLiteral("singles"), m_albums->singleCount()},
            {QStringLiteral("artists"), m_artists->totalCount()},
            {QStringLiteral("durationMs"), duration},
            {QStringLiteral("sizeBytes"), bytes},
            {QStringLiteral("totalPlays"), total},
            {QStringLiteral("formats"), formatList},
            {QStringLiteral("hours"), hourList},
            {QStringLiteral("activity"), activity}};
}

QVariantList Library::topSongs(int limit) const
{
    QHash<qint64, int> counts;
    for (const Database::Play &p : m_plays)
        ++counts[p.trackId];
    QVector<Counted> rows;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        const Track t = m_byId.value(it.key());
        if (!t.isValid())
            continue;
        rows.append({QString::number(t.id), t.displayTitle(), t.displayArtist(), t.hasCover ? t.id : 0, it.value()});
    }
    return toList(rows, limit);
}

QVariantList Library::topAlbums(int limit) const
{
    QHash<QString, int> counts;
    for (const Database::Play &p : m_plays) {
        const Track t = m_byId.value(p.trackId);
        if (t.isValid())
            ++counts[t.albumKey()];
    }
    QHash<QString, Album> albums;
    for (const Album &a : m_albums->allAlbums())
        albums.insert(a.key, a);
    QVector<Counted> rows;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        const auto a = albums.constFind(it.key());
        if (a == albums.cend())
            continue;
        rows.append({a->key, a->title, a->artist, a->coverTrackId, it.value()});
    }
    return toList(rows, limit);
}

QVariantList Library::topArtists(int limit) const
{
    // every credited artist of a song gets the play
    QHash<QString, int> counts;
    for (const Database::Play &p : m_plays) {
        const Track t = m_byId.value(p.trackId);
        if (!t.isValid())
            continue;
        for (const QString &name : t.artistNames())
            ++counts[name];
    }
    QHash<QString, qint64> covers;
    for (const Track &t : m_model->allTracks()) {
        if (!t.hasCover)
            continue;
        for (const QString &name : t.artistNames())
            if (counts.contains(name) && !covers.contains(name))
                covers.insert(name, t.id);
    }
    QVector<Counted> rows;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        rows.append({it.key(), it.key().isEmpty() ? QStringLiteral("Unknown Artist") : it.key(), QString(),
                     covers.value(it.key()), it.value()});
    return toList(rows, limit);
}

QVariantMap Library::yearInReview(int year, int month, int day) const
{
    if (month < 1 || month > 12)
        month = 0;
    if (month == 0 || day < 1 || day > 31)
        day = 0;
    // the years that have listens (of songs that are still in the library)
    QSet<int> yearSet;
    for (const Database::Play &p : m_plays)
        if (m_byId.contains(p.trackId))
            yearSet.insert(QDateTime::fromSecsSinceEpoch(p.playedAt).date().year());
    QList<int> years = yearSet.values();
    std::sort(years.begin(), years.end(), std::greater<int>());
    QVariantList yearList;
    for (int y : std::as_const(years))
        yearList.append(y);
    if (year <= 0)
        year = years.isEmpty() ? QDate::currentDate().year() : years.first();

    QHash<qint64, int> songCounts;
    QHash<QString, int> albumCounts;
    QHash<QString, int> artistCounts;
    QHash<QString, int> genreCounts;
    QVector<int> months(12, 0);
    QVector<int> hours(24, 0);
    QHash<QDate, int> perDay;
    qint64 listening = 0;
    int plays = 0;
    qint64 firstAt = 0;
    qint64 firstTrack = 0;
    // a song heard before this year does not count as a discovery
    QHash<qint64, qint64> firstHeard;
    for (const Database::Play &p : m_plays) {
        const auto it = firstHeard.constFind(p.trackId);
        if (it == firstHeard.cend() || p.playedAt < it.value())
            firstHeard.insert(p.trackId, p.playedAt);
    }

    for (const Database::Play &p : m_plays) {
        const Track t = m_byId.value(p.trackId);
        if (!t.isValid())
            continue;
        const QDateTime when = QDateTime::fromSecsSinceEpoch(p.playedAt);
        if (when.date().year() != year)
            continue;
        ++months[when.date().month() - 1];
        if (month > 0 && when.date().month() != month)
            continue;
        ++perDay[when.date()];
        if (day > 0 && when.date().day() != day)
            continue;
        ++plays;
        listening += t.durationMs;
        ++songCounts[t.id];
        ++albumCounts[t.albumKey()];
        for (const QString &name : t.artistNames())
            ++artistCounts[name];
        if (!t.genre.trimmed().isEmpty())
            ++genreCounts[t.genre.trimmed()];
        ++hours[when.time().hour()];
        if (firstAt == 0 || p.playedAt < firstAt) {
            firstAt = p.playedAt;
            firstTrack = t.id;
        }
    }

    int discoveries = 0;
    for (auto it = songCounts.cbegin(); it != songCounts.cend(); ++it)
        if (const QDate d = QDateTime::fromSecsSinceEpoch(firstHeard.value(it.key())).date(); d.year() == year && (month == 0 || d.month() == month) && (day == 0 || d.day() == day))
            ++discoveries;

    QVector<Counted> songRows, albumRows, artistRows;
    for (auto it = songCounts.cbegin(); it != songCounts.cend(); ++it) {
        const Track t = m_byId.value(it.key());
        songRows.append({QString::number(t.id), t.displayTitle(), t.displayArtist(), t.hasCover ? t.id : 0, it.value()});
    }
    QHash<QString, Album> albums;
    for (const Album &a : m_albums->allAlbums())
        albums.insert(a.key, a);
    for (auto it = albumCounts.cbegin(); it != albumCounts.cend(); ++it) {
        const auto a = albums.constFind(it.key());
        if (a != albums.cend())
            albumRows.append({a->key, a->title, a->artist, a->coverTrackId, it.value()});
    }
    QHash<QString, qint64> covers;
    for (const Track &t : m_model->allTracks()) {
        if (!t.hasCover)
            continue;
        for (const QString &name : t.artistNames())
            if (artistCounts.contains(name) && !covers.contains(name))
                covers.insert(name, t.id);
    }
    for (auto it = artistCounts.cbegin(); it != artistCounts.cend(); ++it)
        artistRows.append({it.key(), it.key().isEmpty() ? QStringLiteral("Unknown Artist") : it.key(), QString(),
                           covers.value(it.key()), it.value()});

    QVariantMap topGenre;
    for (auto it = genreCounts.cbegin(); it != genreCounts.cend(); ++it)
        if (topGenre.isEmpty() || it.value() > topGenre.value(QStringLiteral("plays")).toInt()
            || (it.value() == topGenre.value(QStringLiteral("plays")).toInt() && it.key() < topGenre.value(QStringLiteral("name")).toString()))
            topGenre = {{QStringLiteral("name"), it.key()}, {QStringLiteral("plays"), it.value()}};

    int topMonth = -1;
    for (int m = 0; m < 12; ++m)
        if (months.at(m) > 0 && (topMonth < 0 || months.at(m) > months.at(topMonth)))
            topMonth = m;
    QVariantList monthList, hourList;
    for (int c : std::as_const(months))
        monthList.append(c);
    for (int c : std::as_const(hours))
        hourList.append(c);

    QVariantList dayList;
    if (month > 0)
        for (QDate d(year, month, 1); d.month() == month; d = d.addDays(1))
            dayList.append(perDay.value(d));

    // busiest day, and the most days in a row with a listen
    QVariantMap busiest;
    QList<QDate> days = perDay.keys();
    std::sort(days.begin(), days.end());
    int streak = 0, longest = 0;
    QDate previous;
    for (const QDate &d : std::as_const(days)) {
        streak = previous.isValid() && previous.daysTo(d) == 1 ? streak + 1 : 1;
        longest = qMax(longest, streak);
        previous = d;
        if (busiest.isEmpty() || perDay.value(d) > busiest.value(QStringLiteral("plays")).toInt())
            busiest = {{QStringLiteral("date"), d.toString(Qt::ISODate)}, {QStringLiteral("plays"), perDay.value(d)}};
    }

    QVariantMap first;
    if (firstTrack != 0) {
        const Track t = m_byId.value(firstTrack);
        first = {{QStringLiteral("title"), t.displayTitle()},
                 {QStringLiteral("subtitle"), t.displayArtist()},
                 {QStringLiteral("coverTrackId"), t.hasCover ? t.id : 0},
                 {QStringLiteral("date"), QDateTime::fromSecsSinceEpoch(firstAt).date().toString(Qt::ISODate)},
                 {QStringLiteral("time"), QDateTime::fromSecsSinceEpoch(firstAt).time().toString(QStringLiteral("HH:mm"))}};
    }

    return {{QStringLiteral("year"), year},
            {QStringLiteral("month"), month},
            {QStringLiteral("day"), day},
            {QStringLiteral("days"), dayList}, // of the whole month, also for a single day
            {QStringLiteral("years"), yearList},
            {QStringLiteral("plays"), plays},
            {QStringLiteral("listeningMs"), listening},
            {QStringLiteral("songs"), int(songCounts.size())},
            {QStringLiteral("albums"), int(albumRows.size())},
            {QStringLiteral("artists"), int(artistCounts.size())},
            {QStringLiteral("discoveries"), discoveries},
            {QStringLiteral("topSongs"), toList(songRows, 5)},
            {QStringLiteral("topAlbums"), toList(albumRows, 5)},
            {QStringLiteral("topArtists"), toList(artistRows, 5)},
            {QStringLiteral("topGenre"), topGenre},
            {QStringLiteral("months"), monthList},
            {QStringLiteral("topMonth"), topMonth},
            {QStringLiteral("hours"), hourList},
            {QStringLiteral("busiestDay"), busiest},
            {QStringLiteral("activeDays"), int(days.size())},
            {QStringLiteral("longestStreak"), longest},
            {QStringLiteral("firstSong"), first}};
}

// ---- the songs of a format ------------------------------------------------

QVector<Track> Library::tracksOfFormat(const QString &key) const
{
    const QStringList names = key.split(QLatin1Char('|'));
    QVector<Track> out;
    for (const Track &t : m_model->allTracks())
        if (names.contains(formatOf(t.path)))
            out.append(t);
    return out;
}

QVariantMap Library::formatInfo(const QString &key) const
{
    const QStringList names = key.split(QLatin1Char('|'));
    const QVector<Track> tracks = tracksOfFormat(key);
    qint64 duration = 0, bytes = 0;
    for (const Track &t : tracks) {
        duration += t.durationMs;
        bytes += t.size;
    }
    QStringList hint;
    if (names.size() > 1)
        hint << names.join(QStringLiteral(", "));
    if (bytes > 0)
        hint << (bytes >= 1000000000 ? tr("%1 GB").arg(double(bytes) / 1e9, 0, 'f', 1) : tr("%1 MB").arg(qMax<qint64>(1, bytes / 1000000)));
    if (duration > 0)
        hint << tr("%1 kbps on average").arg(bytes * 8 / duration);
    const QString name = names.size() > 1 ? tr("Other formats") : tr("%1 files").arg(key);
    return {{QStringLiteral("found"), true}, // (also when the last one is gone: the page then says so)
            {QStringLiteral("key"), key},
            {QStringLiteral("name"), name},
            {QStringLiteral("title"), name},
            {QStringLiteral("hint"), hint.join(QStringLiteral(" · "))},
            {QStringLiteral("trackCount"), int(tracks.size())},
            {QStringLiteral("duration"), duration}};
}

void Library::openFormat(const QString &key)
{
    m_detailKind = DetailKind::Format;
    m_detailKey = key;
    m_detail->setFilter(QString());
    refreshDetail();
}
