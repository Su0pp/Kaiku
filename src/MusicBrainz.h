#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QNetworkReply;

// Looks songs up on MusicBrainz (and the Cover Art Archive) so the tag editor can offer what they
// know next to what the files say. Only on demand: nothing is sent until search() is called, and
// only the artist, album, title and number of songs you typed or tagged go out. Requests are
// spaced out (MusicBrainz asks for at most one per second).
//
//   search({artist, album, title}) -> status "searching" -> "results" (candidates) | "error"
//   openRelease(mbid)              -> status "loading"   -> "release" (release) | "error"
//   pair(trackIds)                 -> which of your files is which track of the release
class MusicBrainz : public QObject
{
    Q_OBJECT
    // idle | searching | results | loading | release | error
    Q_PROPERTY(QString status READ status NOTIFY changed)
    // [{mbid, title, artist, year, date, country, trackCount, score}], best first
    Q_PROPERTY(QVariantList candidates READ candidates NOTIFY changed)
    // {mbid, title, albumArtist, year, genre, trackCount, hasCover, releaseGroupId,
    //  tracks: [{disc, position, title, artist, lengthMs, recordingId}]}
    Q_PROPERTY(QVariantMap release READ release NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // the front cover of the open release once downloaded: a file path ("" = none yet)
    Q_PROPERTY(QString coverFile READ coverFile NOTIFY coverChanged)
    // none | loading | ready | missing
    Q_PROPERTY(QString coverStatus READ coverStatus NOTIFY coverChanged)
    // "Identify by sound" needs fpcalc (Chromaprint) and an AcoustID application key
    Q_PROPERTY(bool soundReady READ soundReady NOTIFY soundChanged)
    Q_PROPERTY(QString soundHint READ soundHint NOTIFY soundChanged) // what is missing, "" when ready

public:
    explicit MusicBrainz(const QString &cacheDir, QObject *parent = nullptr);

    QString status() const { return m_status; }
    QVariantList candidates() const { return m_candidates; }
    QVariantMap release() const { return m_release; }
    QString error() const { return m_error; }
    QString coverFile() const { return m_coverFile; }
    QString coverStatus() const { return m_coverStatus; }

    // The app gives the songs by id (QML can only pass ids).
    void setTrackLookup(std::function<Track(qint64)> lookup) { m_lookup = std::move(lookup); }
    // Tests point these at a fake server and switch the spacing off.
    void setBaseUrls(const QString &musicbrainz, const QString &coverArt)
    {
        m_base = musicbrainz;
        m_coverBase = coverArt;
    }
    void setMinInterval(int ms) { m_interval = ms; }
    // Whether openRelease() also downloads the front cover (it does unless told otherwise).
    void setCoversWanted(bool on) { m_coversWanted = on; }
    // After status "error": the HTTP status, 0 = no connection.
    int errorCode() const { return m_errorCode; }

    // The one-request-a-second clock of the whole app, for others that ask MusicBrainz (ArtistPictures):
    // how long to wait before the next request, and "one is going out now".
    static int waitFor(int interval)
    {
        return s_sinceLast.isValid() ? int(qMax<qint64>(0, interval - s_sinceLast.elapsed())) : 0;
    }
    static void noteRequest() { s_sinceLast.start(); }

    // For comparing names: lower case, no accents, punctuation as single spaces.
    static QString normalized(const QString &s);

    bool soundReady() const;
    QString soundHint() const;
    QString fpcalcPath() const;
    void setAcoustidKey(const QString &key);
    void setAcoustidUrl(const QString &url) { m_acoustidBase = url; }

public slots:
    void search(const QVariantMap &query);
    void openRelease(const QString &mbid);
    void reset();
    // fpcalc may have been installed since last looked: ask again
    void recheckSound() { emit soundChanged(); }
    // Looks the songs up by how they sound: up to three of them are fingerprinted with fpcalc and
    // looked up on AcoustID; the releases they are on come back as candidates, the ones most of
    // your songs are on first ({..., viaSound: true, hits: n}). Only the fingerprints leave the computer.
    void identify(const QVariantList &trackIds);
    // Your songs against the open release: [{trackId, fileTitle, fileArtist, fileTrackNo, fileDiscNo,
    // matched, mbTitle, mbArtist, mbTrackNo, mbDisc, mbLengthMs, mbRecordingId}] in the order of the files
    // (disc, track number, title).
    QVariantList pair(const QVariantList &trackIds) const;

signals:
    void changed();
    void coverChanged();
    void soundChanged();

private:
    struct Pending {
        QNetworkRequest request;
        quint64 gen;
        std::function<void(const QByteArray &)> onOk;
        std::function<void(int code)> onFail;
        bool isCover = false;
    };
    void enqueue(QUrl url, bool cover, std::function<void(const QByteArray &)> onOk, std::function<void(int)> onFail);
    void pump();
    void setStatus(const QString &status, const QString &error = {});
    void fetchCover(const QString &mbid);
    void nextFingerprint();
    void finishIdentify();
    QUrl apiUrl(const QString &path, const QList<QPair<QString, QString>> &q) const;

    QString m_cacheDir;
    QString m_base;
    QString m_coverBase;
    QString m_acoustidBase;
    QString m_acoustidKey;
    // identify(): the files still to fingerprint, and what the lookups found so far
    struct Found {
        QVariantMap candidate;
        int hits = 0;
        double score = 0;
    };
    QStringList m_idFiles;
    int m_idTotal = 0;
    QMap<QString, Found> m_idFound;
    QPointer<QProcess> m_idProcess;
    int m_interval = 1100;
    std::function<Track(qint64)> m_lookup;
    QNetworkAccessManager m_net;
    QQueue<Pending> m_queue;
    QPointer<QNetworkReply> m_reply;
    // shared: the one-per-second limit is for the whole app, and the search window and BulkMatcher both ask
    static inline QElapsedTimer s_sinceLast;
    bool m_coversWanted = true;
    int m_errorCode = 0;
    QTimer m_timer;
    bool m_busy = false;
    quint64 m_gen = 0;

    QString m_status = QStringLiteral("idle");
    QString m_error;
    QVariantList m_candidates;
    QVariantMap m_release;
    QString m_coverFile;
    QString m_coverStatus = QStringLiteral("none");
};
