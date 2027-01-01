#include "SyncService.h"

#include "Library.h"
#include "SyncKeys.h"
#include "SyncTransfer.h"
#include "TrackModel.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSaveFile>
#include <QSysInfo>
#include <QSslPreSharedKeyAuthenticator>
#include <QSslSocket>
#include <QUuid>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QtEndian>
#include <algorithm>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {

constexpr int kVersion = 2; // 2: TLS
constexpr int kBeatMs = 60000;
constexpr qint64 kOnlineMs = 150000;     // two missed answers and a bit
constexpr int kSettleMs = 8000;          // after the last change here, before telling the others
constexpr int kCodeMs = 10 * 60000;
constexpr int kCodeTries = 5;
constexpr int kSilenceMs = 20000;        // a connection that says nothing for this long is dropped
constexpr int kRemotePingMs = 6000;       // (a remote control may be quiet for long)
constexpr quint32 kMaxGreeting = 4096;   // before the other side has shown that it has the key
constexpr quint32 kMaxFrame = 64 * 1024 * 1024;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

QString defaultName()
{
#ifdef Q_OS_ANDROID
    const QString model = QJniObject::getStaticObjectField<jstring>("android/os/Build", "MODEL").toString();
    if (!model.isEmpty())
        return model;
#endif
    const QString host = QSysInfo::machineHostName();
    return host.isEmpty() ? QStringLiteral("Kaiku") : host;
}

struct Net {
    QHostAddress address, broadcast;
};

// The home network's side of this device: no loopback, no containers, bridges or VPNs.
QVector<Net> networks()
{
    QVector<Net> out;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        const auto f = i.flags();
        if (!(f & QNetworkInterface::IsUp) || !(f & QNetworkInterface::IsRunning) || (f & QNetworkInterface::IsLoopBack)
            || (f & QNetworkInterface::IsPointToPoint))
            continue;
        const QString n = i.name();
        if (n.startsWith(QLatin1String("docker")) || n.startsWith(QLatin1String("veth")) || n.startsWith(QLatin1String("br-"))
            || n.startsWith(QLatin1String("virbr")) || n.startsWith(QLatin1String("rmnet")) || n.startsWith(QLatin1String("ccmni")))
            continue; // (the last two: mobile data)
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                out.append({e.ip(), e.broadcast()});
    }
    return out;
}

QString plural(int n, const QString &one, const QString &many)
{
    return n == 1 ? QStringLiteral("1 ") + one : QStringLiteral("%1 ").arg(n) + many;
}

QJsonObject countsOf(const SyncChanges &c)
{
    return {{QStringLiteral("plays"), int(c.plays.size())},
            {QStringLiteral("favorites"), int(c.heart.size() + c.unheart.size())},
            {QStringLiteral("playlists"), int(c.lists.size() + c.dropLists.size())},
            {QStringLiteral("smart"), int(c.smart.size() + c.dropSmart.size())},
            {QStringLiteral("marks"), int(c.mark.size() + c.unmark.size())},
            {QStringLiteral("spellings"), int(c.roman.size())}};
}

QString countsText(const QJsonObject &c)
{
    QStringList parts;
    if (const int n = c.value(QStringLiteral("plays")).toInt())
        parts << plural(n, SyncService::tr("play"), SyncService::tr("plays"));
    if (const int n = c.value(QStringLiteral("favorites")).toInt())
        parts << plural(n, SyncService::tr("favorite"), SyncService::tr("favorites"));
    if (const int n = c.value(QStringLiteral("playlists")).toInt())
        parts << plural(n, SyncService::tr("playlist"), SyncService::tr("playlists"));
    if (const int n = c.value(QStringLiteral("smart")).toInt())
        parts << plural(n, SyncService::tr("smart playlist"), SyncService::tr("smart playlists"));
    if (const int n = c.value(QStringLiteral("marks")).toInt())
        parts << plural(n, SyncService::tr("instrumental mark"), SyncService::tr("instrumental marks"));
    if (const int n = c.value(QStringLiteral("spellings")).toInt())
        parts << plural(n, SyncService::tr("corrected spelling"), SyncService::tr("corrected spellings"));
    return parts.join(QStringLiteral(", "));
}

QString summaryText(const QJsonObject &got, const QJsonObject &sent, int shared)
{
    if (shared == 0)
        return SyncService::tr("The two libraries have no songs in common");
    const QString in = countsText(got), out = countsText(sent);
    QStringList parts;
    if (!in.isEmpty())
        parts << SyncService::tr("received %1").arg(in);
    if (!out.isEmpty())
        parts << SyncService::tr("sent %1").arg(out);
    if (parts.isEmpty())
        parts << SyncService::tr("everything was the same already");
    QString s = parts.join(QStringLiteral(" · "));
    s[0] = s.at(0).toUpper();
    return s;
}

// Hands out sockets that can switch to TLS.
class SyncServer : public QTcpServer
{
public:
    using QTcpServer::QTcpServer;

protected:
    void incomingConnection(qintptr descriptor) override
    {
        auto *socket = new QSslSocket(this);
        if (socket->setSocketDescriptor(descriptor))
            addPendingConnection(socket);
        else
            delete socket;
    }
};

QByteArray json(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

} // namespace

// One connection, from the greeting to the end. The caller (outgoing) and the answerer run the same code.
class SyncSession : public QObject
{
public:
    enum class End { Ok, Failed, Retry }; // Retry = nothing wrong, try again soon

    SyncSession(SyncService *service, QSslSocket *socket, bool outgoing)
        : QObject(service), m_outgoing(outgoing), m_s(service), m_socket(socket)
    {
        socket->setParent(this);
        m_silence.setSingleShot(true);
        m_silence.setInterval(kSilenceMs);
        connect(&m_silence, &QTimer::timeout, this, [this] { fail(SyncService::tr("The other device does not answer")); });
        connect(socket, &QSslSocket::readyRead, this, [this] { read(); });
        connect(socket, &QSslSocket::connected, this, [this] { greet(); });
        connect(socket, &QSslSocket::encryptedBytesWritten, this, [this] {
            if (!m_transfer || !sends())
                return;
            m_silence.start(); // (the other side takes it, if only silently)
            m_transfer->more();
        });
        socket->setSslConfiguration(SyncKeys::tls());
        connect(socket, &QSslSocket::preSharedKeyAuthenticationRequired, this, [this](QSslPreSharedKeyAuthenticator *a) {
            a->setIdentity("kaiku"); // (who it is has been said in the greeting)
            a->setPreSharedKey(m_key);
        });
        connect(socket, &QSslSocket::encrypted, this, [this] { secured(); });
        connect(socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
            if (e == QAbstractSocket::SslHandshakeFailedError) {
                QTimer::singleShot(0, this, [this] { wrongKey(); }); // (TLS still has to tell the other side)
                return;
            }
            read(); // what came before it closed
            fail(e == QAbstractSocket::ConnectionRefusedError || e == QAbstractSocket::HostNotFoundError || e == QAbstractSocket::NetworkError
                     ? SyncService::tr("The other device cannot be reached")
                     : SyncService::tr("The connection was lost"));
        });
        m_silence.start();
    }

    void call(const QString &id, const QString &mode, const QHostAddress &address, quint16 port)
    {
        m_peerId = id;
        m_mode = mode;
        m_socket->connectToHost(address, port);
    }

    // The other device called at the same time and its call goes on: this one goes away without a word.
    void giveWay()
    {
        end(End::Retry, QString());
    }

    bool moves() const { return m_mode == QLatin1String("send") || m_mode == QLatin1String("get"); }
    // Does the music go from here to there?
    bool sends() const { return (m_mode == QLatin1String("send")) == m_outgoing; }

    bool remote() const { return m_mode == QLatin1String("remote"); }

    // Mode "remote": whatever DeviceRemote has to say.
    void tell(const QJsonObject &message)
    {
        if (!m_over && m_trusted)
            say(message, "m");
    }
    // Hung up on this side.
    void hangUp() { end(End::Failed, QString()); }

    // Stopped by hand on this side.
    void stopTransfer()
    {
        say({}, "stop");
        m_socket->flush();
        end(End::Failed, QString());
    }

    QString m_peerId, m_peerName, m_mode, m_message, m_codeTyped;
    SyncTransfer *m_transfer = nullptr; // modes "send" and "get"
    SyncService::Job m_job;             // outgoing "send" and "get"
    QVector<CompareSong> m_mine, m_theirs; // mode "compare"
    bool m_asked = false;
    bool m_outgoing;
    bool m_greeted = false; // the other side has answered
    int m_visitor = 0;      // mode "remote", incoming: its number, once it has shown the key
    End m_result = End::Failed;

