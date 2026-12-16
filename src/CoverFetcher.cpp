#include "CoverFetcher.h"

#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif

CoverFetcher::CoverFetcher(QObject *parent)
    : QObject(parent)
{
    const QByteArray mb = qgetenv("KAIKU_MUSICBRAINZ_URL");
    m_mb = mb.isEmpty() ? QStringLiteral("https://musicbrainz.org/ws/2") : QString::fromUtf8(mb);
    const QByteArray caa = qgetenv("KAIKU_COVERART_URL");
    m_caa = caa.isEmpty() ? QStringLiteral("https://coverartarchive.org") : QString::fromUtf8(caa);
}

void CoverFetcher::start(const QVariantList &trackIds)
{
    if (m_status == QLatin1String("running"))
        return;
    // one entry per album, with the songs that have no cover yet
    QHash<QString, int> at;
    QVector<Album> albums;
    for (const QVariant &v : trackIds) {
        const Track t = m_lookup ? m_lookup(v.toLongLong()) : Track();
        if (!t.isValid() || t.hasCover)
            continue;
        const QString artist = t.albumArtist.trimmed().isEmpty() ? Track::splitNames(t.artist).value(0) : t.albumArtist.trimmed();
        const QString key = artist.toCaseFolded() + QLatin1Char('\x1f') + t.album.trimmed().toCaseFolded();
        if (!at.contains(key)) {
            at.insert(key, int(albums.size()));
            Album a;
            a.title = t.album.trimmed();
            a.artist = artist;
            albums.append(a);
        }
        Album &a = albums[at.value(key)];
        a.trackIds << t.id;
        if (a.releaseId.isEmpty())
            a.releaseId = t.mbReleaseId;
    }
    ++m_gen;
    m_albums = albums;
    m_index = 0;
    m_done = 0;
    m_total = int(albums.size());
    m_saved = m_songs = m_notFound = m_failed = m_failedInARow = 0;
    m_message.clear();
    m_status = QStringLiteral("running");
    emit changed();
    nextAlbum();
}

void CoverFetcher::cancel()
{
    if (m_status != QLatin1String("running"))
        return;
    ++m_gen;
    if (m_reply)
        m_reply->abort();
    end(tr("Stopped. %1 of %2 albums were looked at.").arg(m_done).arg(m_total));
}

void CoverFetcher::end(const QString &message)
{
    m_status = QStringLiteral("done");
    m_message = message;
    emit changed();
    emit finished();
}

void CoverFetcher::later(std::function<void()> fn)
{
    const quint64 gen = m_gen;
    QTimer::singleShot(m_pause, this, [this, gen, fn = std::move(fn)] {
        if (gen == m_gen)
            fn();
    });
}

QNetworkReply *CoverFetcher::get(const QUrl &url, bool image)
{
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/kaiku-player)");
    req.setRawHeader("Accept", image ? "image/*" : "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy); // the archive hands out redirects
    req.setTransferTimeout(15000);
    m_reply = m_net.get(req);
    return m_reply;
}

void CoverFetcher::nextAlbum()
{
    if (m_status != QLatin1String("running"))
        return;
    if (m_index >= m_albums.size()) {
        QStringList parts;
        parts << tr("Covers found for %1 of %2 albums (%3 songs).").arg(m_saved).arg(m_total).arg(m_songs);
        if (m_notFound > 0)
            parts << tr("%1 had no cover to be found.").arg(m_notFound);
        if (m_failed > 0)
            parts << tr("%1 could not be fetched or written.").arg(m_failed);
        end(parts.join(QLatin1Char(' ')));
        return;
    }
    const Album &a = m_albums.at(m_index);
    // got a cover since the list was made: nothing to do
    bool needed = false;
    for (const QVariant &id : a.trackIds) {
        const Track t = m_lookup ? m_lookup(id.toLongLong()) : Track();
        if (t.isValid() && !t.hasCover)
            needed = true;
    }
    if (!needed) {
        settle(QStringLiteral("skipped"));
        return;
    }
    m_candidates.clear();
    m_candIndex = 0;
    m_searched = false;
    if (!a.releaseId.isEmpty()) {
        m_candidates << a.releaseId;
        tryCandidate();
    } else if (a.title.isEmpty()) {
        settle(QStringLiteral("missing")); // nothing to search for
    } else {
        search();
    }
}

