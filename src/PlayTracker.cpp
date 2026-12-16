#include "PlayTracker.h"

#include "Player.h"

#include <algorithm>

namespace {
// Playback moves forward a little with each update; a bigger step is a seek.
constexpr qint64 kMaxStepMs = 3000;
// A position this close to the start means the song began again.
constexpr qint64 kStartMs = 3000;
}

PlayTracker::PlayTracker(QObject *parent)
    : QObject(parent)
{
}

void PlayTracker::attach(Player *player)
{
    connect(player, &Player::currentChanged, this, [this, player] {
        if (player->currentId() != m_id)
            songChanged(player->currentId(), player->duration(), player->position());
    });
    connect(player, &Player::durationChanged, this, [this, player] { durationChanged(player->duration()); });
    connect(player, &Player::stateChanged, this, [this, player] { playingChanged(player->playing()); });
    connect(player, &Player::positionChanged, this, [this, player] { positionChanged(player->position()); });
    connect(player, &Player::seeked, this, [this](qint64 ms) { seekedTo(ms); });
    songChanged(player->currentId(), player->duration(), player->position());
    playingChanged(player->playing());
}

void PlayTracker::restart(qint64 positionMs)
{
    m_listened = 0;
    m_counted = false;
    m_last = positionMs;
}

void PlayTracker::songChanged(qint64 id, qint64 durationMs, qint64 positionMs)
{
    m_id = id;
    m_duration = durationMs;
    restart(positionMs);
}

void PlayTracker::durationChanged(qint64 durationMs)
{
    m_duration = durationMs;
    check();
}

void PlayTracker::playingChanged(bool playing)
{
    m_playing = playing;
}

void PlayTracker::positionChanged(qint64 positionMs)
{
    const qint64 step = positionMs - m_last;
    if (positionMs + kMaxStepMs < m_last && positionMs < kStartMs) {
        restart(positionMs); // the same song again, from the top
        return;
    }
    m_last = positionMs;
    if (m_playing && step > 0 && step <= kMaxStepMs)
        m_listened += step;
    check();
}

void PlayTracker::seekedTo(qint64 positionMs)
{
    if (positionMs < kStartMs)
        restart(positionMs);
    else
        m_last = positionMs; // the jump itself adds nothing
}

void PlayTracker::check()
{
    if (m_counted || m_id <= 0)
        return;
    const qint64 needed = m_duration > 0 ? std::min(kPlayedAfterMs, m_duration / 2) : kPlayedAfterMs;
    if (m_listened < needed)
        return;
    m_counted = true;
    emit played(m_id);
}