private:
    void greet()
    {
        QJsonObject o{{QStringLiteral("kaiku"), QStringLiteral("sync")},
                      {QStringLiteral("v"), kVersion},
                      {QStringLiteral("mode"), m_mode},
                      {QStringLiteral("id"), m_s->m_id},
                      {QStringLiteral("name"), m_s->m_name},
                      {QStringLiteral("mobile"), m_s->m_mobile},
                      {QStringLiteral("nonce"), QString::fromLatin1(SyncKeys::randomBytes(SyncKeys::kNonceSize).toBase64())}};
        const QByteArray mine = json(o);
        m_greetings += mine;
        write('H', mine);
    }

    void write(char type, const QByteArray &payload)
    {
        QByteArray head(5, Qt::Uninitialized);
        qToBigEndian(quint32(payload.size()), head.data());
        head[4] = type;
        m_socket->write(head);
        m_socket->write(payload);
    }

    void say(QJsonObject o, const char *what)
    {
        o.insert(QStringLiteral("t"), QLatin1String(what));
        write('S', qCompress(json(o)));
    }

    void read()
    {
        // (a few at a time: a song arriving must not keep the window from being drawn)
        for (int n = 0; !m_over && m_socket->bytesAvailable() >= 5; ++n) {
            if (n == 6) {
                QTimer::singleShot(0, this, [this] { read(); });
                return;
            }
            const QByteArray head = m_socket->peek(5);
            const quint32 size = qFromBigEndian<quint32>(head.constData());
            if (size > (m_trusted ? kMaxFrame : kMaxGreeting)) {
                fail(SyncService::tr("The other device sent something unexpected"));
                return;
            }
            m_silence.start(); // (a long message arrives in pieces)
            if (m_socket->bytesAvailable() < qint64(size) + 5) {
                if (m_socket->readBufferSize() > 0 && m_socket->readBufferSize() < qint64(size) + 5)
                    m_socket->setReadBufferSize(qint64(size) + 5);
                return;
            }
            m_socket->skip(5);
            frame(head.at(4), m_socket->read(size));
        }
    }

    void frame(char type, const QByteArray &payload)
    {
        if (type == 'E') {
            refused(QString::fromLatin1(payload));
        } else if (type == 'H' && !m_greeted) {
            greeting(payload);
        } else if (type == 'F' && m_trusted && m_transfer) {
            if (payload.isEmpty())
                fail(SyncService::tr("The other device sent something unexpected"));
            else
                m_transfer->data(payload);
        } else if (type == 'S' && m_trusted) {
            const QJsonObject o = QJsonDocument::fromJson(qUncompress(payload)).object();
            if (m_mode == QLatin1String("pair"))
                pairing(o);
            else if (moves())
                sending(o);
            else if (m_mode == QLatin1String("compare"))
                comparing(o);
            else if (remote())
                controlling(o);
            else
                syncing(o);
        } else {
            fail(SyncService::tr("The other device sent something unexpected"));
        }
    }

    void refuse(const char *why)
    {
        write('E', why);
        m_socket->flush();
    }

    void refused(const QString &why)
    {
        if (why == QLatin1String("busy"))
            end(End::Retry, SyncService::tr("The other device is busy, trying again soon"));
        else if (why == QLatin1String("nocode"))
            fail(SyncService::tr("The other device is not showing a code. Press “Show a code” there first"));
        else if (why == QLatin1String("code"))
            fail(SyncService::tr("That is not the code the other device shows"));
        else if (why == QLatin1String("unknown") || why == QLatin1String("key"))
            fail(SyncService::tr("The other device is not paired with this one any more. Forget it here and pair again"));
        else if (why == QLatin1String("off"))
            fail(SyncService::tr("Control from other devices is turned off there (Settings, Sync)"));
        else if (why == QLatin1String("version"))
            fail(SyncService::tr("One of the two devices has an older Kaiku that syncs differently. Update it"));
        else
            fail(SyncService::tr("The other device refused"));
    }

    void greeting(const QByteArray &payload)
    {
        const QJsonObject o = QJsonDocument::fromJson(payload).object();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (o.value(QStringLiteral("kaiku")).toString() != QLatin1String("sync") || id.isEmpty()) {
            fail(SyncService::tr("The other device sent something unexpected"));
            return;
        }
        if (o.value(QStringLiteral("v")).toInt() != kVersion) {
            refuse("version");
            refused(QStringLiteral("version"));
            return;
        }
        m_peerName = o.value(QStringLiteral("name")).toString().left(60);
        const bool mobile = o.value(QStringLiteral("mobile")).toBool();
        QByteArray key;
        if (m_outgoing) {
            if (id != m_peerId) {
                fail(SyncService::tr("Another device answered"));
                return;
            }
            m_greetings += payload;
        } else {
            m_peerId = id;
            m_mode = o.value(QStringLiteral("mode")).toString();
            const char *no = nullptr;
            if (m_mode == QLatin1String("pair"))
                no = m_s->m_code.isEmpty() ? "nocode" : nullptr;
            else
                no = m_s->peer(id) ? nullptr : "unknown";
            // (a remote control stays connected for as long as it is used: beside everything else, not instead of it)
            if (!no && remote() && !m_s->m_remoteAllowed)
                no = "off";
            if (!no && !remote() && m_mode != QLatin1String("pair") && m_s->m_library->scanning())
                no = "busy";
            if (!no && !remote() && m_s->m_session) {
                // both called at once: the call of the device with the smaller id goes on
                SyncSession *other = m_s->m_session;
                if (other->m_outgoing && !other->m_trusted && other->m_peerId == id && id < m_s->m_id)
                    other->giveWay();
                else
                    no = "busy";
            }
            if (no) {
                refuse(no);
                end(End::Retry, QString());
                return;
            }
            if (!remote()) {
                m_s->m_session = this;
                emit m_s->changed();
            }
            m_greetings = payload;
            greet();
        }
        m_greeted = true;
        if (m_mode == QLatin1String("pair")) {
            key = SyncKeys::keyFromCode(m_outgoing ? m_codeTyped : m_s->m_code, m_greetings);
            m_longTerm = SyncKeys::longTermKey(key);
        } else if (const SyncService::Peer *p = m_s->peer(id)) {
            key = p->key;
        }
        if (key.size() != SyncKeys::kKeySize) { // (forgotten while it was calling)
            fail(SyncService::tr("The other device could not prove that it is paired. Forget it and pair again"));
            return;
        }
        m_key = SyncKeys::connectionKey(key, m_greetings);
        m_merging = m_s->mergesHere(id, mobile);
        if (m_socket->bytesAvailable() > 0) { // the greeting is all that may come in the open
            fail(SyncService::tr("The other device sent something unexpected"));
            return;
        }
        if (m_outgoing)
            m_socket->startClientEncryption();
        else
            m_socket->startServerEncryption();
    }

    // The handshake is done: the other side has the key, and from here on nobody else can read or change anything.
    void secured()
    {
        if (!SyncKeys::proven(*m_socket)) {
            fail(SyncService::tr("The other device sent something unexpected"));
            return;
        }
        m_trusted = true;
        m_silence.start();
        if (m_outgoing) {
            say({}, "hi");
            if (m_mode == QLatin1String("sync") && !m_merging)
                sendState();
        }
    }

    void wrongKey()
    {
        const bool pairing = m_mode == QLatin1String("pair");
        if (m_outgoing)
            refused(pairing ? QStringLiteral("code") : QStringLiteral("key"));
        else if (pairing)
            wrongCode();
        else
            fail(SyncService::tr("The other device could not prove that it is paired. Forget it and pair again"));
    }

    // ---- pairing -----------------------------------------------------------

    void wrongCode()
    {
        if (++m_s->m_codeTries >= kCodeTries) { // somebody is guessing: a new one
            m_s->m_codeTries = 0;
            m_s->m_code = SyncKeys::newCode();
        }
        end(End::Retry, QString());
    }

    void pairing(const QJsonObject &o)
    {
        const QString t = o.value(QStringLiteral("t")).toString();
        if (!m_outgoing && t == QLatin1String("hi")) {
            say({}, "paired");
        } else if (m_outgoing && t == QLatin1String("paired")) {
            keep();
            say({}, "ok");
            m_socket->flush();
            end(End::Ok, QString());
        } else if (!m_outgoing && t == QLatin1String("ok")) {
            keep();
            m_s->m_code.clear();
            m_s->m_codeTimer.stop();
            end(End::Ok, QString());
        }
    }

    void keep()
    {
        SyncService::Peer p;
        if (SyncService::Peer *old = m_s->peer(m_peerId)) {
            p = *old;
            m_s->m_peers.removeIf([this](const SyncService::Peer &x) { return x.id == m_peerId; });
        }
        p.id = m_peerId;
        p.name = m_peerName;
        p.key = m_longTerm;
        p.lastMine.clear();
        p.error.clear();
        p.failures = 0;
        p.retryAt = 0;
        p.address = QHostAddress(m_socket->peerAddress().toIPv4Address()).toString();
        p.port = m_s->m_seen.value(m_peerId).udpPort;
        m_s->m_peers.append(p);
        m_s->save();
    }

    // ---- music -------------------------------------------------------------

    void sending(const QJsonObject &o)
    {
        if (o.value(QStringLiteral("t")).toString() == QLatin1String("hi")) {
            if (m_transfer)
                return;
            m_transfer = new SyncTransfer(m_s->m_library,
                                          {[this](const QJsonObject &x, const char *what) { say(x, what); },
                                           [this](const QByteArray &bytes) { write('F', bytes); },
                                           // (not encrypted yet, and encrypted but not sent yet)
                                           [this] { return m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite(); }},
                                          sends(), this);
            connect(m_transfer, &SyncTransfer::progressed, this, [this] { m_s->transferMoved(false); });
            connect(m_transfer, &SyncTransfer::finished, this, [this](bool ok, const QString &message) {
                m_socket->flush();
                end(ok ? End::Ok : End::Failed, message);
            });
            if (!sends()) {
                // what does not fit waits at the sender, not in this device's memory
                m_socket->setReadBufferSize(4 * 1024 * 1024);
                m_transfer->setFolder(m_s->musicFolder());
            }
            if (!m_outgoing)
                say({}, "hi");
            else if (sends())
                m_transfer->offer(m_job.tracks, m_job.lyricsOnly, m_job.partners, m_job.convert);
            else
                say({{QStringLiteral("songs"), numbers(m_job.tracks)}, {QStringLiteral("lyricsOnly"), m_job.lyricsOnly},
                     {QStringLiteral("partners"), numbers(m_job.partners)},
                     {QStringLiteral("convert"), m_job.convert ? QJsonValue(m_job.convert->toJson()) : QJsonValue()}}, "please");
        } else if (o.value(QStringLiteral("t")).toString() == QLatin1String("please")) {
            if (m_transfer && !m_outgoing && sends())
                m_transfer->offer(numbersFrom(o.value(QStringLiteral("songs"))), o.value(QStringLiteral("lyricsOnly")).toBool(),
                                  numbersFrom(o.value(QStringLiteral("partners"))),
                                  o.value(QStringLiteral("convert")).isObject() ? std::optional(ConvertOptions::fromJson(o.value(QStringLiteral("convert")).toObject())) : std::nullopt);
        } else if (m_transfer) {
            const bool began = m_transfer->progress().value(QStringLiteral("started")).toBool();
            m_transfer->message(o);
            const QVariantMap now = m_over ? QVariantMap() : m_transfer->progress();
            if (!began && now.value(QStringLiteral("started")).toBool() && now.value(QStringLiteral("songs")).toInt() > 0) {
                m_s->transferMoved(true);
                emit m_s->transferStarted(m_peerName, sends(), now.value(QStringLiteral("songs")).toInt());
            }
        }
    }

    static QJsonArray numbers(const QVector<qint64> &v)
    {
        QJsonArray a;
        for (qint64 n : v)
            a.append(double(n));
        return a;
    }

    static QVector<qint64> numbersFrom(const QJsonValue &v)
    {
        QVector<qint64> out;
        for (const QJsonValue &n : v.toArray())
            out.append(qint64(n.toDouble()));
        return out;
    }

    // ---- the remote control ------------------------------------------------

    void controlling(const QJsonObject &o)
    {
        const QString t = o.value(QStringLiteral("t")).toString();
        if (t == QLatin1String("hi") && !m_ping.isActive()) {
            if (!m_outgoing)
                say({}, "hi");
            connect(&m_ping, &QTimer::timeout, this, [this] { say({}, "ping"); });
            m_ping.start(kRemotePingMs);
            if (m_outgoing) {
                emit m_s->remoteOpened();
            } else {
                m_visitor = ++m_s->m_lastVisitor;
                m_s->m_visitors.insert(m_visitor, this);
                emit m_s->visitorCame(m_visitor, m_peerName);
            }
        } else if (t == QLatin1String("m")) {
            if (m_outgoing)
                emit m_s->remoteHeard(o);
            else if (m_visitor)
                emit m_s->visitorHeard(m_visitor, o);
        }
    }

    // ---- comparing ---------------------------------------------------------

    void comparing(const QJsonObject &o)
    {
        const QString t = o.value(QStringLiteral("t")).toString();
        if (t == QLatin1String("hi") && !m_listing) {
            m_listing = true;
            if (!m_outgoing)
                say({}, "hi");
            // (looking for the lyrics files takes a moment, on a phone's storage above all)
            auto *w = new QFutureWatcher<QVector<CompareSong>>(this);
            connect(w, &QFutureWatcher<QVector<CompareSong>>::finished, this, [this, w] {
                w->deleteLater();
                if (m_over)
                    return;
                m_mine = w->result();
                m_listed = true;
                if (!m_outgoing)
                    say({{QStringLiteral("songs"), SyncCompare::toJson(m_mine)}}, "songs");
                compareEnd();
            });
            QVector<QPair<Track, QString>> songs; // with the path the other device gets to see
            for (const Track &x : m_s->m_library->tracks()->allTracks())
                songs.append({x, m_s->m_library->pathInLibrary(x.path)});
            w->setFuture(QtConcurrent::run([songs] { return SyncCompare::list(songs); }));
        } else if (t == QLatin1String("songs") && m_outgoing && !m_gotList) {
            m_theirs = SyncCompare::fromJson(o.value(QStringLiteral("songs")).toArray());
            m_gotList = true;
            compareEnd();
        } else if (t == QLatin1String("bye") && !m_outgoing) {
            end(End::Ok, QString());
        }
    }

    void compareEnd()
    {
        if (!m_outgoing || !m_listed || !m_gotList)
            return;
        say({}, "bye");
        m_socket->flush();
        end(End::Ok, QString());
    }

    // ---- syncing -----------------------------------------------------------

    void sendState()
    {
        const SyncState state = m_s->state();
        m_sentRevision = state.revision();
        say({{QStringLiteral("state"), state.toJson()}}, "state");
    }

    void syncing(const QJsonObject &o)
    {
        const QString t = o.value(QStringLiteral("t")).toString();
        if (t == QLatin1String("hi")) {
            // Answered in kind first: a long message is only accepted from a side that has shown it has the key,
            // and the state or the changes that come next are long.
            if (!m_outgoing) {
                say({}, "hi");
                if (!m_merging)
                    sendState();
            }
        } else if (t == QLatin1String("state") && m_merging && m_sentRevision.isEmpty()) {
            const SyncState mine = m_s->state();
            m_sentRevision = mine.revision();
            QFile f(m_s->baseFile(m_peerId));
            const QJsonObject base = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
            m_merged = SyncMerge::merge(mine, SyncState::fromJson(o.value(QStringLiteral("state")).toObject()), base);
            m_got = countsOf(m_merged.mine);
            m_sent = countsOf(m_merged.theirs);
            m_shared = m_merged.shared;
            say({{QStringLiteral("changes"), m_merged.theirs.toJson()}, {QStringLiteral("others"), m_got}, {QStringLiteral("shared"), m_shared}}, "changes");
        } else if (t == QLatin1String("changes") && !m_merging && !m_sentRevision.isEmpty()) {
            if (!unchanged())
                return;
            const SyncChanges c = SyncChanges::fromJson(o.value(QStringLiteral("changes")).toObject());
            m_got = countsOf(c);
            m_sent = o.value(QStringLiteral("others")).toObject();
            m_shared = o.value(QStringLiteral("shared")).toInt();
            SyncMerge::Made made;
            if (!m_s->apply(c, &made)) {
                fail(SyncService::tr("The changes could not be saved here"));
                return;
            }
            say({{QStringLiteral("made"), SyncMerge::madeToJson(made)}, {QStringLiteral("revision"), m_s->revision()}}, "done");
        } else if (t == QLatin1String("done") && m_merging) {
            // the other side has everything: now this side, and only then the base
            if (!unchanged())
                return;
            SyncMerge::Made made;
            if (!m_s->apply(m_merged.mine, &made)) {
                fail(SyncService::tr("The changes could not be saved here"));
                return;
            }
            const QJsonObject base = SyncMerge::finishBase(m_merged.base, made, SyncMerge::madeFromJson(o.value(QStringLiteral("made")).toObject()));
            QSaveFile f(m_s->baseFile(m_peerId));
            if (!f.open(QIODevice::WriteOnly) || f.write(json(base)) < 0 || !f.commit()) {
                fail(SyncService::tr("The changes could not be saved here"));
                return;
            }
            say({{QStringLiteral("revision"), m_s->revision()}}, "bye");
            m_socket->flush();
            success(o.value(QStringLiteral("revision")).toString());
        } else if (t == QLatin1String("bye") && !m_merging) {
            success(o.value(QStringLiteral("revision")).toString());
        }
    }

    // A heart given while the devices were talking: start over, or it would be taken for removed.
    bool unchanged()
    {
        if (m_s->state().revision() == m_sentRevision)
            return true;
        refuse("busy");
        end(End::Retry, SyncService::tr("Something changed meanwhile, trying again soon"));
        return false;
    }

    void success(const QString &theirRevision)
    {
        if (SyncService::Peer *p = m_s->peer(m_peerId)) {
            p->name = m_peerName;
            p->last = nowMs();
            p->lastMine = m_s->revision();
            p->lastTheirs = theirRevision;
            p->summary = summaryText(m_got, m_sent, m_shared);
            m_message = p->summary;
            const auto seen = m_s->m_seen.find(m_peerId);
            if (seen != m_s->m_seen.end()) {
                seen->revision = theirRevision;
                seen->at = nowMs();
            }
        }
        end(End::Ok, m_message);
    }

    // ---- the end -----------------------------------------------------------

    void fail(const QString &message) { end(End::Failed, message); }

    void end(End how, const QString &message)
    {
        if (m_over)
            return;
        m_over = true;
        m_result = how;
        m_message = message;
        m_silence.stop();
        m_ping.stop();
        m_socket->disconnect(this);
        m_socket->disconnectFromHost(); // sends what is still waiting first
        m_s->finished(this);
        QTimer::singleShot(2000, this, &QObject::deleteLater);
    }

    SyncService *m_s;
    QSslSocket *m_socket;
    QTimer m_silence, m_ping;
    QByteArray m_greetings, m_longTerm, m_key;
    bool m_trusted = false; // it has shown that it has the key
    bool m_merging = false;
    bool m_over = false;
    bool m_listing = false, m_listed = false, m_gotList = false; // comparing
    QString m_sentRevision;
    SyncMerge::Result m_merged;
    QJsonObject m_got, m_sent;
    int m_shared = 0;
};

