#pragma once

#include "Track.h"

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <memory>
#include <vector>

class AppSettings;
class Player;
class QLocalSocket;

// Discord Rich Presence: "Listening to Kaiku" with the song, the artist and a progress bar, shown on the
// user's Discord profile. It talks to every running Discord client (the official one, Vesktop, Legcord, the
// Flatpak and Snap ones) over their local IPC sockets, so with two clients on two accounts both show it.
// Nothing leaves the computer except through Discord itself.
//
// Off by default. Discord shows a presence under an application: Kaiku comes with its own (KAIKU_DISCORD_APP_ID,
// set at build time); the Application ID setting is only for using a different one.
class DiscordPresence : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
public:
    DiscordPresence(Player *player, AppSettings *settings, QObject *parent = nullptr);
    ~DiscordPresence() override;

    // What the settings page shows: why nothing appears, or which accounts it shows on.
    QString status() const { return m_status; }

    // Kaiku's own Discord application, used when the setting is empty.
    static QString builtInClientId();
    // The id in use: the setting, or the built-in one.
    QString clientId() const;

    // One IPC frame: 32-bit opcode, 32-bit length (both little endian), then the JSON.
    static QByteArray frame(int opcode, const QJsonObject &payload);
    // The sockets Discord clients may listen on (KAIKU_DISCORD_SOCKET names them, ':'-separated, for tests).
    static QStringList socketCandidates();
    // The activity for a song, `positionMs` into it, at `nowSecs` (Unix time). Paused, it stays up: the artist
    // line says "Paused" and the progress bar (which would keep running) is left out.
    static QJsonObject activity(const Track &t, qint64 positionMs, qint64 nowSecs, bool withCover, bool paused = false);
    // Discord wants texts of 2 to 128 characters.
    static QString fit(const QString &text);

    // How long to wait for a client's answer to the handshake, how often to look for clients again, and how soon
    // to try again after a client refused an update (the defaults are fine; tests use short ones).
    void setTimings(int handshakeMs, int retryMs, int errorRetryMs);

signals:
    void statusChanged();

private:
    struct Link; // one connection to one running Discord client

    void schedule();
    void push();
    void scan();
    void closeAll(bool clearFirst);
    void drop(Link *l, const QString &why);
    void readFrames(Link *l);
    bool send(Link *l, int opcode, const QJsonObject &payload);
    bool sendActivity(Link *l, const QJsonObject &activity);
    void updateStatus();
    void setStatus(const QString &s);

    Player *m_player;
    AppSettings *m_settings;
    std::vector<std::unique_ptr<Link>> m_links;
    QSet<QString> m_refused; // sockets whose client refused this application id (asking again will not help)
    QString m_refusal;
    QString m_lastProblem;
    QString m_clientId; // the id the open connections were made with
    QTimer m_coalesce;  // many changes at once make one update (Discord limits how often it takes them)
    QTimer m_retry;     // look for (more) Discord clients now and then, while there is something to show
    int m_handshakeMs = 6000;
    int m_errorRetryMs = 15000;
    QString m_status;
};
