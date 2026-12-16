#pragma once

#include <QObject>

class Player;

// Decides when a song counts as listened to: after 30 seconds of actual playback, or half of
// the song if that is shorter. Skipping around does not count (only playback that moves
// forward in small steps adds up), pausing does not count, and a song that starts over
// (repeat, or seeked back to its beginning) can count again.
class PlayTracker : public QObject
{
    Q_OBJECT
public:
    static constexpr qint64 kPlayedAfterMs = 30000;

    explicit PlayTracker(QObject *parent = nullptr);

    // Follows a player's signals.
    void attach(Player *player);

    // The pieces, public so the rules can be tested without a player.
    void songChanged(qint64 id, qint64 durationMs, qint64 positionMs);
    void durationChanged(qint64 durationMs);
    void playingChanged(bool playing);
    void positionChanged(qint64 positionMs);
    void seekedTo(qint64 positionMs);

signals:
    void played(qint64 trackId);

private:
    void restart(qint64 positionMs);
    void check();

    qint64 m_id = 0;
    qint64 m_duration = 0;
    qint64 m_last = 0;
    qint64 m_listened = 0;
    bool m_playing = false;
    bool m_counted = false;
};