// ---------------------------------------------------------------------------

SyncService::SyncService(Library *library, const QString &dataDir, QObject *parent)
    : QObject(parent), m_library(library), m_dataDir(dataDir)
{
#ifdef Q_OS_ANDROID
    m_mobile = true;
#endif
    load();

    m_beat.setInterval(kBeatMs);
    connect(&m_beat, &QTimer::timeout, this, [this] {
        const auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
        if (m_mobile && app && app->applicationState() != Qt::ApplicationActive)
            return; // saves the battery; the computer asks too
        look(false);
        emit changed(); // who is still there
    });
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, [this] { look(false); });
    m_codeTimer.setSingleShot(true);
    m_codeTimer.setInterval(kCodeMs);
    connect(&m_codeTimer, &QTimer::timeout, this, &SyncService::hideCode);

    connect(m_library, &Library::favoritesChanged, this, &SyncService::changedHere);
    connect(m_library, &Library::playlistsChanged, this, &SyncService::changedHere);
    connect(m_library, &Library::statsChanged, this, &SyncService::changedHere);
    connect(m_library, &Library::scanFinished, this, &SyncService::changedHere);
    connect(m_library, &Library::smartChanged, this, &SyncService::changedHere);
    connect(m_library, &Library::instrumentalChanged, this, &SyncService::changedHere);
    connect(m_library, &Library::foldersChanged, this, &SyncService::changed); // musicFolder
    m_transferTimer.setSingleShot(true);
    m_transferTimer.setInterval(150);
    connect(&m_transferTimer, &QTimer::timeout, this, [this] { transferMoved(true); });
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
            if (m_mobile && m_enabled && s == Qt::ApplicationActive)
                look(false);
        });
    }
    if (m_enabled)
        start();
}

