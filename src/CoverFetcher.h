#pragma once

#include "Track.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <functional>

class QNetworkReply;

// Finds front covers for albums whose songs have none: MusicBrainz is asked for the album (its release
// id is used when the files remember it), the Cover Art Archive supplies the picture, and the picture is
// written into the songs of that album that have no cover. It is what the "No cover" health list
// offers. One album at a time, spaced out; only the album title and artist leave the computer.
class CoverFetcher : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)   // idle | running | done
    Q_PROPERTY(int done READ done NOTIFY changed)           // albums dealt with
    Q_PROPERTY(int total READ total NOTIFY changed)         // albums
    Q_PROPERTY(int saved READ saved NOTIFY changed)         // albums that got a cover
    Q_PROPERTY(int songs READ songs NOTIFY changed)         // songs that got it
    Q_PROPERTY(int notFound READ notFound NOTIFY changed)
    Q_PROPERTY(int failed READ failed NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed) // the summary once done

public:
    explicit CoverFetcher(QObject *parent = nullptr);

    void setTrackLookup(std::function<Track(qint64)> lookup) { m_lookup = std::move(lookup); }
    // Writes the picture (a file path) into those songs; true when it worked.
    void setApply(std::function<bool(const QVariantList &, const QString &)> apply) { m_apply = std::move(apply); }
    // Tests point these at a fake server. The defaults come from KAIKU_MUSICBRAINZ_URL / KAIKU_COVERART_URL.
    void setBaseUrls(const QString &musicbrainz, const QString &coverArt)
    {
        m_mb = musicbrainz;
        m_caa = coverArt;
    }
    void setPause(int ms) { m_pause = ms; }

    QString status() const { return m_status; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    int saved() const { return m_saved; }
    int songs() const { return m_songs; }
    int notFound() const { return m_notFound; }
    int failed() const { return m_failed; }
    QString message() const { return m_message; }

public slots:
    void start(const QVariantList &trackIds);
    void cancel();

signals:
    void changed();
    void finished();

private:
    struct Album {
        QString title, artist;
        QString releaseId;     // remembered by the files, or ""
        QVariantList trackIds; // the songs without a cover
    };
    void nextAlbum();
    void search();
    void tryCandidate();
    void settle(const QString &outcome);
    void requestFailed(const QString &why);
    void end(const QString &message);
    void later(std::function<void()> fn);
    QNetworkReply *get(const QUrl &url, bool image);

    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    std::function<Track(qint64)> m_lookup;
    std::function<bool(const QVariantList &, const QString &)> m_apply;
    QString m_mb, m_caa;
    int m_pause = 1100;
    QTemporaryDir m_tmp;

    QVector<Album> m_albums;
    int m_index = 0;
    QStringList m_candidates;
    int m_candIndex = 0;
    bool m_searched = false;
    QString m_status = QStringLiteral("idle");
    int m_done = 0, m_total = 0, m_saved = 0, m_songs = 0, m_notFound = 0, m_failed = 0, m_failedInARow = 0;
    quint64 m_gen = 0;
    QString m_message;
};
