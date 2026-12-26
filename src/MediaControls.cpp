#include "MediaControls.h"

#include "CoverCache.h"
#include "Player.h"

#include <QUrl>

MediaControls::MediaControls(Player *player, MediaSink *sink, QObject *parent)
    : QObject(parent), m_player(player), m_sink(sink)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(30);
    connect(&m_timer, &QTimer::timeout, this, &MediaControls::publishNow);
    connect(player, &Player::stateChanged, this, [this] {
        // Something plays again. (Not looked up in publishNow(): a pause takes a moment, and the song that is just being
        // stopped would count as playing.)
        if (m_player->playing())
            m_dismissed = false;
        schedule();
    });
    connect(player, &Player::currentChanged, this, &MediaControls::schedule);
    connect(player, &Player::durationChanged, this, &MediaControls::schedule);
    connect(player, &Player::speedChanged, this, &MediaControls::schedule);
    connect(player, &Player::seeked, this, &MediaControls::schedule);
    connect(player, &Player::modesChanged, this, &MediaControls::schedule);
    schedule();
}

void MediaControls::schedule()
{
    m_timer.start();
}

MediaState MediaControls::state() const
{
    MediaState s;
    if (!m_player->hasCurrent() || m_dismissed)
        return s;
    const Track t = m_player->currentTrack();
    s.active = true;
    s.title = t.displayTitle();
    s.artist = t.displayArtist();
    s.album = t.displayAlbum();
    s.coverPath = m_coverFor == t.id ? m_coverPath : QString();
    s.durationMs = m_player->duration() > 0 ? m_player->duration() : t.durationMs;
    s.positionMs = m_player->position();
    s.playing = m_player->playing();
    s.speed = m_player->speed();
    s.shuffle = m_player->shuffle();
    s.repeat = m_player->repeatMode();
    return s;
}

void MediaControls::publishNow()
{
    if (m_player->hasCurrent() && m_coverFor != m_player->currentId()) {
        // (the cover file is written once per image, so a whole album shares one)
        m_coverFor = m_player->currentId();
        m_coverPath = QUrl(CoverCache::artUrl(m_player->currentTrack())).toLocalFile();
    }
    m_sink->publish(state());
}

void MediaControls::dismiss()
{
    m_dismissed = true;
    schedule();
}

void MediaControls::immediate(int action)
{
    if (action == Pause || action == Stop)
        m_player->pauseFromAnyThread();
    else if (action == Play && m_player->hasCurrent())
        m_player->resumeFromAnyThread();
}

void MediaControls::handleAction(int action, qint64 arg)
{
    switch (action) {
    case Play:
        m_dismissed = false;
        m_player->play();
        break;
    case Pause:
        m_player->pause();
        break;
    case Toggle:
        m_dismissed = false;
        m_player->toggle();
        break;
    case Next:
        m_player->next();
        break;
    case Previous:
        m_player->previous();
        break;
    case Stop:
        // the notification was dismissed or the app was swiped away: stop, and show nothing
        m_player->pause();
        dismiss();
        break;
    case SeekTo:
        m_player->seek(arg);
        break;
    case Shuffle:
        m_player->setShuffle(!m_player->shuffle());
        break;
    case Repeat:
        m_player->cycleRepeat();
        break;
    case PlayUpcoming: // the queue widget: the arg-th song of "Next up" (0 = the one that comes next)
        if (m_player->hasCurrent() && arg >= 0 && m_player->queuePosition() + 1 + int(arg) < m_player->queueLength()) {
            m_dismissed = false;
            m_player->jumpTo(m_player->queuePosition() + 1 + int(arg));
        }
        break;
    default:
        break;
    }
}