SyncService::~SyncService()
{
    stop();
}

void SyncService::load()
{
    QFile f(m_dataDir + QStringLiteral("/sync.json"));
    QJsonObject o;
    if (f.open(QIODevice::ReadOnly))
        o = QJsonDocument::fromJson(f.readAll()).object();
    m_id = o.value(QStringLiteral("id")).toString();
    if (m_id.isEmpty())
        m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_name = o.value(QStringLiteral("name")).toString();
    if (m_name.isEmpty())
        m_name = defaultName();
    m_enabled = o.value(QStringLiteral("enabled")).toBool();
    m_musicFolder = o.value(QStringLiteral("musicFolder")).toString();
    m_remoteAllowed = o.value(QStringLiteral("remote")).toBool(true);
    for (const QJsonValue &v : o.value(QStringLiteral("devices")).toArray()) {
        const QJsonObject d = v.toObject();
        Peer p;
        p.id = d.value(QStringLiteral("id")).toString();
        p.name = d.value(QStringLiteral("name")).toString();
        p.key = QByteArray::fromBase64(d.value(QStringLiteral("key")).toString().toLatin1());
        p.address = d.value(QStringLiteral("address")).toString();
        p.port = quint16(d.value(QStringLiteral("port")).toInt());
        p.last = qint64(d.value(QStringLiteral("last")).toDouble());
        p.lastMine = d.value(QStringLiteral("lastMine")).toString();
        p.lastTheirs = d.value(QStringLiteral("lastTheirs")).toString();
        p.summary = d.value(QStringLiteral("summary")).toString();
        if (!p.id.isEmpty() && p.key.size() == SyncKeys::kKeySize)
            m_peers.append(p);
    }
}

