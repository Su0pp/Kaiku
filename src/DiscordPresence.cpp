#include "DiscordPresence.h"

#include "AppSettings.h"
#include "Player.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QUuid>
#include <QtEndian>

#ifndef KAIKU_DISCORD_APP_ID
#define KAIKU_DISCORD_APP_ID ""
#endif

// QT_LOGGING_RULES="kaiku.discord=true" shows what this talks to Discord about.
Q_LOGGING_CATEGORY(lcDiscord, "kaiku.discord", QtWarningMsg)

namespace {
constexpr int OpHandshake = 0;
constexpr int OpFrame = 1;
constexpr int OpClose = 2;
constexpr int OpPing = 3;
constexpr int OpPong = 4;
constexpr qint64 MinGapMs = 4000; // Discord drops updates that come faster than a few per 20 seconds
}

struct DiscordPresence::Link
{
    QString path;
    QLocalSocket *socket = nullptr; // owned; its handshake timer is its child
    QTimer *handshake = nullptr;
    QByteArray in;
    enum State { Handshaking, Ready } state = Handshaking;
    QString user;
    QJsonObject shown; // what this client was last given ({} = nothing shown)
    qint64 lastSent = 0;
};

DiscordPresence::DiscordPresence(Player *player, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_settings(settings)
{
    m_coalesce.setSingleShot(true);
    m_coalesce.setInterval(1200);
    connect(&m_coalesce, &QTimer::timeout, this, &DiscordPresence::push);
    m_retry.setInterval(15000);
    connect(&m_retry, &QTimer::timeout, this, &DiscordPresence::push);

    connect(m_player, &Player::currentChanged, this, &DiscordPresence::schedule);
    connect(m_player, &Player::stateChanged, this, &DiscordPresence::schedule);
    connect(m_player, &Player::seeked, this, &DiscordPresence::schedule);
    connect(m_settings, &AppSettings::changed, this, &DiscordPresence::schedule);
    schedule();
}

DiscordPresence::~DiscordPresence()
{
    // Close the sockets here, while everything their handlers use still exists (closing one signals "disconnected").
    m_coalesce.stop();
    m_retry.stop();
    closeAll(true);
}

QString DiscordPresence::builtInClientId()
{
    return QStringLiteral(KAIKU_DISCORD_APP_ID);
}

QString DiscordPresence::clientId() const
{
    const QString own = m_settings->discordClientId();
    return own.isEmpty() ? builtInClientId() : own;
}

QByteArray DiscordPresence::frame(int opcode, const QJsonObject &payload)
{
    const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QByteArray out(8, '\0');
    qToLittleEndian<qint32>(opcode, out.data());
    qToLittleEndian<qint32>(int(json.size()), out.data() + 4);
    return out + json;
}

QStringList DiscordPresence::socketCandidates()
{
    const QString forced = qEnvironmentVariable("KAIKU_DISCORD_SOCKET");
    if (!forced.isEmpty())
        return forced.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    QStringList dirs;
    const QString run = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!run.isEmpty())
        dirs << run << run + QStringLiteral("/app/com.discordapp.Discord") << run + QStringLiteral("/app/com.discordapp.DiscordCanary")
             << run + QStringLiteral("/snap.discord") << run + QStringLiteral("/snap.discord-canary");
    for (const char *var : {"TMPDIR", "TMP", "TEMP"}) {
        const QString d = qEnvironmentVariable(var);
        if (!d.isEmpty())
            dirs << d;
    }
    dirs << QStringLiteral("/tmp");
    dirs.removeDuplicates();
    QStringList out;
    for (int i = 0; i < 10; ++i)
        for (const QString &d : std::as_const(dirs))
            out << QStringLiteral("%1/discord-ipc-%2").arg(d).arg(i);
    return out;
}

QString DiscordPresence::fit(const QString &text)
{
    QString t = text.simplified();
    if (t.size() > 128)
        t = t.left(127) + QChar(0x2026);
    if (t.size() == 1)
        t += QChar(0x200B); // a single character is refused
    return t;
}

