#include "LyricsFetcher.h"

#include "Lyrics.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrlQuery>

#include <cmath>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif

LyricsFetcher::LyricsFetcher(QObject *parent)
    : QObject(parent)
{
    const QByteArray env = qgetenv("KAIKU_LRCLIB_URL");
    m_base = env.isEmpty() ? QStringLiteral("https://lrclib.net/api") : QString::fromUtf8(env);
}

QStringList LyricsFetcher::instrumentalIds() const
{
    QStringList out;
    for (qint64 id : m_instrumentalIds)
        out << QString::number(id);
    return out;
}

void LyricsFetcher::start(const QVariantList &trackIds)
{
    QVector<Track> tracks;
    for (const QVariant &v : trackIds) {
        const Track t = m_lookup ? m_lookup(v.toLongLong()) : Track();
        if (t.isValid())
            tracks.append(t);
    }
    start(tracks);
}

void LyricsFetcher::start(const QVector<Track> &tracks)
{
    if (m_status == QLatin1String("running"))
        return;
    ++m_gen;
    m_tracks = tracks;
    m_index = 0;
    m_done = 0;
    m_total = int(tracks.size());
    m_saved = m_notFound = m_instrumental = m_failed = m_failedInARow = 0;
    m_instrumentalIds.clear();
    m_message.clear();
    m_status = QStringLiteral("running");
    emit changed();
    next();
}

void LyricsFetcher::cancel()
{
    if (m_status != QLatin1String("running"))
        return;
    ++m_gen;
    if (m_reply)
        m_reply->abort();
    end(tr("Stopped. %1 of %2 songs were looked at.").arg(m_done).arg(m_total));
}

void LyricsFetcher::end(const QString &message)
{
    m_status = QStringLiteral("done");
    m_message = message;
    emit changed();
    emit finished();
}

void LyricsFetcher::next()
{
    if (m_status != QLatin1String("running"))
        return;
    if (m_index >= m_tracks.size()) {
        QStringList parts;
        parts << tr("Lyrics saved for %1 of %2 songs.").arg(m_saved).arg(m_total);
        if (m_notFound > 0)
            parts << tr("%1 not on LRCLIB.").arg(m_notFound);
        if (m_instrumental > 0)
            parts << tr("%1 are instrumental on LRCLIB (not changed here: mark them yourself if they are).").arg(m_instrumental);
        if (m_failed > 0)
            parts << tr("%1 could not be fetched or written.").arg(m_failed);
        end(parts.join(QLatin1Char(' ')));
        return;
    }
    const Track t = m_tracks.at(m_index);
    // lyrics of its own turned up since the list was made (or were never missing): nothing to do
    if (LyricsText::hasLocal(t.path)) {
        settle(QStringLiteral("skipped"));
        return;
    }
    if (t.title.trimmed().isEmpty() || Track::splitNames(t.artist).isEmpty()) {
        settle(QStringLiteral("missing")); // nothing to search for
        return;
    }
    get(t);
}

void LyricsFetcher::settle(const QString &outcome)
{
    if (outcome == QLatin1String("saved")) {
        ++m_saved;
        m_failedInARow = 0;
    } else if (outcome == QLatin1String("missing")) {
        ++m_notFound;
        m_failedInARow = 0;
    } else if (outcome == QLatin1String("instrumental")) {
        ++m_instrumental;
        m_instrumentalIds << m_tracks.at(m_index).id;
        m_failedInARow = 0;
    } else if (outcome == QLatin1String("failed")) {
        ++m_failed;
    }
    ++m_done;
    ++m_index;
    emit changed();
    const quint64 gen = m_gen;
    QTimer::singleShot(outcome == QLatin1String("skipped") ? 0 : m_pause, this, [this, gen] {
        if (gen == m_gen)
            next();
    });
}

// the server cannot be reached, or is unwell: a few in a row mean it is not worth going on
void LyricsFetcher::requestFailed(const QString &why)
{
    ++m_failedInARow;
    if (m_failedInARow >= 3) {
        ++m_failed;
        ++m_done;
        end(tr("Stopped: LRCLIB did not answer (%1). %2 songs got lyrics.").arg(why).arg(m_saved));
        return;
    }
    settle(QStringLiteral("failed"));
}

QNetworkReply *LyricsFetcher::request(const QString &path, const QList<QPair<QString, QString>> &query)
{
    QUrl u(m_base + path);
    QUrlQuery q;
    for (const auto &p : query)
        q.addQueryItem(p.first, p.second);
    u.setQuery(q);
    QNetworkRequest req(u);
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/kaiku-player)");
    req.setTransferTimeout(10000);
    m_reply = m_net.get(req);
    return m_reply;
}

