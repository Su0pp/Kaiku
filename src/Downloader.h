#pragma once

#include <QAbstractListModel>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QUrl>
#include <QVector>

class DownloadRunner;

// Downloads audio from links with yt-dlp (https://github.com/yt-dlp/yt-dlp), which has to
// be installed (ffmpeg too, for the conversion and for tags / thumbnails). It is the model
// of the Downloads page, newest download first, and it holds the few yt-dlp options Kaiku
// offers. Finished downloads are remembered between runs.
//
// KAIKU_YTDLP names the program to run instead of the `yt-dlp` found in PATH.
class Downloader : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString outputDir READ outputDir WRITE setOutputDir NOTIFY optionsChanged)
    // best | mp3 | m4a | opus | flac | vorbis | aac | wav | alac
    Q_PROPERTY(QString audioFormat READ audioFormat WRITE setAudioFormat NOTIFY optionsChanged)
    Q_PROPERTY(bool embedMetadata READ embedMetadata WRITE setEmbedMetadata NOTIFY optionsChanged)
    Q_PROPERTY(bool embedThumbnail READ embedThumbnail WRITE setEmbedThumbnail NOTIFY optionsChanged)
    Q_PROPERTY(bool writeThumbnail READ writeThumbnail WRITE setWriteThumbnail NOTIFY optionsChanged)
    // yt-dlp / ffmpeg were found (checked when the page is shown, see check())
    Q_PROPERTY(bool available READ available NOTIFY toolsChanged)
    Q_PROPERTY(bool ffmpegAvailable READ ffmpegAvailable NOTIFY toolsChanged)
    // yt-dlp comes with Kaiku and can be replaced by the newest release: Android (see DownloadRunner), and the
    // Flatpak, which has a program for it next to yt-dlp (kaiku-ytdlp-update)
    Q_PROPERTY(bool canUpdate READ canUpdate NOTIFY toolsChanged)
    Q_PROPERTY(bool updating READ updating NOTIFY updatingChanged)
    // why yt-dlp is not available, when the runner knows
    Q_PROPERTY(QString toolProblem READ toolProblem NOTIFY toolsChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeChanged)
    Q_PROPERTY(int finishedCount READ finishedCount NOTIFY activeChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        UrlRole,
        TitleRole,
        StateRole,    // queued | downloading | processing | done | failed | cancelled
        ProgressRole, // 0..1, -1 while unknown
        DetailRole,   // "45% · 1.2MiB/s · ETA 00:10", "Done", the error, ...
        PathRole,     // the file, once known
    };

    // What goes into the yt-dlp command line.
    struct Options {
        QString outputDir;
        QString audioFormat = QStringLiteral("mp3");
        bool embedMetadata = true;
        bool embedThumbnail = true;
        bool writeThumbnail = false;
    };

    // `dataDir` keeps downloads.json; `defaultDir` is where files go until the user picks a folder.
    explicit Downloader(const QString &dataDir, const QString &defaultDir, QObject *parent = nullptr);
    ~Downloader() override;

    static QStringList audioFormats();
    // The yt-dlp arguments for one link.
    static QStringList buildArgs(const Options &options, const QString &url);
    static QString findYtDlp();
    static QString findUpdater();
    // The links in a pasted text (whitespace separated, http / https only).
    static QStringList parseLinks(const QString &text);

    QString outputDir() const { return m_options.outputDir; }
    QString audioFormat() const { return m_options.audioFormat; }
    bool embedMetadata() const { return m_options.embedMetadata; }
    bool embedThumbnail() const { return m_options.embedThumbnail; }
    bool writeThumbnail() const { return m_options.writeThumbnail; }
    void setOutputDir(const QString &dir);
    void setAudioFormat(const QString &format);
    void setEmbedMetadata(bool on);
    void setEmbedThumbnail(bool on);
    void setWriteThumbnail(bool on);
    const Options &options() const { return m_options; }

    bool available() const { return m_available; }
    bool ffmpegAvailable() const { return m_ffmpeg; }
    int activeCount() const;
    int finishedCount() const;

    // Runs yt-dlp through `runner` instead of starting a program (Android; tests). Not owned.
    void setRunner(DownloadRunner *runner);
    bool canUpdate() const;
    bool updating() const { return m_updating; }
    QString toolProblem() const;
    Q_INVOKABLE void updateTool();

    // Looks for yt-dlp and ffmpeg again (the user may have just installed them).
    Q_INVOKABLE void check();
    // The folder picker's answer (a file:// URL).
    Q_INVOKABLE void setOutputUrl(const QUrl &url);
    // Queues every link in `text`; returns how many there were (0: nothing that looks like a link).
    Q_INVOKABLE int add(const QString &text);
    Q_INVOKABLE void cancel(qint64 id);
    Q_INVOKABLE void retry(qint64 id);
    // Takes a finished / failed / cancelled download off the list (the file stays).
    Q_INVOKABLE void remove(qint64 id);
    Q_INVOKABLE void clearFinished();
    // Opens the folder of a finished download in the file manager.
    Q_INVOKABLE void showInFolder(qint64 id);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void optionsChanged();
    void toolsChanged();
    void updatingChanged();
    // updateTool() is over: whether it worked, and what to tell the user
    void updateFinished(bool ok, const QString &message);
    void activeChanged();
    void countChanged();
    // A download is done; the library should look at `outputDir` again.
    void downloaded(const QString &path);
    // A download failed: its title and why.
    void failed(const QString &title, const QString &reason);

private:
    struct Job {
        qint64 id = 0;
        qint64 seq = 0; // the order links were pasted in: lower starts first
        QString url;
        QString title;
        QString state = QStringLiteral("queued");
        qreal progress = -1;
        QString detail;
        QString path;
        QString lastError;
        int item = 0;  // "item 2 of 5" while a playlist downloads
        int items = 0;
        bool cancelled = false;
        QProcess *proc = nullptr;
        bool external = false; // running in the DownloadRunner
        QByteArray buffer;
    };

    int rowOf(qint64 id) const;
    void changed(int row);
    void startNext();
    void start(int row);
    void readOutput(qint64 id);
    void handleLine(Job &job, const QString &line);
    void finish(qint64 id, int exitCode, QProcess::ExitStatus status, bool crashed);
    void runnerLine(qint64 id, const QString &text);
    void runnerFinished(qint64 id, int exitCode, const QString &error);
    void load();
    void save() const;
    void saveOptions() const;
    static constexpr int kMaxRunning = 2;
    static constexpr int kMaxKept = 200;

    QString m_dataDir;
    Options m_options;
    QVector<Job> m_jobs; // newest first
    qint64 m_nextId = 1;
    qint64 m_nextSeq = 1;
    bool m_available = false;
    bool m_ffmpeg = false;
    QPointer<DownloadRunner> m_runner; // not owned: may be gone first when the app closes
    bool m_updating = false;
};