QJsonObject DiscordPresence::activity(const Track &t, qint64 positionMs, qint64 nowSecs, bool withCover, bool paused)
{
    QJsonObject a;
    a["type"] = 2; // Listening
    a["details"] = fit(t.displayTitle());
    const bool hasArtist = !t.artist.isEmpty() || !t.albumArtist.isEmpty();
    if (hasArtist || paused)
        a["state"] = fit(paused ? (hasArtist ? t.displayArtist() + QStringLiteral(" \u00b7 Paused") : QStringLiteral("Paused")) : t.displayArtist());
    // "Listening to ..." beside the name shows the artist (the state line) instead of the application's name
    // KAIKU_DISCORD_PLAIN=1 sends a bare activity (no status_display_type, no cover link, no hover text): for finding
    // out which field a Discord client does not like
    static const bool plain = qEnvironmentVariableIntValue("KAIKU_DISCORD_PLAIN") == 1;
    if (!plain)
        a["status_display_type"] = 1;
    if (!paused) {
        const qint64 start = nowSecs - positionMs / 1000;
        QJsonObject ts{{"start", start}};
        if (t.durationMs > 0)
            ts["end"] = start + (t.durationMs + 999) / 1000;
        a["timestamps"] = ts;
    }
    QJsonObject assets;
    // Discord can only show pictures it can fetch itself: the cover from the Cover Art Archive when the song
    // is tagged with its MusicBrainz release, otherwise the "kaiku" picture uploaded to the Discord application.
    if (withCover && !plain && !t.mbReleaseId.isEmpty())
        assets["large_image"] = QStringLiteral("https://coverartarchive.org/release/%1/front-500").arg(t.mbReleaseId);
    else
        assets["large_image"] = QStringLiteral("kaiku");
    if (!t.album.isEmpty())
        assets["large_text"] = fit(t.album);
    a["assets"] = assets;
    return a;
}

void DiscordPresence::setTimings(int handshakeMs, int retryMs, int errorRetryMs)
{
    m_handshakeMs = handshakeMs;
    m_retry.setInterval(retryMs);
    m_errorRetryMs = errorRetryMs;
}

void DiscordPresence::setStatus(const QString &s)
{
    if (m_status == s)
        return;
    m_status = s;
    m_settings->setDiscordStatus(s);
    emit statusChanged();
}

void DiscordPresence::updateStatus()
{
    if (!m_settings->discordPresence()) {
        setStatus(tr("Off"));
        return;
    }
    if (clientId().isEmpty()) {
        setStatus(tr("Enter the Application ID of your Discord application"));
        return;
    }
    QStringList users;
    int connecting = 0;
    for (const auto &l : m_links) {
        if (l->state == Link::Ready)
            users << (l->user.isEmpty() ? tr("(unknown account)") : l->user);
        else
            ++connecting;
    }
    users.removeDuplicates();
    if (!users.isEmpty())
        setStatus(tr("Connected to Discord as %1").arg(users.join(QStringLiteral(", "))));
    else if (connecting)
        setStatus(tr("Connecting to Discord..."));
    else if (!m_refusal.isEmpty())
        setStatus(m_refusal);
    else if (!m_lastProblem.isEmpty())
        setStatus(m_lastProblem);
    else if (m_player->hasCurrent() && (m_player->playing() || m_player->paused()))
        setStatus(tr("Waiting for Discord (is it running?)"));
    else
        setStatus(tr("Ready: shows up when a song plays"));
}

void DiscordPresence::closeAll(bool clearFirst)
{
    for (auto &l : m_links) {
        l->socket->disconnect(this);
        l->handshake->stop();
        if (clearFirst && l->state == Link::Ready && !l->shown.isEmpty() && l->socket->state() == QLocalSocket::ConnectedState) {
            QJsonObject args{{"pid", int(QCoreApplication::applicationPid())}, {"activity", QJsonValue(QJsonValue::Null)}};
            l->socket->write(frame(OpFrame, QJsonObject{{"cmd", "SET_ACTIVITY"}, {"args", args},
                                                        {"nonce", QUuid::createUuid().toString(QUuid::WithoutBraces)}}));
            l->socket->flush(); // take the presence down before leaving
        }
        l->socket->abort();
        delete l->socket;
    }
    m_links.clear();
}

