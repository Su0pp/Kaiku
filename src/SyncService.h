#pragma once

#include "AudioConvert.h"
#include "SyncCompare.h"
#include "SyncMerge.h"

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTcpServer>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>
#include <functional>
#include <optional>

class Library;
class SyncSession;

// Keeps plays, favorites, playlists and a few smaller things the same on your devices, over the home network and nothing else: no
// account, no server. Off until it is turned on in Settings; while it is off nothing listens and nothing is sent.
//
//   finding    A device asks "who is there?" (UDP, a broadcast plus the addresses it knows) and the others answer
//              with their name and a revision: a hash that changes when there is something new to sync.
//   pairing    One device shows a code, it is typed on the other, and both keep a key made from it.
//   syncing    Over TCP, sealed with that key (SyncChannel). Always the same one of the two merges and keeps the
//              base (see SyncMerge): the computer if there is a phone, else the one with the smaller id.
//              The base is only saved once the other side has said that it took its changes over, so a connection
//              that breaks anywhere leaves both sides in a state the next sync can carry on from.
//
// Music files are not synced, but can be sent from one to the other (SyncTransfer), over the same kind of connection.
//
// Two libraries can also be compared (SyncCompare): both send the list of their songs, nothing else.
//
// And one device can control what the other plays (DeviceRemote). That connection stays open while it is used, beside the
// others; this class only carries its messages.
//
// Automatic syncs start when a paired device answers with a revision that was not there after the last sync.
class SyncService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(QString deviceName READ deviceName WRITE setDeviceName NOTIFY changed)
    // [{id, name, paired, online, syncing, last (ms since epoch, 0 = never), summary, error}], paired ones first
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    // is there a device music could be sent to?
    Q_PROPERTY(bool hasPaired READ hasPaired NOTIFY changed)
    // Music on its way: {active, sending, name, waiting, songs, songsDone, bytes, bytesDone, current, had}
    Q_PROPERTY(QVariantMap transfer READ transfer NOTIFY transferChanged)
    // where music from other devices goes: one of the library's folders (or something in one)
    Q_PROPERTY(QString musicFolder READ musicFolder WRITE setMusicFolder NOTIFY changed)
    // may paired devices see and control what is played here? (see DeviceRemote)
    Q_PROPERTY(bool remoteAllowed READ remoteAllowed WRITE setRemoteAllowed NOTIFY changed)
    // the code to type on the other device, empty while none is shown
    Q_PROPERTY(QString code READ code NOTIFY changed)
    // the id of the device being paired with right now
    Q_PROPERTY(QString pairingWith READ pairingWith NOTIFY changed)
    // this device's addresses in the home network
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY changed)
    // something is wrong with this device's side (no port free), else empty
    Q_PROPERTY(QString problem READ problem NOTIFY changed)

public:
    static constexpr quint16 kPort = 47817; // UDP and TCP

    SyncService(Library *library, const QString &dataDir, QObject *parent = nullptr);
    ~SyncService() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString deviceName() const { return m_name; }
    void setDeviceName(const QString &name);
    QVariantList devices() const;
    QString code() const;
    QString pairingWith() const { return m_pairingWith; }
    QStringList addresses() const;
    QString problem() const { return m_problem; }

    bool hasPaired() const { return m_enabled && !m_peers.isEmpty(); }
    QVariantMap transfer() const;
    QString musicFolder() const;
    void setMusicFolder(const QString &folder);
    // Sends songs with their lyrics files and covers. What the other device has already is left out.
    Q_INVOKABLE void sendMusic(const QString &deviceId, const QVariantList &trackIds);
    // Asks the other device for songs of its library (its ids). The connection goes from here to there, like everything
    // else this device asks for, so it works behind a firewall that lets nothing in.
    void getMusic(const QString &deviceId, const QVector<qint64> &theirIds);
    struct SongPair { qint64 mine = 0, theirs = 0; };
    // Lyrics files only, for songs both have: `there` from this device to the other, `here` the other way.
    void fillLyrics(const QString &deviceId, const QVector<SongPair> &there, const QVector<SongPair> &here);
    // Ends with compared() or compareFailed().
    void compareWith(const QString &deviceId);
    Q_INVOKABLE void stopTransfer();

    bool remoteAllowed() const { return m_remoteAllowed; }
    void setRemoteAllowed(bool on);
    bool isMobile() const { return m_mobile; }
    // The one connection from here to another device's player. Returns why it cannot be tried, or empty: then
    // remoteOpened() or remoteClosed() follows. search: look around for the device if it is not there.
    QString openRemote(const QString &deviceId, bool search);
    // why songs cannot be played there now, or empty (it looks around for the device then)
    QString playProblem(const QString &deviceId) { return notNow(deviceId, &Seen::play); }
    void closeRemote();
    void tellRemote(const QJsonObject &message);
    void tellVisitor(int visitor, const QJsonObject &message);
    // The spellings corrected by hand are the lyrics' business, not the library's: how to get and change them.
    struct Spellings {
        std::function<QHash<QString, QString>()> get;
        std::function<bool()> known;
        std::function<bool(const QHash<QString, QString> &)> apply;
    };
    // Should music be made smaller on its way? The settings of the device that asks for the transfer count, also when it is
    // the other one that sends (and converts).
    using SendOptions = std::function<std::optional<ConvertOptions>()>;
    void setSendOptions(SendOptions o) { m_sendOptions = std::move(o); }
    std::optional<ConvertOptions> sendOptions() const { return m_sendOptions ? m_sendOptions() : std::nullopt; }

    void setSpellings(Spellings s) { m_spellings = std::move(s); }

    Q_INVOKABLE void showCode();
    Q_INVOKABLE void hideCode();
    Q_INVOKABLE void pair(const QString &deviceId, const QString &code);
    Q_INVOKABLE void syncNow(const QString &deviceId);
    Q_INVOKABLE void forget(const QString &deviceId);
    // Asks around. thorough: also asks every address of the home network one by one, which finds devices when
    // broadcasts are not passed on or a firewall drops the answers to them.
    Q_INVOKABLE void look(bool thorough = true);
    // Asks one address ("192.168.1.20", or with ":port").
    Q_INVOKABLE bool askAddress(const QString &address);

    // for tests
    QString deviceId() const { return m_id; }
    quint16 udpPort() const { return m_udp ? m_udp->localPort() : 0; }
    void setPort(quint16 port) { m_port = port; } // before it is enabled; 0 = any
    void setMobile(bool on) { m_mobile = on; }
    void setQuiet(bool on) { m_quiet = on; }      // no broadcasts, only askAddress()