void SyncService::save() const
{
    QJsonArray devices;
    for (const Peer &p : m_peers)
        devices.append(QJsonObject{{QStringLiteral("id"), p.id},
                                   {QStringLiteral("name"), p.name},
                                   {QStringLiteral("key"), QString::fromLatin1(p.key.toBase64())},
                                   {QStringLiteral("address"), p.address},
                                   {QStringLiteral("port"), int(p.port)},
                                   {QStringLiteral("last"), double(p.last)},
                                   {QStringLiteral("lastMine"), p.lastMine},
                                   {QStringLiteral("lastTheirs"), p.lastTheirs},
                                   {QStringLiteral("summary"), p.summary}});
    QDir().mkpath(m_dataDir);
    QSaveFile f(m_dataDir + QStringLiteral("/sync.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner); // it holds the keys
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("id"), m_id},
                                      {QStringLiteral("name"), m_name},
                                      {QStringLiteral("enabled"), m_enabled},
                                      {QStringLiteral("musicFolder"), m_musicFolder},
                                      {QStringLiteral("remote"), m_remoteAllowed},
                                      {QStringLiteral("devices"), devices}})
                .toJson());
    f.commit();
}

QString SyncService::baseFile(const QString &peerId) const
{
    QString safe;
    for (QChar c : peerId)
        if (c.isLetterOrNumber() || c == QLatin1Char('-'))
            safe += c;
    return m_dataDir + QStringLiteral("/sync-") + safe.left(64) + QStringLiteral(".json");
}

void SyncService::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    save();
    if (on)
        start();
    else
        stop();
    emit changed();
}

void SyncService::setDeviceName(const QString &name)
{
    const QString clean = name.simplified().left(60);
    const QString now = clean.isEmpty() ? defaultName() : clean;
    if (now == m_name)
        return;
    m_name = now;
    save();
    emit changed();
}

void SyncService::start()
{
    m_problem.clear();
    if (!SyncKeys::usable()) {
        m_problem = tr("Syncing needs OpenSSL with support for shared keys (PSK), which was not found on this system");
        return;
    }
    m_server = new SyncServer(this);
    // the well-known port, so that it can be allowed in a firewall; any other if it is taken
    if (!m_server->listen(QHostAddress::AnyIPv4, m_port) && !m_server->listen(QHostAddress::AnyIPv4, 0))
        m_problem = tr("Other devices cannot connect to this one: %1").arg(m_server->errorString());
    connect(m_server, &QTcpServer::newConnection, this, &SyncService::accept);
    m_udp = new QUdpSocket(this);
    if (!m_udp->bind(QHostAddress::AnyIPv4, m_port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)
        && !m_udp->bind(QHostAddress::AnyIPv4, 0))
        m_problem = tr("Other devices cannot find this one: %1").arg(m_udp->errorString());
    connect(m_udp, &QUdpSocket::readyRead, this, &SyncService::readDatagrams);
    m_beat.start();
    QTimer::singleShot(0, this, [this] {
        if (m_enabled)
            look(m_peers.isEmpty());
    });
}

void SyncService::stop()
{
    m_beat.stop();
    m_settle.stop();
    m_codeTimer.stop();
    m_code.clear();
    m_pairingWith.clear();
    m_session = nullptr;
    m_jobs.clear();
    if (!m_compareId.isEmpty())
        emit compareFailed(std::exchange(m_compareId, QString()), tr("Sync is turned off"));
    m_transferTimer.stop();
    m_transfer.clear();
    emit transferChanged();
    closeRemote();
    dropVisitors(QString());
    const QObjectList all = children();
    for (QObject *o : all)
        if (auto *s = dynamic_cast<SyncSession *>(o))
            delete s;
    delete m_server;
    m_server = nullptr;
    delete m_udp;
    m_udp = nullptr;
    m_seen.clear();
}

