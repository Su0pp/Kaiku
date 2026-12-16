#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include "Track.h"

class Library;

// Measures how loud songs are (with ffmpeg's EBU R128 meter) and writes ReplayGain tags into the
// files, so volume levelling has something to work with. Songs are measured one by one in the
// background; an album is always done as a whole, because its gain depends on all of its songs.
//
// Gains are against -18 LUFS, the ReplayGain 2.0 reference. The album loudness is the energy
// average of the songs weighted by their length (the usual shortcut; the gating of a true album
// measurement is not repeated).
class ReplayGainScanner : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)   // idle | running | done
    Q_PROPERTY(int done READ done NOTIFY progressChanged)         // songs measured
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged) // what happened, for the user
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString hint READ hint NOTIFY availableChanged)

public:
    explicit ReplayGainScanner(Library *library, QObject *parent = nullptr);

    QString status() const { return m_status; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    QString message() const { return m_message; }
    bool available() const { return !m_ffmpeg.isEmpty(); }
    QString hint() const;

    // ffmpeg for tests and odd installs (also KAIKU_FFMPEG)
    void setFfmpeg(const QString &path);

    // The loudness of the album from its songs: [{lufs, durationMs}] -> LUFS.
    static double albumLoudness(const QVector<QPair<double, qint64>> &songs);
    // "-3.20 dB" from a loudness in LUFS (reference -18 LUFS).
    static QString gainText(double lufs);
    // Pulls the integrated loudness (LUFS) and the true peak (dBFS) out of ffmpeg's ebur128 summary.
    static bool parseSummary(const QString &text, double *lufs, double *peakDb);

public slots:
    // Starts on the albums these songs belong to. With onlyMissing, albums whose songs all have a
    // track and an album gain already are left alone.
    void start(const QVariantList &trackIds, bool onlyMissing);
    // the whole library
    void startAll(bool onlyMissing);
    void cancel();
    void recheck();

signals:
    void statusChanged();
    void progressChanged();
    void availableChanged();
    // after the tags were written
    void finished(int albums, int songs, int failed);

private:
    struct Measured {
        double lufs = 0;
        double peakDb = -100;
        bool ok = false;
    };
    struct Album {
        QVector<Track> songs;
        QVector<Measured> results;
    };

    void next();
    void finishAlbum();
    void finishAll();
    void setStatus(const QString &status, const QString &message = QString());

    Library *m_library;
    QString m_ffmpeg;
    bool m_forced = false;
    QString m_status = QStringLiteral("idle");
    QString m_message;
    QVector<Album> m_albums;
    int m_album = 0;
    int m_song = 0;
    int m_done = 0;
    int m_total = 0;
    int m_failed = 0;
    int m_written = 0;
    int m_albumsDone = 0;
    bool m_cancel = false;
    QProcess *m_proc = nullptr;
};