signals:
    void changed();
    void compared(const QString &deviceId, const QVector<CompareSong> &mine, const QVector<CompareSong> &theirs);
    void compareFailed(const QString &deviceId, const QString &message);
    void transferChanged();
    // it begins to arrive, or is about to leave
    void transferStarted(const QString &name, bool sending, int songs);
    // ok = false: message says why. (Not sent for what was stopped on this device.)
    void transferFinished(const QString &name, bool sending, bool ok, const QString &message);
    void paired(const QString &name);
    void pairingFailed(const QString &message);
    // asked = started with "Sync now" on this device
    void synced(const QString &name, const QString &summary, bool asked);
    void syncFailed(const QString &name, const QString &message, bool asked);

    void remoteOpened();
    void remoteClosed(const QString &message); // not after closeRemote()
    void remoteHeard(const QJsonObject &message);
    // the other way round: devices that control this one
    void visitorCame(int visitor, const QString &name);
    void visitorLeft(int visitor);
    void visitorHeard(int visitor, const QJsonObject &message);

public slots:
    void changedHere(); // something that is synced has changed

private:
    friend class SyncSession;
    struct Peer { // a paired device
        QString id, name;
        QByteArray key;
        QString address;    // where it was last
        quint16 port = 0;   // UDP
        qint64 last = 0;
        QString lastMine, lastTheirs; // the revisions after the last sync
        QString summary, error;
        qint64 retryAt = 0; // automatic syncs wait after a failure
        int failures = 0;
    };
    struct Seen { // a device that answered
        QString name;
        QHostAddress address;
        quint16 udpPort = 0, tcpPort = 0;
        QString revision;
        qint64 at = 0;
        bool music = false; // its Kaiku can be sent music
        bool convert = false; // and it takes songs whose size is only about right beforehand
        bool remote = false;  // and controlled
        bool play = false;    // and given songs to play
        bool compare = false; // and compared with, and asked for music
    };
    struct Job { // music to send or to get
        QString id;
        QVector<qint64> tracks;     // ids of the side that sends
        int tries = 0;
        bool get = false;
        bool lyricsOnly = false;
        std::optional<ConvertOptions> convert;
        QVector<qint64> partners;   // lyricsOnly: ids of the side that receives
    };

    void start();
    void stop();
    void load();
    void save() const;
    QString baseFile(const QString &peerId) const;
    void readDatagrams();
    void send(const char *what, const QHostAddress &to, quint16 port);
    QString revision();
    SyncState state() const;
    bool apply(const SyncChanges &c, SyncMerge::Made *made);
    // a reason why nothing can be done with this device now, or empty
    QString notNow(const QString &deviceId, bool Seen::*can, bool search = true);
    void dropVisitors(const QString &deviceId); // empty = all
    void addJobs(const QVector<Job> &jobs);
    void startJob();
    void startCompare();
    void transferMoved(bool now);
    void maybeSync(const QString &id);
    void connectTo(const QString &id, const QString &mode, bool asked);
    void accept();
    void finished(SyncSession *s); // the session is over, whatever happened
    Peer *peer(const QString &id);
    bool mergesHere(const QString &otherId, bool otherMobile) const;

    Library *m_library;
    QString m_dataDir;
    bool m_enabled = false;
    bool m_mobile = false;
    bool m_quiet = false;
    quint16 m_port = kPort;
    QString m_id, m_name, m_problem;
    QVector<Peer> m_peers;
    QHash<QString, Seen> m_seen;
    QString m_code;
    int m_codeTries = 0;
    QString m_codeTyped, m_pairingWith;
    QUdpSocket *m_udp = nullptr;
    QTcpServer *m_server = nullptr;
    SyncSession *m_session = nullptr; // one at a time
    SyncSession *m_remote = nullptr;       // from here to another device's player
    QHash<int, SyncSession *> m_visitors; // from other devices to this one's
    int m_lastVisitor = 0;
    bool m_remoteAllowed = true;
    Spellings m_spellings;
    SendOptions m_sendOptions;
    QVector<Job> m_jobs; // one after the other
    QString m_compareId;
    int m_compareTries = 0;
    QString m_musicFolder;
    QVariantMap m_transfer;
    QTimer m_transferTimer;
    QTimer m_beat, m_settle, m_codeTimer;
    QString m_revision; // empty = has to be computed
};
