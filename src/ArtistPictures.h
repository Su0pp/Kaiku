#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class Library;
class QNetworkReply;

// Pictures of artists. The first of these that there is:
//   chosen     picked by you for this artist
//   folder     artist.jpg (.jpeg, .png, .webp) in the artist's folder, or "<artist's name>.jpg" next to or above the songs
//   fanart     from fanart.tv, if an API key is set
//   wikimedia  the photo Wikidata has for the artist, from Wikimedia Commons (with its author and licence)
// and else the pages show an album cover, as before.
//
// Nothing is looked up online unless that is turned on. MusicBrainz says who an artist is: through a release the songs
// are matched to if there is one, which is certain, else by the name, and then only if just one artist has it.
class ArtistPictures : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed) // goes up whenever a picture may be another one
    Q_PROPERTY(bool online READ online WRITE setOnline NOTIFY settingsChanged)
    Q_PROPERTY(QString fanartKey READ fanartKey WRITE setFanartKey NOTIFY settingsChanged)
    Q_PROPERTY(QString keyProblem READ keyProblem NOTIFY statusChanged) // fanart.tv did not take the key
    // looking up all artists
    Q_PROPERTY(bool running READ running NOTIFY statusChanged)
    Q_PROPERTY(int done READ done NOTIFY statusChanged)
    Q_PROPERTY(int total READ total NOTIFY statusChanged)
    Q_PROPERTY(int found READ found NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged)
    // the artist being looked up right now
    Q_PROPERTY(QString current READ current NOTIFY statusChanged)

public:
    ArtistPictures(Library *library, const QString &dataDir, QObject *parent = nullptr);
    ~ArtistPictures() override;

    int revision() const { return m_revision; }
    bool online() const { return m_online; }
    void setOnline(bool on);
    QString fanartKey() const { return m_fanartKey; }
    void setFanartKey(const QString &key);
    QString keyProblem() const { return m_keyProblem; }
    bool running() const { return m_running; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    int found() const { return m_found; }
    QString message() const { return m_message; }
    QString current() const { return m_job.name; }

    // For the "cover" image provider: "file-<path>-<version>", or "" if there is no picture.
    Q_INVOKABLE QString imageId(const QString &artist) const;
    // {source: "" | chosen | folder | fanart | wikimedia, credit, page, looked: was it looked for online}
    Q_INVOKABLE QVariantMap info(const QString &artist) const;
    // How many artists fetchAll() would ask about.
    Q_INVOKABLE int missing() const;

    // tests
    void setBaseUrls(const QString &musicBrainz, const QString &wikidata, const QString &commons, const QString &fanart);
    void setMinInterval(int ms) { m_interval = ms; }

public slots:
    // The picture in that file (a url from the file dialog); "" or what went wrong.
    QString choose(const QString &artist, const QString &file);
    // Back to an album cover, and it is not looked up again by itself.
    void remove(const QString &artist);
    // Looks online now, whether or not it was tried before.
    void look(const QString &artist);
    // An artist's page was opened: looks online if that is on and was not tried yet.
    void visit(const QString &artist);
    void fetchAll();
    void stop();
    void scanFolders();

signals:
    void changed();
    void settingsChanged();
    void statusChanged();
    void looked(const QString &artist, bool found, const QString &message); // the end of look()

private:
    struct Record {
        QString source; // chosen | fanart | wikimedia, "" = none
        QString credit, page;
        qint64 version = 0; // of the file
        qint64 lookedAt = 0;
        bool hidden = false; // remove(): not even the folder's picture
        QString mbid;
    };
    struct FolderPicture {
        QString path;
        qint64 version = 0;
    };
    struct Job {
        QString name;
        bool asked = false; // through look()
        bool counted = false; // one of fetchAll()'s
        QStringList releases;
        QString mbid;
    };

    QString fileFor(const QString &artist) const;
    bool store(const QString &artist, const QByteArray &data, Record r);
    void load();
    void save();
    void bump();
    void enqueue(const QString &artist, bool asked);
    void next();
    void byRelease();
    void byName();
    void known();
    void askFanart();
    void askWikidata();
    void askCommons(const QString &file);
    void download(const QUrl &url, Record r, std::function<void()> otherwise);
    void finish(bool found, const QString &message = {});
    void failed(int code);
    void get(const QUrl &url, bool musicBrainz, std::function<void(int code, const QByteArray &)> then);

    Library *m_library;
    QString m_dir;
    QHash<QString, Record> m_records;
    QHash<QString, FolderPicture> m_folders;
    int m_revision = 0;
    bool m_online = false;
    QString m_fanartKey, m_keyProblem;
    QTimer m_saveTimer, m_bumpTimer;
    bool m_scanning = false, m_scanAgain = false;

    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    QString m_mb, m_wikidata, m_commons, m_fanart;
    int m_interval = 1100;
    QQueue<Job> m_queue;
    Job m_job;
    quint64 m_gen = 0;
    bool m_running = false;
    int m_done = 0, m_total = 0, m_found = 0, m_failedInARow = 0;
    QString m_message;
};