SyncService::Peer *SyncService::peer(const QString &id)
{
    for (Peer &p : m_peers)
        if (p.id == id)
            return &p;
    return nullptr;
}

bool SyncService::mergesHere(const QString &otherId, bool otherMobile) const
{
    return m_mobile != otherMobile ? otherMobile : m_id < otherId;
}

QVariantList SyncService::devices() const
{
    QVariantList out;
    const auto online = [this](const QString &id) {
        const auto s = m_seen.constFind(id);
        return s != m_seen.cend() && nowMs() - s->at < kOnlineMs;
    };
    for (const Peer &p : m_peers) {
        out << QVariantMap{{QStringLiteral("id"), p.id},
                           {QStringLiteral("name"), p.name},
                           {QStringLiteral("paired"), true},
                           {QStringLiteral("online"), online(p.id)},
                           {QStringLiteral("syncing"), m_session && m_session->m_peerId == p.id && m_session->m_mode == QLatin1String("sync")},
                           {QStringLiteral("last"), p.last},
                           {QStringLiteral("summary"), p.summary},
                           {QStringLiteral("error"), p.error}};
    }
    QStringList others = m_seen.keys();
    std::sort(others.begin(), others.end(), [this](const QString &a, const QString &b) {
        const int c = m_seen.value(a).name.localeAwareCompare(m_seen.value(b).name);
        return c ? c < 0 : a < b;
    });
    for (const QString &id : std::as_const(others)) {
        const bool known = std::any_of(m_peers.cbegin(), m_peers.cend(), [&](const Peer &p) { return p.id == id; });
        if (known || !online(id))
            continue;
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("name"), m_seen.value(id).name},
                           {QStringLiteral("paired"), false},
                           {QStringLiteral("online"), true},
                           {QStringLiteral("syncing"), false},
                           {QStringLiteral("last"), 0},
                           {QStringLiteral("summary"), QString()},
                           {QStringLiteral("error"), QString()}};
    }
    return out;
}

QStringList SyncService::addresses() const
{
    QStringList out;
    if (!m_enabled)
        return out;
    for (const Net &n : networks())
        out << n.address.toString() + (m_udp && m_udp->localPort() != kPort ? QStringLiteral(":%1").arg(m_udp->localPort()) : QString());
    return out;
}

// ---------------------------------------------------------------------------
// finding each other
// ---------------------------------------------------------------------------

QString SyncService::revision()
{
    if (m_revision.isEmpty())
        m_revision = state().revision();
    return m_revision;
}

void SyncService::changedHere()
{
    m_revision.clear();
    if (m_enabled && !m_peers.isEmpty())
        m_settle.start();
}

void SyncService::send(const char *what, const QHostAddress &to, quint16 port)
{
    if (!m_udp || !m_server)
        return;
    const QJsonObject o{{QStringLiteral("kaiku"), QLatin1String(what)},
                        {QStringLiteral("v"), kVersion},
                        {QStringLiteral("id"), m_id},
                        {QStringLiteral("name"), m_name},
                        {QStringLiteral("port"), int(m_server->serverPort())},
                        {QStringLiteral("music"), true},
                        {QStringLiteral("compare"), true},
                        {QStringLiteral("convert"), true},
                        {QStringLiteral("remote"), true},
                        {QStringLiteral("play"), true},
                        {QStringLiteral("revision"), m_peers.isEmpty() ? QString() : revision()}};
    m_udp->writeDatagram(json(o), to, port);
}

void SyncService::look(bool thorough)
{
    if (!m_enabled || !m_udp)
        return;
    for (const Peer &p : std::as_const(m_peers))
        if (!p.address.isEmpty())
            send("hello", QHostAddress(p.address), p.port ? p.port : kPort);
    if (m_quiet)
        return;
    send("hello", QHostAddress(QHostAddress::Broadcast), kPort);
    for (const Net &n : networks()) {
        if (!n.broadcast.isNull())
            send("hello", n.broadcast, kPort);
        if (!thorough)
            continue;
        const quint32 own = n.address.toIPv4Address();
        for (quint32 i = 1; i < 255; ++i)
            if (((own & 0xffffff00u) | i) != own)
                send("hello", QHostAddress((own & 0xffffff00u) | i), kPort);
    }
}

bool SyncService::askAddress(const QString &address)
{
    const QStringList parts = address.trimmed().split(QLatin1Char(':'));
    const QHostAddress host(parts.first());
    bool ok = parts.size() == 1;
    quint16 port = kPort;
    if (parts.size() == 2)
        port = parts.at(1).toUShort(&ok);
    if (!ok || !m_enabled || host.protocol() != QAbstractSocket::IPv4Protocol || parts.first().count(QLatin1Char('.')) != 3)
        return false;
    send("hello", host, port);
    return true;
}

void SyncService::readDatagrams()
{
    while (m_udp && m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram d = m_udp->receiveDatagram(kMaxGreeting);
        const QJsonObject o = QJsonDocument::fromJson(d.data()).object();
        const QString what = o.value(QStringLiteral("kaiku")).toString();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || id == m_id || (what != QLatin1String("hello") && what != QLatin1String("here")))
            continue;
        const quint16 from = quint16(d.senderPort());
        if (what == QLatin1String("hello"))
            send("here", d.senderAddress(), from);
        if (!m_seen.contains(id) && m_seen.size() >= 50)
            continue; // more than any home has
        Seen s;
        s.name = o.value(QStringLiteral("name")).toString().left(60);
        s.address = d.senderAddress();
        s.udpPort = from;
        s.tcpPort = quint16(o.value(QStringLiteral("port")).toInt());
        s.revision = o.value(QStringLiteral("revision")).toString();
        s.at = nowMs();
        s.music = o.value(QStringLiteral("music")).toBool();
        s.compare = o.value(QStringLiteral("compare")).toBool();
        s.play = o.value(QStringLiteral("play")).toBool();
        s.remote = o.value(QStringLiteral("remote")).toBool();
        s.convert = o.value(QStringLiteral("convert")).toBool();
        m_seen.insert(id, s);
        if (peer(id)) {
            // the one that asked goes first; this side only if nothing came of that
            QTimer::singleShot(what == QLatin1String("here") ? 0 : 3000, this, [this, id] { maybeSync(id); });
        }
        emit changed();
    }
}

void SyncService::maybeSync(const QString &id)
{
    const Peer *p = peer(id);
    const Seen s = m_seen.value(id);
    if (!m_enabled || !p || m_session || !s.at || m_library->scanning() || nowMs() < p->retryAt)
        return;
    if (!p->lastMine.isEmpty() && p->lastMine == revision() && p->lastTheirs == s.revision)
        return; // nothing new on either side
    connectTo(id, QStringLiteral("sync"), false);
}

// ---------------------------------------------------------------------------
// connections
// ---------------------------------------------------------------------------

void SyncService::connectTo(const QString &id, const QString &mode, bool asked)
{
    const Seen s = m_seen.value(id);
    m_session = new SyncSession(this, new QSslSocket, true);
    m_session->m_asked = asked;
    m_session->m_codeTyped = m_codeTyped;
    if ((mode == QLatin1String("send") || mode == QLatin1String("get")) && !m_jobs.isEmpty())
        m_session->m_job = m_jobs.first();
    m_session->m_peerName = s.name;
    m_session->call(id, mode, s.address, s.tcpPort);
    emit changed();
}