void DiscordPresence::schedule()
{
    // Settings changing is the only thing that can switch the whole thing off, so check it right away.
    if (!m_settings->discordPresence() || clientId().isEmpty()) {
        m_coalesce.stop();
        m_retry.stop();
        closeAll(true);
        m_refused.clear();
        m_refusal.clear();
        m_lastProblem.clear();
        updateStatus();
        return;
    }
    if (!m_coalesce.isActive())
        m_coalesce.start(1200); // (an explicit interval: a refused update or the update gap may have set another)
}

void DiscordPresence::scan()
{
    QSet<QString> have;
    for (const auto &l : m_links)
        have.insert(l->path);
    QSet<QString> tried; // the same socket can be reachable under two names (a link, TMPDIR = /tmp)
    for (const QString &path : socketCandidates()) {
        const QFileInfo fi(path);
        if (!fi.exists())
            continue;
        const QString real = fi.canonicalFilePath().isEmpty() ? path : fi.canonicalFilePath();
        if (have.contains(real) || tried.contains(real) || m_refused.contains(real))
            continue;
        tried.insert(real);
        auto *sock = new QLocalSocket(this);
        sock->connectToServer(path);
        if (!sock->waitForConnected(150)) { // a local socket answers at once or not at all (a left-over file)
            delete sock;
            continue;
        }
        auto link = std::make_unique<Link>();
        Link *l = link.get();
        l->path = real;
        l->socket = sock;
        l->handshake = new QTimer(sock);
        l->handshake->setSingleShot(true);
        l->handshake->setInterval(m_handshakeMs);
        connect(l->handshake, &QTimer::timeout, this, [this, l] {
            qCDebug(lcDiscord) << l->path << "no answer to the handshake";
            drop(l, tr("Discord did not answer, trying again"));
        });
        connect(sock, &QLocalSocket::readyRead, this, [this, l] { readFrames(l); });
        connect(sock, &QLocalSocket::disconnected, this, [this, l] { drop(l, tr("Discord closed the connection")); });
        m_links.push_back(std::move(link));
        l->handshake->start();
        qCDebug(lcDiscord) << l->path << "connected, handshake with" << m_clientId;
        send(l, OpHandshake, QJsonObject{{"v", 1}, {"client_id", m_clientId}});
    }
}

void DiscordPresence::push()
{
    if (!m_settings->discordPresence() || clientId().isEmpty())
        return;
    if (m_clientId != clientId()) { // another application: start over everywhere
        closeAll(true);
        m_refused.clear();
        m_refusal.clear();
        m_clientId = clientId();
    }
    const bool showing = m_player->hasCurrent() && (m_player->playing() || m_player->paused());
    if (showing) {
        scan(); // new clients (a second Discord started later) join in on the next look
        if (!m_retry.isActive())
            m_retry.start();
    }

    QJsonObject next;
    if (showing)
        next = activity(m_player->currentTrack(), m_player->position(), QDateTime::currentSecsSinceEpoch(), m_settings->discordCover(), !m_player->playing());
    // the progress bar moves by itself; only a different song, a seek or a pause is worth an update
    auto same = [](const QJsonObject &a, const QJsonObject &b) {
        if (a.isEmpty() || b.isEmpty())
            return a.isEmpty() && b.isEmpty();
        if (a["details"] != b["details"] || a["state"] != b["state"] || a["assets"] != b["assets"])
            return false;
        if (!a.contains("timestamps") || !b.contains("timestamps"))
            return a.contains("timestamps") == b.contains("timestamps"); // paused / not paused
        const QJsonObject ta = a["timestamps"].toObject(), tb = b["timestamps"].toObject();
        const qint64 s1 = ta["start"].toInteger(), s2 = tb["start"].toInteger();
        return qAbs(s1 - s2) <= 2 && ta["end"].toInteger() - s1 == tb["end"].toInteger() - s2;
    };
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    qint64 wait = -1;
    // a copy of the list: a send can find a connection gone and drop it
    std::vector<Link *> links;
    for (const auto &l : m_links)
        links.push_back(l.get());
    for (Link *l : links) {
        if (l->state != Link::Ready || same(next, l->shown))
            continue;
        if (now - l->lastSent < MinGapMs) {
            const qint64 w = MinGapMs - (now - l->lastSent) + 50;
            wait = wait < 0 ? w : qMin(wait, w);
            continue;
        }
        if (sendActivity(l, next))
            l->shown = next;
    }
    if (wait >= 0)
        m_coalesce.start(int(wait));
    if (!showing)
        m_retry.stop();
    updateStatus();
}

