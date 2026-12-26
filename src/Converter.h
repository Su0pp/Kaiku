#pragma once

#include "AudioConvert.h"

#include <QHash>
#include <QObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <memory>
#include <optional>

class Library;

// Converts songs of the library (the context property converter), either into another folder or in place of the
// originals, and holds the settings that sending music uses as well.
class Converter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool checked READ checked NOTIFY availableChanged)     // it is known whether there is an ffmpeg
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString hint READ hint NOTIFY availableChanged)        // what is missing
    // the settings
    Q_PROPERTY(QString format READ format WRITE setFormat NOTIFY optionsChanged) // opus | mp3
    Q_PROPERTY(int kbps READ kbps WRITE setKbps NOTIFY optionsChanged)
    Q_PROPERTY(bool lossy READ lossy WRITE setLossy NOTIFY optionsChanged)       // compressed songs as well
    Q_PROPERTY(bool whenSending READ whenSending WRITE setWhenSending NOTIFY optionsChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY optionsChanged) // for copies
    Q_PROPERTY(QString summary READ summary NOTIFY optionsChanged)               // "Opus, 128 kbps"
    // what is going on
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(int done READ done NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)

public:
    explicit Converter(Library *library, QObject *parent = nullptr);
    ~Converter() override;

    bool checked() const { return m_checked; }
    bool available() const { return m_available; }
    QString hint() const;
    QString format() const { return m_options.format; }
    void setFormat(const QString &format);
    int kbps() const { return m_options.kbps; }
    void setKbps(int kbps);
    bool lossy() const { return m_options.lossy; }
    void setLossy(bool on);
    bool whenSending() const { return m_whenSending; }
    void setWhenSending(bool on);
    QString folder() const;
    void setFolder(const QString &folder);
    QString summary() const;
    ConvertOptions options() const { return m_options; }
    // for SyncService: what to do with music on its way, if anything
    std::optional<ConvertOptions> sendOptions() const { return m_whenSending ? std::optional(m_options) : std::nullopt; }

    bool running() const { return m_total > 0; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    QString current() const { return m_current; }

    Q_INVOKABLE void setFolderUrl(const QUrl &url); // from a folder dialog

    // Looks for ffmpeg (again); the answer comes with availableChanged().
    Q_INVOKABLE void check(bool again = false);
    // {convert, skip, compressed, before, after}: how many songs would be converted and how many left as they are, and how
    // many of those only because they are compressed already (setLossy() takes them in); the bytes of the ones that would be
    // converted, before and about after.
    Q_INVOKABLE QVariantMap plan(const QVariantList &trackIds) const;
    // Bytes that go over the network for these songs, with whenSending as it is.
    Q_INVOKABLE double sendSize(const QVariantList &trackIds) const;
    // replace: the new files take the place of the old ones, which go to the trash. Else: copies in `folder`, with the
    // folders as they are in the library, and the lyrics files and covers.
    Q_INVOKABLE void start(const QVariantList &trackIds, bool replace);
    Q_INVOKABLE void stop();

signals:
    void availableChanged();
    void optionsChanged();
    void changed();
    // failed: [{title, error}]
    void finished(const QString &message, bool ok, const QVariantList &failed);

private:
    struct Task {
        qint64 id = 0;
        QString title, source, target;
        qint64 before = 0;
    };
    struct Outcome {
        QString part, error;
        qint64 after = 0;
    };
    void startNext();
    void outcome(int turn, const Task &t, const Outcome &o);
    void swapReady();
    void endIfDone();
    void save();

    Library *m_library;
    ConvertOptions m_options;
    bool m_whenSending = false;
    QString m_folder;
    bool m_checked = false, m_checking = false, m_available = false;

    bool m_replace = false;
    QVector<Task> m_tasks;
    int m_next = 0, m_active = 0, m_done = 0, m_total = 0, m_ok = 0, m_turn = 0;
    qint64 m_before = 0, m_after = 0;
    bool m_stopped = false;
    QString m_current;
    QVariantList m_failed;
    struct Ready { Task task; Outcome outcome; };
    QVector<Ready> m_ready; // replace: converted, and waiting to be put in place
    QTimer m_swap;
    AudioConvert::Cancel m_cancel;
    std::shared_ptr<QTemporaryDir> m_temp;
};