void SyncService::accept()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        auto *s = new SyncSession(this, static_cast<QSslSocket *>(socket), false); // (SyncServer makes no others)
        Q_UNUSED(s) // it becomes the session, or is turned away, once it has said who it is
    }
}

void SyncService::finished(SyncSession *s)
{
    if (s->remote()) {
        if (s == m_remote) {
            m_remote = nullptr;
            emit remoteClosed(s->m_message);
        } else if (m_visitors.remove(s->m_visitor)) {
            emit visitorLeft(s->m_visitor);
        }
        return;
    }
    if (m_session == s)
        m_session = nullptr;
    const bool ok = s->m_result == SyncSession::End::Ok;
    if (s->m_mode == QLatin1String("pair")) {
        if (s->m_outgoing) {
            m_pairingWith.clear();
            m_codeTyped.clear();
        }
        if (ok) {
            emit paired(s->m_peerName);
            if (s->m_outgoing) {
                const QString id = s->m_peerId;
                QTimer::singleShot(300, this, [this, id] { maybeSync(id); });
            }
        } else if (s->m_outgoing) {
            emit pairingFailed(s->m_message);
        }
    } else if (s->m_mode == QLatin1String("compare")) {
        if (s->m_outgoing && m_compareId == s->m_peerId) {
            if (s->m_result == SyncSession::End::Retry && ++m_compareTries < 12) {
                QTimer::singleShot(1500, this, &SyncService::startCompare); // it is looking through its folders
            } else {
                const QString id = std::exchange(m_compareId, QString());
                if (ok)
                    emit compared(id, s->m_mine, s->m_theirs);
                else
                    emit compareFailed(id, s->m_message);
            }
        }
    } else if (s->moves()) {
        const bool sender = s->sends();
        const bool own = s->m_outgoing; // this device asked for it
        const bool came = s->m_transfer && !sender && s->m_transfer->newSongs() > 0;
        m_transferTimer.stop();
        m_transfer.clear();
        if (came || (ok && !sender))
            m_library->rescan(); // finds the new songs; then the next sync brings their hearts and playlists
        if (own && s->m_result == SyncSession::End::Retry && !m_jobs.isEmpty() && ++m_jobs.first().tries < 10) {
            QTimer::singleShot(2500, this, &SyncService::startJob); // it is syncing or looking through its folders
        } else {
            if (own && ok && m_jobs.size() > 1) {
                m_jobs.removeFirst();
                QTimer::singleShot(300, this, &SyncService::startJob);
            } else if (own) {
                m_jobs.clear();
            }
            QString text = s->m_message;
            const QVariantMap p = s->m_transfer ? s->m_transfer->progress() : QVariantMap();
            if (!ok && p.value(QStringLiteral("songsDone")).toInt() > 0 && !text.isEmpty())
                text += QStringLiteral(". ") + tr("%1 of %2 songs are there; send them again for the rest")
                                                   .arg(p.value(QStringLiteral("songsDone")).toInt()).arg(p.value(QStringLiteral("songs")).toInt());
            if (!text.isEmpty() && (own || s->m_transfer))
                emit transferFinished(s->m_peerName, sender, ok, text);
        }
        emit transferChanged();
    } else if (Peer *p = peer(s->m_peerId)) {
        if (ok) {
            p->error.clear();
            p->failures = 0;
            p->retryAt = 0;
            const Seen seen = m_seen.value(p->id);
            if (seen.at) {
                p->address = seen.address.toString();
                p->port = seen.udpPort;
            }
            save();
            emit synced(p->name, p->summary, s->m_asked);
        } else if (s->m_outgoing || s->m_greeted) {
            const bool again = s->m_result == SyncSession::End::Retry;
            p->failures = again ? p->failures : p->failures + 1;
            p->retryAt = nowMs() + (again ? 5000 : std::min<qint64>(30000LL << std::min(p->failures, 5), 600000));
            if (!s->m_message.isEmpty()) {
                p->error = again ? QString() : s->m_message;
                emit syncFailed(p->name, s->m_message, s->m_asked);
            }
            if (again) {
                const QString id = p->id;
                QTimer::singleShot(6000, this, [this, id] { maybeSync(id); });
            }
        }
    }
    emit changed();
}

QString SyncService::code() const
{
    return m_code.isEmpty() ? QString() : SyncKeys::shownCode(m_code);
}

void SyncService::showCode()
{
    if (!m_enabled)
        return;
    m_code = SyncKeys::newCode();
    m_codeTries = 0;
    m_codeTimer.start();
    look(true); // so that the others see this device
    emit changed();
}

void SyncService::hideCode()
{
    m_codeTimer.stop();
    if (m_code.isEmpty())
        return;
    m_code.clear();
    emit changed();
}

void SyncService::pair(const QString &deviceId, const QString &code)
{
    const QString clean = SyncKeys::cleanCode(code);
    if (clean.isEmpty()) {
        emit pairingFailed(tr("A code has 12 letters and digits"));
        return;
    }
    if (!m_seen.contains(deviceId)) {
        emit pairingFailed(tr("The other device cannot be reached"));
        return;
    }
    if (m_session) {
        emit pairingFailed(tr("Another sync is running, try again in a moment"));
        return;
    }
    m_codeTyped = clean;
    m_pairingWith = deviceId;
    connectTo(deviceId, QStringLiteral("pair"), true);
}

void SyncService::syncNow(const QString &deviceId)
{
    Peer *p = peer(deviceId);
    if (!p || !m_enabled || m_session)
        return;
    if (!m_seen.contains(deviceId)) {
        look(true);
        emit syncFailed(p->name, tr("Not found yet. Open Kaiku on %1, in the same network").arg(p->name), true);
        return;
    }
    p->retryAt = 0;
    connectTo(deviceId, QStringLiteral("sync"), true);
}

void SyncService::forget(const QString &deviceId)
{
    m_jobs.removeIf([&](const Job &j) { return j.id == deviceId; });
    if (m_remote && m_remote->m_peerId == deviceId)
        closeRemote();
    dropVisitors(deviceId);
    if (m_session && m_session->m_peerId == deviceId) {
        m_transfer.clear();
        delete m_session;
        m_session = nullptr;
    }
    m_peers.removeIf([&](const Peer &p) { return p.id == deviceId; });
    QFile::remove(baseFile(deviceId));
    save();
    emit changed();
    emit transferChanged();
}

// ---------------------------------------------------------------------------
// what is synced besides the library, and sending music
// ---------------------------------------------------------------------------

SyncState SyncService::state() const
{
    SyncState s = m_library->syncState();
    if (m_spellings.get) {
        s.roman = m_spellings.get();
        s.romanKnown = m_spellings.known();
    }
    return s;
}

bool SyncService::apply(const SyncChanges &c, SyncMerge::Made *made)
{
    if (!m_library->applySync(c, made))
        return false;
    return c.roman.isEmpty() || !m_spellings.apply || m_spellings.apply(c.roman);
}

