#include "TrackNotifier.h"

#include "AppId.h"

#include "AppSettings.h"
#include "CoverCache.h"
#include "Player.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QUrl>
#include <QWindow>

TrackNotifier::TrackNotifier(Player *player, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_settings(settings)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(700);
    connect(&m_settle, &QTimer::timeout, this, &TrackNotifier::show);
    connect(m_player, &Player::currentChanged, this, &TrackNotifier::songChanged);
}

void TrackNotifier::songChanged()
{
    if (!m_settings->nowPlayingNotice() || !m_player->hasCurrent() || m_player->currentId() == m_lastId)
        return;
    m_settle.start();
}

void TrackNotifier::show()
{
    if (!m_settings->nowPlayingNotice() || !m_player->hasCurrent() || !m_player->playing())
        return;
    if (m_settings->nowPlayingNoticeBackgroundOnly() && m_window && m_window->isActive())
        return; // the window is in front: the song is on screen already
    const Track t = m_player->currentTrack();
    if (t.id == m_lastId)
        return;
    m_lastId = t.id;
    QStringList body;
    if (!t.displayArtist().isEmpty())
        body << t.displayArtist();
    if (!t.displayAlbum().isEmpty())
        body << t.displayAlbum();
    const QString title = t.displayTitle();
    const QString text = body.join(QStringLiteral(" — "));
    emit notified(title, text);
    if (m_sending)
        send(title, text, QUrl(CoverCache::artUrl(t)).toLocalFile());
}

void TrackNotifier::send(const QString &title, const QString &body, const QString &iconPath)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    QDBusInterface notifications(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                 QStringLiteral("org.freedesktop.Notifications"), bus);
    if (!notifications.isValid())
        return;
    QVariantMap hints;
    hints.insert(QStringLiteral("desktop-entry"), kaikuDesktopId());
    hints.insert(QStringLiteral("category"), QStringLiteral("x-kaiku.nowplaying"));
    hints.insert(QStringLiteral("transient"), true); // not kept in the notification history
    hints.insert(QStringLiteral("urgency"), uchar(0));
    const QDBusReply<quint32> id = notifications.call(QStringLiteral("Notify"), QStringLiteral("Kaiku"), m_noticeId, iconPath.isEmpty() ? QStringLiteral("audio-x-generic") : iconPath,
                                                      title, body, QStringList(), hints, 5000);
    if (id.isValid())
        m_noticeId = id.value();
}
