#include "SyncCompare.h"

#include "SyncTransfer.h"
#include "TrackMatcher.h"

#include <QDir>
#include <QFileInfo>
#include <QMultiHash>
#include <QRegularExpression>
#include <QSet>

namespace SyncCompare {

namespace {

// The names (lower case, without ending) in a folder that have a lyrics file.
QSet<QString> lyricsIn(const QString &folder)
{
    QSet<QString> out;
    const QString yaml = QStringLiteral(".lyricsfile.yaml");
    const QFileInfoList files = QDir(folder).entryInfoList({QStringLiteral("*.lrc"), QLatin1Char('*') + yaml}, QDir::Files | QDir::Readable);
    for (const QFileInfo &f : files) {
        if (f.size() == 0)
            continue;
        const QString name = f.fileName().toCaseFolded();
        out.insert(name.endsWith(yaml) ? name.chopped(yaml.size()) : name.chopped(4));
    }
    return out;
}

QVector<Track> tracksOf(const QVector<CompareSong> &songs)
{
    QVector<Track> out;
    out.reserve(songs.size());
    for (const CompareSong &s : songs)
        out.append(s.track);
    return out;
}

bool sameArtist(const Track &a, const Track &b)
{
    const QString x = loose(a.artist), y = loose(b.artist);
    return x.isEmpty() || y.isEmpty() || x.contains(y) || y.contains(x);
}

} // namespace

QString loose(const QString &title)
{
    static const QRegularExpression extras(QStringLiteral(R"(\s*[\(\[（【][^\)\]）】]*[\)\]）】])"));
    static const QRegularExpression feat(QStringLiteral(R"(\s(feat|ft|featuring)\.?\s.*$)"), QRegularExpression::CaseInsensitiveOption);
    const auto letters = [](const QString &s) {
        QString out;
        for (const QChar c : s.normalized(QString::NormalizationForm_KD).toCaseFolded())
            if (c.isLetterOrNumber() || c.isSurrogate())
                out += c;
        return out;
    };
    QString s = title;
    s.remove(extras).remove(feat);
    const QString short_ = letters(s);
    return short_.isEmpty() ? letters(title) : short_;
}

QVector<CompareSong> list(const QVector<QPair<Track, QString>> &songs)
{
    QVector<CompareSong> out;
    out.reserve(songs.size());
    QHash<QString, QSet<QString>> folders;
    for (const auto &s : songs) {
        CompareSong c;
        c.track = s.first;
        const QFileInfo f(s.first.path);
        auto it = folders.constFind(f.path());
        if (it == folders.constEnd())
            it = folders.insert(f.path(), lyricsIn(f.path()));
        c.lyrics = it->contains(f.completeBaseName().toCaseFolded());
        // the name it has (or would get) on the other device
        const QString safe = SyncTransfer::safePath(s.second);
        c.track.path = QLatin1Char('/') + (safe.isEmpty() ? s.second : safe);
        out.append(c);
    }
    return out;
}

QJsonArray toJson(const QVector<CompareSong> &songs)
{
    QJsonArray a;
    for (const CompareSong &s : songs) {
        const Track &t = s.track;
        a.append(QJsonArray{double(t.id), t.path, t.title, t.artist, t.albumArtist, t.album, t.discNo, t.trackNo, double(t.durationMs), double(t.size), s.lyrics});
    }
    return a;
}

QVector<CompareSong> fromJson(const QJsonArray &a)
{
    QVector<CompareSong> out;
    out.reserve(a.size());
    for (const QJsonValue &v : a) {
        const QJsonArray x = v.toArray();
        CompareSong s;
        Track &t = s.track;
        t.id = qint64(x.at(0).toDouble());
        t.path = x.at(1).toString();
        t.title = x.at(2).toString();
        t.artist = x.at(3).toString();
        t.albumArtist = x.at(4).toString();
        t.album = x.at(5).toString();
        t.discNo = x.at(6).toInt();
        t.trackNo = x.at(7).toInt();
        t.durationMs = qint64(x.at(8).toDouble());
        t.size = qint64(x.at(9).toDouble());
        s.lyrics = x.at(10).toBool();
        if (t.isValid() && !t.path.isEmpty())
            out.append(s);
    }
    return out;
}

Result compare(const QVector<CompareSong> &mine, const QVector<CompareSong> &theirs)
{
    Result r;
    const QVector<Track> myTracks = tracksOf(mine), theirTracks = tracksOf(theirs);
    const SongFinder here(myTracks), there(theirTracks);
    // Asked from both sides: a song is missing only if neither finds the other. (With two copies on one side, the one
    // copy on the other can only find one of them.)
    QHash<qint64, qint64> toMine, toTheirs;
    for (const Track &t : theirTracks)
        if (const qint64 id = here.find(t.path, t.title, t.artist, t.album, t.durationMs).id) {
            toMine.insert(t.id, id);
            toTheirs.insert(id, t.id);
        }
    for (const Track &t : myTracks) {
        if (toTheirs.contains(t.id))
            continue;
        if (const qint64 id = there.find(t.path, t.title, t.artist, t.album, t.durationMs).id) {
            toTheirs.insert(t.id, id);
            if (!toMine.contains(id))
                toMine.insert(id, t.id);
        }
    }
    r.shared = int(toTheirs.size());

    const auto lacking = [](const QVector<Track> &from, const QHash<qint64, qint64> &known, const QVector<Track> &others, const QHash<qint64, qint64> &othersKnown) {
        QMultiHash<QString, const Track *> byTitle;
        for (const Track &t : others)
            byTitle.insert(loose(t.displayTitle()), &t);
        QVector<Lack> out;
        for (const Track &t : from) {
            if (known.contains(t.id))
                continue;
            Lack l{t, {}};
            const QString title = loose(t.displayTitle());
            if (!title.isEmpty() && t.durationMs > 0)
                for (auto it = byTitle.constFind(title); it != byTitle.constEnd() && it.key() == title; ++it) {
                    const Track &o = **it;
                    if (qAbs(o.durationMs - t.durationMs) > 3000 || (!sameArtist(o, t) && othersKnown.contains(o.id)))
                        continue;
                    if (!l.maybe() || !othersKnown.contains(o.id)) // rather one that is not another song's match
                        l.like = o;
                }
            out.append(l);
        }
        return out;
    };
    r.there = lacking(myTracks, toTheirs, theirTracks, toMine);
    r.here = lacking(theirTracks, toMine, myTracks, toTheirs);

    QHash<qint64, bool> theirLyrics;
    for (const CompareSong &s : theirs)
        theirLyrics.insert(s.track.id, s.lyrics);
    for (const CompareSong &s : mine) {
        const qint64 id = toTheirs.value(s.track.id);
        if (id && s.lyrics != theirLyrics.value(id))
            (s.lyrics ? r.lyricsThere : r.lyricsHere).append({s.track, id});
    }
    return r;
}

} // namespace SyncCompare