void DiscordPresence::drop(Link *l, const QString &why)
{
    auto it = std::find_if(m_links.begin(), m_links.end(), [l](const auto &p) { return p.get() == l; });
    if (it == m_links.end())
        return;
    qCDebug(lcDiscord) << l->path << "connection dropped:" << why;
    l->socket->disconnect(this);
    l->handshake->stop();
    l->socket->abort();
    l->socket->deleteLater(); // we may be inside one of its signals
    m_links.erase(it);
    m_lastProblem = why;
    if (m_settings->discordPresence() && !m_retry.isActive())
        m_retry.start();
    updateStatus();
}

bool DiscordPresence::send(Link *l, int opcode, const QJsonObject &payload)
{
    if (l->socket->state() != QLocalSocket::ConnectedState) {
        drop(l, tr("Lost the connection to Discord"));
        return false;
    }
    l->socket->write(frame(opcode, payload));
    l->socket->flush();
    return true;
}

bool DiscordPresence::sendActivity(Link *l, const QJsonObject &a)
{
    QJsonObject args{{"pid", int(QCoreApplication::applicationPid())}};
    args["activity"] = a.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(a);
    qCDebug(lcDiscord).noquote() << l->path << "SET_ACTIVITY" << QJsonDocument(a).toJson(QJsonDocument::Compact);
    if (!send(l, OpFrame, QJsonObject{{"cmd", "SET_ACTIVITY"}, {"args", args}, {"nonce", QUuid::createUuid().toString(QUuid::WithoutBraces)}}))
        return false;
    l->lastSent = QDateTime::currentMSecsSinceEpoch();
    return true;
}

void DiscordPresence::readFrames(Link *l)
{
    l->in += l->socket->readAll();
    while (l->in.size() >= 8) {
        const int op = qFromLittleEndian<qint32>(l->in.constData());
        const int len = qFromLittleEndian<qint32>(l->in.constData() + 4);
        if (len < 0 || len > (1 << 20)) {
            drop(l, tr("Discord sent something unexpected"));
            return;
        }
        if (l->in.size() < 8 + len)
            return;
        const QJsonObject o = QJsonDocument::fromJson(l->in.mid(8, len)).object();
        l->in.remove(0, 8 + len);

        if (op == OpPing) {
            if (!send(l, OpPong, o))
                return;
        } else if (op == OpClose) {
            const QString msg = o["message"].toString();
            // a refusal (a wrong Application ID, say) will not change by asking again: leave this client alone
            m_refused.insert(l->path);
            m_refusal = msg.isEmpty() ? tr("Discord closed the connection") : tr("Discord refused: %1").arg(msg);
            drop(l, m_refusal);
            return;
        } else if (op == OpFrame) {
            const QString evt = o["evt"].toString();
            qCDebug(lcDiscord).noquote() << l->path << "from Discord:" << o["cmd"].toString() << evt
                                         << QJsonDocument(o["data"].toObject()).toJson(QJsonDocument::Compact).left(600);
            if (evt == QLatin1String("READY")) {
                l->handshake->stop();
                l->state = Link::Ready;
                l->user = o["data"].toObject()["user"].toObject()["username"].toString();
                l->lastSent = 0;
                m_lastProblem.clear();
                updateStatus();
                QTimer::singleShot(0, this, &DiscordPresence::push); // give it the song (not from in here: push() can drop links)
            } else if (evt == QLatin1String("ERROR")) {
                const QString msg = o["data"].toObject()["message"].toString();
                m_lastProblem = tr("Discord: %1").arg(msg.isEmpty() ? tr("something was refused") : msg);
                // that client did not take the update (too many too fast, say): forget it was shown, send it again
                l->shown = {};
                m_coalesce.start(m_errorRetryMs);
                updateStatus();
            }
        }
    }
}
