#pragma once

#include "Track.h"

#include <QFileInfo>
#include <QHash>
#include <QMultiHash>
#include <QStringList>
#include <QVector>

// Finds songs of the library from what a file says about them.
class TrackMatcher
{
public:
    explicit TrackMatcher(const QVector<Track> &all)
    {
        for (const Track &t : all) {
            byPath.insert(t.path, t.id);
            byName.insert(stem(t.path).toCaseFolded(), t);
            byTags.insert(norm(t.title) + QLatin1Char('\x1f') + norm(t.artist), t);
        }
    }

    qint64 find(const QString &path, const QString &title, const QString &artist, const QString &album, qint64 durationMs) const
    {
        if (!path.isEmpty()) {
            const qint64 exact = byPath.value(path, 0);
            if (exact)
                return exact;
            // the same file under another folder: the more of the end of the path agrees, the better
            const QStringList want = tailParts(path);
            if (!want.isEmpty()) {
                qint64 best = 0;
                int bestScore = 0;
                bool tie = false;
                // (without its ending: a converted copy is the same song. The same ending is still the better match.)
                const QString ending = QFileInfo(path).suffix();
                const auto cands = byName.values(stem(path).toCaseFolded());
                for (const Track &c : cands) {
                    const QStringList have = tailParts(c.path);
                    int same = 1;
                    while (same < want.size() && same < have.size()
                           && have.at(have.size() - 1 - same).compare(want.at(want.size() - 1 - same), Qt::CaseInsensitive) == 0)
                        ++same;
                    const bool sameEnding = QFileInfo(c.path).suffix().compare(ending, Qt::CaseInsensitive) == 0;
                    const int score = 2 * same + sameEnding;
                    if (score > bestScore) {
                        best = c.id;
                        bestScore = score;
                        tie = false;
                    } else if (score == bestScore) {
                        tie = true;
                    }
                }
                if (best && !tie && (bestScore >= 4 || (cands.size() == 1 && bestScore == 3)))
                    return best;
            }
        }
        if (!title.isEmpty()) {
            qint64 found = 0;
            int n = 0;
            const auto cands = byTags.values(norm(title) + QLatin1Char('\x1f') + norm(artist));
            for (const Track &c : cands) {
                if (!album.isEmpty() && norm(c.album) != norm(album))
                    continue;
                if (durationMs > 0 && qAbs(c.durationMs - durationMs) > 3000)
                    continue;
                found = c.id;
                ++n;
            }
            if (n == 1)
                return found;
        }
        return 0;
    }

private:
    static QString norm(const QString &s)
    {
        return s.simplified().toCaseFolded();
    }

    static QString stem(const QString &path)
    {
        return QFileInfo(QString(path).replace(QLatin1Char('\\'), QLatin1Char('/'))).completeBaseName();
    }

    static QStringList tailParts(const QString &path)
    {
        QString p = path;
        p.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    }

    QHash<QString, qint64> byPath;
    QMultiHash<QString, Track> byName;
    QMultiHash<QString, Track> byTags;
};

// Is a song from another device in here? Stricter than TrackMatcher: the same file name alone ("01 - Intro.flac") does
// not make it the same song. Used both to say what is missing and to decide what to take over, so that the two agree.
class SongFinder
{
public:
    explicit SongFinder(const QVector<Track> &all) : m_matcher(all)
    {
        for (const Track &t : all)
            m_byId.insert(t.id, t);
    }

    // path: from the library folder on, "Artist/Album/01.flac"
    Track find(const QString &path, const QString &title, const QString &artist, const QString &album, qint64 ms) const
    {
        const Track t = m_byId.value(m_matcher.find(path, title, artist, album, ms));
        if (!t.isValid() || (ms > 0 && t.durationMs > 0 && qAbs(ms - t.durationMs) > 3000))
            return {};
        const bool sameTitle = t.title.simplified().toCaseFolded() == title.simplified().toCaseFolded();
        const auto bare = [](const QString &p) { return p.left(p.size() - QFileInfo(p).suffix().size()); };
        const QString end = bare(path.startsWith(QLatin1Char('/')) ? path : QLatin1Char('/') + path);
        return sameTitle || bare(t.path).endsWith(end, Qt::CaseInsensitive) ? t : Track();
    }

private:
    TrackMatcher m_matcher;
    QHash<qint64, Track> m_byId;
};
