#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QWindow>

class AppSettings;
class Player;

// The desktop notification for the song that starts ("Now playing"), through the freedesktop notification
// service. Off in the settings, it does nothing; by default it stays quiet while Kaiku's window is in front,
// where the song is already on screen. One notice replaces the one before it, so skipping through songs
// does not stack them up.
class TrackNotifier : public QObject
{
    Q_OBJECT
public:
    TrackNotifier(Player *player, AppSettings *settings, QObject *parent = nullptr);

    // The window whose focus decides whether the notice is needed (may stay unset).
    void setWindow(QWindow *window) { m_window = window; }
    // Without a notification service (or in tests) nothing is sent, but notified() is still emitted.
    void setSending(bool on) { m_sending = on; }

signals:
    // title / artist and album, as shown
    void notified(const QString &title, const QString &body);

private:
    void songChanged();
    void show();
    void send(const QString &title, const QString &body, const QString &iconPath);

    Player *m_player;
    AppSettings *m_settings;
    QPointer<QWindow> m_window;
    QTimer m_settle; // a song skipped through quickly gets no notice of its own
    qint64 m_lastId = 0;
    quint32 m_noticeId = 0;
    bool m_sending = true;
};
