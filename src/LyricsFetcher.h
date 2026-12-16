#pragma once

#include "Track.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <functional>

class QNetworkReply;

// Looks up lyrics on LRCLIB for a list of songs, one after the other, and saves what it finds next to
// the songs (a .lrc, or a .lyricsfile.yaml when the lyrics have word timings). It is what the
// "No local lyrics" health list offers. Songs that have lyrics of their own by now are skipped, an
// existing usable file is never overwritten, and songs LRCLIB calls instrumental are only counted.
class LyricsFetcher : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)   // idle | running | done
    Q_PROPERTY(int done READ done NOTIFY changed)           // songs dealt with
    Q_PROPERTY(int total READ total NOTIFY changed)
    Q_PROPERTY(int saved READ saved NOTIFY changed)         // songs that got a file
    Q_PROPERTY(int notFound READ notFound NOTIFY changed)
    Q_PROPERTY(int instrumental READ instrumental NOTIFY changed)
    Q_PROPERTY(int failed READ failed NOTIFY changed)       // could not be asked or written
    Q_PROPERTY(QString message READ message NOTIFY changed) // the summary once done

public:
    explicit LyricsFetcher(QObject *parent = nullptr);

    void setTrackLookup(std::function<Track(qint64)> lookup) { m_lookup = std::move(lookup); }
    // Tests point this at a fake server. The default comes from KAIKU_LRCLIB_URL.
    void setBaseUrl(const QString &url) { m_base = url; }
    void setPause(int ms) { m_pause = ms; } // between two songs (be gentle with the server)

    QString status() const { return m_status; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    int saved() const { return m_saved; }
    int notFound() const { return m_notFound; }
    int instrumental() const { return m_instrumental; }
    int failed() const { return m_failed; }
    QString message() const { return m_message; }
    QStringList instrumentalIds() const; // (for the summary) songs LRCLIB says have no words

    void start(const QVector<Track> &tracks);

public slots:
    void start(const QVariantList &trackIds);
    void cancel();

signals:
    void changed();
    // The run is over (also when it was cancelled): some files may have been written.
    void finished();

private:
    void next();
    void get(const Track &t);
    void search(const Track &t);
    void save(const Track &t, const QString &text, const QString &lyricsfile);
    void settle(const QString &outcome); // "saved" | "missing" | "instrumental" | "failed"
    void requestFailed(const QString &why);
    void end(const QString &message);
    QNetworkReply *request(const QString &path, const QList<QPair<QString, QString>> &query);

    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    std::function<Track(qint64)> m_lookup;
    QString m_base;
    int m_pause = 150;

    QVector<Track> m_tracks;
    int m_index = 0;
    QString m_status = QStringLiteral("idle");
    int m_done = 0, m_total = 0, m_saved = 0, m_notFound = 0, m_instrumental = 0, m_failed = 0;
    int m_failedInARow = 0;
    quint64 m_gen = 0;
    QString m_message;
    QList<qint64> m_instrumentalIds;
};
