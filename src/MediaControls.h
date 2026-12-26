#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

class Player;

// What the system's media controls (notification, lock screen, headphones) need to know.
struct MediaState {
    bool active = false;      // false: nothing to show (no song, or the controls were dismissed)
    QString title;
    QString artist;
    QString album;
    QString coverPath;        // a local image file, or empty
    qint64 durationMs = 0;
    qint64 positionMs = 0;
    bool playing = false;
    double speed = 1.0;
    bool shuffle = false;
    int repeat = 0;           // 0 off, 1 all, 2 one (Player::RepeatMode)
};

// Where the state goes. On Android that is the media service; tests use a recording one.
class MediaSink
{
public:
    virtual ~MediaSink() = default;
    virtual void publish(const MediaState &state) = 0;
};

// Keeps a MediaSink up to date with the Player, and carries the system's buttons back to it.
// (On the desktop the same job is done by MPRIS.)
class MediaControls : public QObject
{
    Q_OBJECT
public:
    // Same numbers as the constants in android/src/org/kaiku/MediaBridge.java.
    enum Action { Play = 0, Pause = 1, Toggle = 2, Next = 3, Previous = 4, Stop = 5, SeekTo = 6, Shuffle = 7, Repeat = 8, PlayUpcoming = 9 };
    Q_ENUM(Action)

    MediaControls(Player *player, MediaSink *sink, QObject *parent = nullptr);

    MediaState state() const;

    // The same buttons, straight to the audio from any thread (see Player::pauseFromAnyThread).
    void immediate(int action);

public slots:
    // Shows nothing until something plays here again: the music has gone on on another device.
    void dismiss();
    // A button of the system's controls. `arg` is the position for SeekTo, in ms.
    void handleAction(int action, qint64 arg = 0);

private:
    void schedule();
    void publishNow();

    Player *m_player;
    MediaSink *m_sink;
    QTimer m_timer;           // several changes at once (a new song: track, duration, state) make one update
    bool m_dismissed = false; // Stop, dismiss(): show nothing until something plays again
    qint64 m_coverFor = 0;
    QString m_coverPath;
};