void CoverFetcher::search()
{
    m_searched = true;
    const Album &a = m_albums.at(m_index);
    auto clean = [](QString s) { return s.remove(QLatin1Char('"')).remove(QLatin1Char('\\')); };
    QString q = QStringLiteral("release:\"%1\"").arg(clean(a.title));
    if (!a.artist.isEmpty())
        q += QStringLiteral(" AND artist:\"%1\"").arg(clean(a.artist));
    QUrl u(m_mb + QStringLiteral("/release"));
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("query"), q);
    uq.addQueryItem(QStringLiteral("limit"), QStringLiteral("5"));
    uq.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    u.setQuery(uq);
    const quint64 gen = m_gen;
    QNetworkReply *reply = get(u, false);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
        reply->deleteLater();
        if (gen != m_gen)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            requestFailed(reply->errorString());
            return;
        }
        m_failedInARow = 0;
        const QJsonArray rel = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("releases")).toArray();
        for (const QJsonValue &v : rel) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            if (!id.isEmpty() && o.value(QStringLiteral("score")).toInt() >= 90 && m_candidates.size() < 3 && !m_candidates.contains(id))
                m_candidates << id;
        }
        m_candIndex = 0;
        later([this] { tryCandidate(); });
    });
}

// the next release on the list: has the archive a front cover for it?
void CoverFetcher::tryCandidate()
{
    if (m_candIndex >= m_candidates.size()) {
        if (!m_searched && !m_albums.at(m_index).title.isEmpty())
            search(); // the remembered release had nothing: look for the album by name
        else
            settle(QStringLiteral("missing"));
        return;
    }
    const QString id = m_candidates.at(m_candIndex++);
    const quint64 gen = m_gen;
    QNetworkReply *reply = get(QUrl(m_caa + QStringLiteral("/release/") + id + QStringLiteral("/front-500")), true);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
        reply->deleteLater();
        if (gen != m_gen)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code == 404 || code == 403) {
            later([this] { tryCandidate(); });
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            requestFailed(reply->errorString());
            return;
        }
        m_failedInARow = 0;
        const QByteArray data = reply->readAll();
        const QImage img = QImage::fromData(data);
        if (img.isNull()) { // not a picture: the next release may have one
            later([this] { tryCandidate(); });
            return;
        }
        const bool png = data.startsWith("\x89PNG");
        const QString file = m_tmp.filePath(QStringLiteral("cover-%1.%2").arg(m_index).arg(png ? QStringLiteral("png") : QStringLiteral("jpg")));
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
            settle(QStringLiteral("failed"));
            return;
        }
        f.close();
        // only the songs that still lack a cover get it
        QVariantList ids;
        for (const QVariant &id : std::as_const(m_albums[m_index].trackIds)) {
            const Track t = m_lookup ? m_lookup(id.toLongLong()) : Track();
            if (t.isValid() && !t.hasCover)
                ids << id;
        }
        if (m_apply && !ids.isEmpty() && m_apply(ids, file)) {
            m_songs += int(ids.size());
            settle(QStringLiteral("saved"));
        } else {
            settle(QStringLiteral("failed"));
        }
        QFile::remove(file);
    });
}

void CoverFetcher::settle(const QString &outcome)
{
    if (outcome == QLatin1String("saved"))
        ++m_saved;
    else if (outcome == QLatin1String("missing"))
        ++m_notFound;
    else if (outcome == QLatin1String("failed"))
        ++m_failed;
    ++m_done;
    ++m_index;
    emit changed();
    if (outcome == QLatin1String("skipped")) {
        const quint64 gen = m_gen;
        QTimer::singleShot(0, this, [this, gen] {
            if (gen == m_gen)
                nextAlbum();
        });
    } else {
        later([this] { nextAlbum(); });
    }
}

void CoverFetcher::requestFailed(const QString &why)
{
    ++m_failedInARow;
    if (m_failedInARow >= 3) {
        ++m_failed;
        ++m_done;
        end(tr("Stopped: the server did not answer (%1). %2 albums got a cover.").arg(why).arg(m_saved));
        return;
    }
    settle(QStringLiteral("failed"));
}