QString SyncService::musicFolder() const
{
    if (!m_musicFolder.isEmpty() && m_library->coversFolder(m_musicFolder))
        return m_musicFolder;
    return m_library->folders().value(0);
}

void SyncService::setMusicFolder(const QString &folder)
{
    if (folder == m_musicFolder)
        return;
    m_musicFolder = folder;
    save();
    emit changed();
}

QVariantMap SyncService::transfer() const
{
    QVariantMap t = m_transfer;
    t.insert(QStringLiteral("active"), !m_jobs.isEmpty() || !m_transfer.isEmpty());
    if (m_transfer.isEmpty() && !m_jobs.isEmpty()) {
        const auto p = std::find_if(m_peers.cbegin(), m_peers.cend(), [this](const Peer &x) { return x.id == m_jobs.first().id; });
        t.insert(QStringLiteral("waiting"), true);
        t.insert(QStringLiteral("sending"), !m_jobs.first().get);
        t.insert(QStringLiteral("name"), p != m_peers.cend() ? p->name : QString());
    }
    return t;
}

void SyncService::transferMoved(bool now)
{
    if (!now) {
        if (!m_transferTimer.isActive())
            m_transferTimer.start();
        return;
    }
    if (!m_session || !m_session->m_transfer)
        return;
    m_transfer = m_session->m_transfer->progress();
    m_transfer.insert(QStringLiteral("name"), m_session->m_peerName);
    emit transferChanged();
}

QString SyncService::notNow(const QString &deviceId, bool Seen::*can, bool search)
{
    const Peer *p = peer(deviceId);
    if (!p || !m_enabled)
        return tr("This device is not paired any more");
    const auto seen = m_seen.constFind(deviceId);
    if (seen == m_seen.cend() || nowMs() - seen->at >= kOnlineMs) {
        if (search)
            look(true);
        return tr("Not found yet. Open Kaiku on %1, in the same network").arg(p->name);
    }
    if (!((*seen).*can))
        return tr("Kaiku on %1 is too old for this. Update it").arg(p->name);
    return {};
}

// ---- the remote control ----------------------------------------------------

QString SyncService::openRemote(const QString &deviceId, bool search)
{
    closeRemote();
    const QString no = notNow(deviceId, &Seen::remote, search);
    if (!no.isEmpty())
        return no;
    const Seen s = m_seen.value(deviceId);
    m_remote = new SyncSession(this, new QSslSocket, true);
    m_remote->m_peerName = s.name;
    m_remote->call(deviceId, QStringLiteral("remote"), s.address, s.tcpPort);
    return {};
}

void SyncService::closeRemote()
{
    if (SyncSession *s = std::exchange(m_remote, nullptr))
        s->hangUp(); // (no longer m_remote: nothing is reported)
}

void SyncService::tellRemote(const QJsonObject &message)
{
    if (m_remote)
        m_remote->tell(message);
}

void SyncService::tellVisitor(int visitor, const QJsonObject &message)
{
    if (SyncSession *s = m_visitors.value(visitor))
        s->tell(message);
}

void SyncService::dropVisitors(const QString &deviceId)
{
    const auto all = m_visitors.values();
    for (SyncSession *s : all)
        if (deviceId.isEmpty() || s->m_peerId == deviceId)
            s->hangUp();
}

void SyncService::setRemoteAllowed(bool on)
{
    if (on == m_remoteAllowed)
        return;
    m_remoteAllowed = on;
    if (!on)
        dropVisitors(QString());
    save();
    emit changed();
}

void SyncService::addJobs(const QVector<Job> &jobs)
{
    if (jobs.isEmpty() || !peer(jobs.first().id) || !m_enabled)
        return;
    const Job &first = jobs.first();
    QString no;
    if (transfer().value(QStringLiteral("active")).toBool())
        no = tr("Other music is still on its way");
    else
        no = notNow(first.id, first.get || first.lyricsOnly ? &Seen::compare : &Seen::music);
    if (no.isEmpty() && first.convert && !m_seen.value(first.id).convert)
        no = tr("Kaiku on %1 is too old to be sent converted music. Update it, or turn converting off").arg(peer(first.id)->name);
    if (!no.isEmpty()) {
        emit transferFinished(peer(first.id)->name, !first.get, false, no);
        return;
    }
    m_jobs = jobs;
    emit transferChanged();
    startJob();
}

void SyncService::sendMusic(const QString &deviceId, const QVariantList &trackIds)
{
    Job j;
    j.id = deviceId;
    for (const QVariant &v : trackIds)
        j.tracks.append(v.toLongLong());
    j.convert = sendOptions();
    if (!j.tracks.isEmpty())
        addJobs({j});
}

void SyncService::getMusic(const QString &deviceId, const QVector<qint64> &theirIds)
{
    Job j;
    j.id = deviceId;
    j.tracks = theirIds;
    j.get = true;
    j.convert = sendOptions();
    if (!j.tracks.isEmpty())
        addJobs({j});
}

void SyncService::fillLyrics(const QString &deviceId, const QVector<SongPair> &there, const QVector<SongPair> &here)
{
    QVector<Job> jobs;
    for (const bool get : {false, true}) {
        Job j;
        j.id = deviceId;
        j.get = get;
        j.lyricsOnly = true;
        for (const SongPair &p : get ? here : there) {
            j.tracks.append(get ? p.theirs : p.mine);
            j.partners.append(get ? p.mine : p.theirs);
        }
        if (!j.tracks.isEmpty())
            jobs.append(j);
    }
    addJobs(jobs);
}

void SyncService::startJob()
{
    if (m_jobs.isEmpty() || !m_enabled)
        return;
    if (m_session || m_library->scanning()) { // right after it
        QTimer::singleShot(500, this, &SyncService::startJob);
        return;
    }
    const Job j = m_jobs.first();
    connectTo(j.id, j.get ? QStringLiteral("get") : QStringLiteral("send"), true);
}

void SyncService::stopTransfer()
{
    m_jobs.clear();
    if (m_session && m_session->m_transfer)
        m_session->stopTransfer(); // (tells the other side; finished() follows)
    else if (m_session && m_session->moves())
        m_session->giveWay();
    emit transferChanged();
}

void SyncService::compareWith(const QString &deviceId)
{
    if (!m_compareId.isEmpty()) {
        if (m_compareId == deviceId)
            return; // on its way
        const QString old = std::exchange(m_compareId, QString());
        emit compareFailed(old, QString());
    }
    if (const QString no = notNow(deviceId, &Seen::compare); !no.isEmpty()) {
        emit compareFailed(deviceId, no);
        return;
    }
    m_compareId = deviceId;
    m_compareTries = 0;
    startCompare();
}

void SyncService::startCompare()
{
    if (m_compareId.isEmpty() || !m_enabled)
        return;
    if (!peer(m_compareId)) {
        emit compareFailed(std::exchange(m_compareId, QString()), tr("This device is not paired any more"));
        return;
    }
    if (m_session || m_library->scanning()) {
        QTimer::singleShot(500, this, &SyncService::startCompare);
        return;
    }
    connectTo(m_compareId, QStringLiteral("compare"), true);
}