void LyricsFetcher::get(const Track &t)
{
    const quint64 gen = m_gen;
    QNetworkReply *reply = request(QStringLiteral("/get"),
                                   {{QStringLiteral("track_name"), t.title},
                                    {QStringLiteral("artist_name"), Track::splitNames(t.artist).value(0)},
                                    {QStringLiteral("album_name"), t.album},
                                    {QStringLiteral("duration"), QString::number(qRound(t.durationMs / 1000.0))}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, t] {
        reply->deleteLater();
        if (gen != m_gen)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code == 200 && reply->error() == QNetworkReply::NoError) {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            if (o.value(QStringLiteral("instrumental")).toBool()) {
                settle(QStringLiteral("instrumental"));
                return;
            }
            QString text = o.value(QStringLiteral("syncedLyrics")).toString();
            if (text.trimmed().isEmpty())
                text = o.value(QStringLiteral("plainLyrics")).toString();
            const QString file = o.value(QStringLiteral("lyricsfile")).toString();
            if (!text.trimmed().isEmpty() || !LyricsText::parseLyricsfile(file).isEmpty()) {
                save(t, text, file);
                return;
            }
            search(t);
        } else if (code == 404) {
            search(t);
        } else {
            requestFailed(reply->errorString());
        }
    });
}

// what /get did not find: the best of the title + artist search whose length is within 3 s
void LyricsFetcher::search(const Track &t)
{
    const quint64 gen = m_gen;
    QNetworkReply *reply = request(QStringLiteral("/search"),
                                   {{QStringLiteral("track_name"), t.title},
                                    {QStringLiteral("artist_name"), Track::splitNames(t.artist).value(0)}});
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, t] {
        reply->deleteLater();
        if (gen != m_gen)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code == 404) {
            settle(QStringLiteral("missing"));
            return;
        }
        if (code != 200 || reply->error() != QNetworkReply::NoError) {
            requestFailed(reply->errorString());
            return;
        }
        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        const double want = t.durationMs / 1000.0;
        QString best, bestFile;
        bool bestSynced = false, bestWords = false;
        double bestDiff = 1e9;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("instrumental")).toBool())
                continue;
            const double diff = std::abs(o.value(QStringLiteral("duration")).toDouble() - want);
            if (want > 0 && diff > 3)
                continue;
            const QString synced = o.value(QStringLiteral("syncedLyrics")).toString();
            const bool isSynced = !synced.trimmed().isEmpty();
            const QString text = isSynced ? synced : o.value(QStringLiteral("plainLyrics")).toString();
            const QString file = o.value(QStringLiteral("lyricsfile")).toString();
            const bool hasWords = LyricsText::parseLyricsfile(file).hasWords();
            if (text.trimmed().isEmpty() && !hasWords)
                continue;
            const bool better = best.isEmpty() || (hasWords && !bestWords)
                                || (hasWords == bestWords && isSynced && !bestSynced)
                                || (hasWords == bestWords && isSynced == bestSynced && diff < bestDiff);
            if (better) {
                best = text.trimmed().isEmpty() ? QStringLiteral(" ") : text;
                bestFile = file;
                bestSynced = isSynced;
                bestWords = hasWords;
                bestDiff = diff;
            }
        }
        if (best.isEmpty())
            settle(QStringLiteral("missing"));
        else
            save(t, best, bestFile);
    });
}

void LyricsFetcher::save(const Track &t, const QString &text, const QString &lyricsfile)
{
    // word timings only fit in a Lyricsfile; a .lrc would lose them
    const Lyrics words = LyricsText::parseLyricsfile(lyricsfile);
    const bool asLyricsfile = words.hasWords();
    const QFileInfo fi(t.path);
    QString path;
    if (asLyricsfile) {
        path = LyricsText::lyricsfilePath(t.path); // an unusable one is replaced
        if (path.isEmpty())
            path = fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".lyricsfile.yaml"));
    } else {
        path = LyricsText::sidecarPath(t.path);
        if (path.isEmpty())
            path = fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".lrc"));
    }
    QString out;
    if (asLyricsfile)
        out = words.toLyricsfile(t.title, t.artist, t.album, t.durationMs);
    else
        out = text.trimmed() + QLatin1Char('\n');
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        settle(QStringLiteral("failed"));
        return;
    }
    f.write(out.toUtf8());
    if (!f.commit()) {
        settle(QStringLiteral("failed"));
        return;
    }
    settle(QStringLiteral("saved"));
}
