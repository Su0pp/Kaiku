#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <functional>

struct mpv_handle;
class TrackModel;

// Playback engine: a play queue on top of libmpv.
//
// Gapless playback works by always keeping the *next* track appended to mpv's
// own playlist, so mpv can open it before the current one ends. Our queue
// (m_queue + m_order) stays the source of truth; mpv's playlist never holds
// more than "current" and "next".
class Player : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool playing READ playing NOTIFY stateChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY stateChanged)
    Q_PROPERTY(bool hasCurrent READ hasCurrent NOTIFY currentChanged)
    Q_PROPERTY(qint64 currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(QString title READ title NOTIFY currentChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY currentChanged)
    Q_PROPERTY(QString album READ album NOTIFY currentChanged)
    Q_PROPERTY(bool currentHasCover READ currentHasCover NOTIFY currentChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    // How fast the music plays, 0.5 to 2 (1 = as recorded); the pitch stays where it was.
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY modesChanged)
    Q_PROPERTY(int repeatMode READ repeatMode WRITE setRepeatMode NOTIFY modesChanged)
    Q_PROPERTY(QString replayGain READ replayGain WRITE setReplayGain NOTIFY modesChanged)
    // Crossfade between songs, in seconds (0 = off). With "keep albums gapless" the next song of the
    // same album follows without a fade. `crossfading` is true while two songs overlap.
    Q_PROPERTY(int crossfadeSeconds READ crossfadeSeconds WRITE setCrossfadeSeconds NOTIFY modesChanged)
    Q_PROPERTY(bool crossfadeKeepAlbums READ crossfadeKeepAlbums WRITE setCrossfadeKeepAlbums NOTIFY modesChanged)
    Q_PROPERTY(bool crossfading READ crossfading NOTIFY crossfadingChanged)
    // Where the sound goes: [{name, label, missing}], the first one is the system's default ("auto"). A chosen output
    // that is not connected right now stays in the list, marked; the sound uses the default meanwhile.
    Q_PROPERTY(QVariantList audioDevices READ audioDevices NOTIFY audioDevicesChanged)
    Q_PROPERTY(QString audioDevice READ audioDevice WRITE setAudioDevice NOTIFY audioDevicesChanged)
    Q_PROPERTY(int queueLength READ queueLength NOTIFY queueChanged)
    // The play queue in play order, for the Queue page. Row queuePosition is
    // the track that is playing (-1 if none).
    Q_PROPERTY(TrackModel *queue READ queueModel CONSTANT)
    Q_PROPERTY(int queuePosition READ queuePosition NOTIFY currentChanged)
    // True right after the queue was cleared (and nothing was queued since): undoClearQueue() brings it back.
    Q_PROPERTY(bool canUndoClear READ canUndoClear NOTIFY queueChanged)

public:
    enum State { Stopped, Playing, Paused };
    Q_ENUM(State)
    enum Repeat { RepeatOff, RepeatAll, RepeatOne };
    Q_ENUM(Repeat)

    explicit Player(QObject *parent = nullptr);
    ~Player() override;

    State state() const { return m_state; }
    bool playing() const { return m_state == Playing; }
    bool paused() const { return m_state == Paused; }

    bool hasCurrent() const { return m_pos >= 0 && m_pos < m_order.size(); }
    Track currentTrack() const;
    qint64 currentId() const { return hasCurrent() ? currentTrack().id : 0; }
    QString title() const { return hasCurrent() ? currentTrack().displayTitle() : QString(); }
    QString artist() const { return hasCurrent() ? currentTrack().displayArtist() : QString(); }
    QString album() const { return hasCurrent() ? currentTrack().displayAlbum() : QString(); }
    bool currentHasCover() const { return hasCurrent() && currentTrack().hasCover; }

    qint64 position() const { return m_position; }
    // The position this very moment (position() is up to a tenth of a second old), for timing lyrics by ear.
    Q_INVOKABLE qint64 exactPosition() const;
    qint64 duration() const { return m_duration; }

    double speed() const { return m_speed; }
    void setSpeed(double speed);
    double volume() const { return m_volume; }
    void setVolume(double v);
    bool muted() const { return m_muted; }
    void setMuted(bool m);

    bool shuffle() const { return m_shuffle; }
    void setShuffle(bool on);
    int repeatMode() const { return m_repeat; }
    void setRepeatMode(int mode);
    QString replayGain() const { return m_replayGain; }
    // The audio filter chain for mpv (the equalizer's); "" for none. Applied to both handles.
    void setAudioFilter(const QString &af);
    // What mpv has as its audio filter right now (tests).
    Q_INVOKABLE QString activeFilter() const;
    // Any mpv property of the playing handle as text (tests).
    QString mpvProperty(const char *name) const;
    void setReplayGain(const QString &mode); // "no", "track" or "album"

    int crossfadeSeconds() const { return m_crossfade; }
    void setCrossfadeSeconds(int seconds);
    bool crossfadeKeepAlbums() const { return m_crossfadeKeepAlbums; }
    void setCrossfadeKeepAlbums(bool on);
    bool crossfading() const { return m_fading; }
    // mpv's volume setting (percent) of the playing song, or of the one fading out (for tests); -1 = none.
    double mpvVolume(bool spare = false) const;

    QVariantList audioDevices() const;
    QString audioDevice() const { return m_audioDevice; }
    void setAudioDevice(const QString &name);
    // Asks for the outputs there are now; audioDevicesChanged() follows when the answer is different.
    Q_INVOKABLE void refreshAudioDevices();
    struct AudioDevice
    {
        QString name, label;
        bool operator==(const AudioDevice &o) const { return name == o.name && label == o.label; }
    };
    // What mpv lists holds every device once per sound system (PipeWire, PulseAudio, ALSA ...): only the ones of the
    // system in use (`driver`, "" = the first good one) are of interest.
    static QVector<AudioDevice> usableDevices(const QVector<AudioDevice> &all, const QString &driver);
    // The list as mpv gives it, whenever it changed (public for the tests).
    void setKnownDevices(const QVector<AudioDevice> &all);

    int queueLength() const { return int(m_queue.size()); }
    int queuePosition() const { return hasCurrent() ? m_pos : -1; }
    bool canUndoClear() const { return m_order.isEmpty() && !m_undo.queue.isEmpty(); }
    TrackModel *queueModel() const { return m_queueModel; }
    QVector<Track> queueInPlayOrder() const;

    // Replace the queue and start playing queue[start].
    void setQueue(const QVector<Track> &tracks, int start);

    // Goes on where another device was: this queue (in play order), this song, this far into it.
    void continueFrom(const QVector<Track> &tracks, int index, qint64 position, bool shuffle, int repeat);

    // Remember the queue, the song and how far into it you were, and bring it back after a restart
    // (paused, at that point). Call once at start-up, after setTrackLookup(); nothing is saved
    // before that. Returns false when there was nothing to bring back.
    // With restore = false the session is only kept from now on, not brought back.
    bool restoreSession(bool restore = true);
    // Writes the session now (it is also written shortly after every change and every 5 s while playing).
    void saveSession();

    // Needed by the id based queue slots below (QML can only pass ids).
    void setTrackLookup(std::function<Track(qint64)> lookup) { m_lookup = std::move(lookup); }

    // Queue editing. With nothing playing, both start playing the tracks.
    void playNext(const QVector<Track> &tracks);  // right after the current track
    void enqueue(const QVector<Track> &tracks);   // at the end

public slots:
    // Queue everything the model currently shows and start at `row`.
    void playModel(TrackModel *model, int row);
    // These songs (ids from the library) as the queue, starting at `start`.
    void playIds(const QVariantList &trackIds, int start);
    // Everything the model shows, shuffled, starting at a random track.
    void shuffleModel(TrackModel *model);
    void playNextIds(const QVariantList &trackIds);
    void enqueueIds(const QVariantList &trackIds);
    void playNextModel(TrackModel *model);
    void enqueueModel(TrackModel *model);
    // Row numbers refer to the queue as shown on the Queue page (play order).
    void jumpTo(int queueRow);
    void removeFromQueue(int queueRow);
    // Drag and drop in the queue (rows in play order). moveInQueue keeps the playing song playing;
    // insertIdsAt puts songs in front of `queueRow` (at the end if it is past the last row).
    void moveInQueue(int from, int to);
    void insertIdsAt(const QVariantList &trackIds, int queueRow);
    void clearQueue();
    // Puts the cleared queue back, with the same song at the same point (playing again if it was playing).
    void undoClearQueue();
    // Tags of these tracks changed: take the new values from the library, so the
    // bar, the queue and MPRIS show them.
    void refreshTracks(const QList<qint64> &ids);
    void play();
    void pause();
    void toggle();
    void stop();
    void next();
    void previous();
    void seek(qint64 ms);
    void cycleRepeat();
    void toggleMute();

signals:
    void stateChanged();
    void currentChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void speedChanged();
    void modesChanged();
    void queueChanged();
    // The position jumped (a user seek, or the track looped back to its start).
    // MPRIS clients extrapolate the position themselves and only resync on Seeked.
    void seeked(qint64 ms);
    void errorOccurred(const QString &message);
    void crossfadingChanged();
    void audioDevicesChanged();

private slots:
    void processEvents();
    void drainSpare();
    void fadeTick();
    void pollPosition();

private:
    void loadAt(int orderPos);
    void prepareNext();
    void reprepareNext();
    int nextOrderPos() const;
    void rebuildOrderKeepingCurrent();
    void syncQueueModel();
    void queueEdited(); // after any change to the order: refresh model + next track
    QVector<Track> idsToTracks(const QVariantList &ids) const;
    void handlePlaylistPos();
    void updateState();
    void setPosition(qint64 ms);
    void command(const char *a0, const char *a1 = nullptr, const char *a2 = nullptr);
    void setFlag(const char *name, bool value);
public:
    // For the system's media buttons: mpv's client API is thread-safe, so these work from any thread even
    // while the Qt event loop is not running (Android, app in the background). The Player's own state
    // catches up from mpv's events when the loop runs again.
    void pauseFromAnyThread();
    void resumeFromAnyThread();
private:
    void applyLoopMode();
    void applyVolume(double inGain = 1.0, double outGain = 0.0);
    void maybeStartCrossfade(qint64 now);
    void abortFade();
    void loadSettings();
    void scheduleSessionSave();
    void saveSettings() const;

    mpv_handle *m_mpv = nullptr;
    mpv_handle *m_spare = nullptr; // the second mpv of a crossfade (made when first needed)
    QTimer m_fadeTimer;
    QElapsedTimer m_fadeClock;
    bool m_fading = false;
    qint64 m_fadeTotal = 0;
    qint64 m_fadeElapsed = 0;
    int m_crossfade = 0;
    bool m_crossfadeKeepAlbums = true;
    QTimer m_poll;
    QTimer m_settingsTimer;  // volume moves in many small steps: saved once it settles
    QTimer m_sessionTimer;   // coalesces the saves that follow a change
    QTimer m_sessionTick;    // keeps the position fresh while playing
    bool m_sessionTracking = false;
    qint64 m_pendingSeek = 0; // where the restored song starts, once mpv has opened it

    TrackModel *m_queueModel = nullptr;
    std::function<Track(qint64)> m_lookup;

    // what clearQueue() took away
    struct QueueSnapshot {
        QVector<Track> queue;
        QVector<int> order;
        int pos = -1;
        qint64 position = 0;
        bool wasPlaying = false;
    };
    QueueSnapshot m_undo;

    QVector<Track> m_queue;
    QVector<int> m_order; // play order: indices into m_queue
    int m_pos = -1;       // index into m_order of the current track
    int m_preparedPos = -1; // index into m_order that is appended to mpv, or -1

    State m_state = Stopped;
    bool m_idle = true;
    bool m_paused = false;
    qint64 m_position = 0;
    qint64 m_duration = 0;

    double m_volume = 0.8;
    double m_speed = 1.0;
    bool m_muted = false;
    bool m_shuffle = false;
    int m_repeat = RepeatOff;
    QString m_audioDevice = QStringLiteral("auto");
    QString m_audioDeviceLabel; // to name it while it is not connected
    QVector<AudioDevice> m_devices; // everything mpv lists; empty = not known yet
    bool deviceMissing() const;
    void applyAudioDevice();         // tells mpv, the default while the chosen one is missing
    void watchAudioDevices(bool on); // on the playing handle
    QString m_replayGain = QStringLiteral("track");
    QString m_audioFilter;
};
