#pragma once

#include <QObject>
#include <QStringList>

// Something other than a yt-dlp program in PATH that runs yt-dlp for the Downloader. On Android there is no
// yt-dlp executable to start: the youtubedl-android library (Python + yt-dlp + ffmpeg inside the APK) runs it
// through Java (YtDlpAndroid). The Downloader gives it the same command line a desktop run would get and
// feeds the lines it reports to the same parser.
class DownloadRunner : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    virtual bool available() const = 0;
    virtual bool ffmpegAvailable() const = 0;
    // Why it is not available, in words (empty when it is).
    virtual QString problem() const { return {}; }
    // Starts yt-dlp with `args` (the last one is the link); results come back as signals, tagged with `id`.
    virtual void start(qint64 id, const QStringList &args) = 0;
    virtual void cancel(qint64 id) = 0;
    // yt-dlp breaks when sites change, so the bundled copy can be replaced by the newest release.
    virtual bool canUpdate() const { return false; }
    virtual void update() {}

signals:
    // One line of yt-dlp's output.
    void line(qint64 id, const QString &text);
    // yt-dlp ended: 0 = success; `error` is its last error message, if any.
    void finished(qint64 id, int exitCode, const QString &error);
    void updated(bool ok, const QString &message);
};
