#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

class Library;
class Player;
class SyncService;

// The player of a paired device, seen and controlled from this one, and going on with the music on the other device: the same
// queue, the same song, the same moment. SyncService carries the messages (its mode "remote").
//
//   other -> this    state  what is playing, how loud ... ; the position moves on by itself here in between
//                    queue  the songs around the current one, in play order
//                    cover  a small JPEG, when it is another one
//   this -> other    do     a button was pressed
//
//   continue here    take -> songs (the queue there), hold (pause!) -> held (where exactly): only then it starts here
//   play there       play (songs of this library, and the one to begin with) or add (to the queue there) -> given
//   continue there   this device pauses, give (queue and position) -> given (it plays there, or why not)
//
// So the two never play at once, and nothing is paused before it is known that the songs are on the other device. Songs that
// are not there are left out. Every device can do both; the lower half of this class is the side that is controlled.
class DeviceRemote : public QObject
{
    Q_OBJECT
    // the device this is about, empty = none (nothing is connected then)
    Q_PROPERTY(QString deviceId READ deviceId NOTIFY changed)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed) // why there is no connection, "" while it is being tried
    // {song (is there one?), title, artist, album, playing, duration, volume (-1 = its own business), muted, shuffle, repeat,
    //  index, length}
    Q_PROPERTY(QVariantMap there READ there NOTIFY stateChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(QString cover READ cover NOTIFY stateChanged) // for image://cover/, "" = none
    // [{title, artist, duration, index (in the whole queue)}]
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    Q_PROPERTY(bool moving READ moving NOTIFY changed) // the music is changing devices right now

public:
    static constexpr int kQueueShown = 600;

    DeviceRemote(Player *player, Library *library, SyncService *sync, const QString &dataDir, QObject *parent = nullptr);

    QString deviceId() const { return m_id; }
    QString deviceName() const;
    bool connected() const { return m_connected; }
    QString problem() const { return m_problem; }
    QVariantMap there() const { return m_there; }
    qint64 position() const;
    QString cover() const { return m_cover; }
    QVariantList queue() const { return m_queue; }
    bool moving() const { return !m_moving.isEmpty(); }

    // Connects, and again whenever the connection is lost, until close(). "" = the last one, or one that is in reach.
    Q_INVOKABLE void open(const QString &deviceId = QString());
    Q_INVOKABLE void close();
    // toggle | next | previous | seek (ms) | volume (0..1) | mute | shuffle | repeat | jump (index in the whole queue)
    Q_INVOKABLE void press(const QString &what, double value = 0);
    Q_INVOKABLE void continueHere();
    Q_INVOKABLE void continueThere();
    // Plays songs of this library on the other device, from the one at `index` on, or adds them to its queue. Connects for as
    // long as that takes when the device's page is not open. picked: that very song was asked for, it has to be there (for a
    // whole album the rest will do). Ends with played() or failed().
    Q_INVOKABLE void playThere(const QString &deviceId, const QVariantList &trackIds, int index = 0, bool add = false, bool picked = false);

    // What of a queue is in this library, in its order.
    struct Match {
        QVector<Track> songs;
        QHash<int, int> at; // index in the other queue -> in songs
        int missing = 0;
        // Where to go on: the song itself, else the next one that is here (-1 = none at all).
        int from(int index, int length) const;
    };

signals:
    void changed();
    void stateChanged();
    void positionChanged();
    void queueChanged();
    void moved(const QString &message);      // the music goes on on the other device
    void failed(const QString &message);
    void left(); // the music of this device plays on the other one now, whoever moved it: what is paused here is only left over
    void played(const QString &deviceId, const QString &message);
    // the song that was picked is not on the other device
    void notThere(const QString &deviceId, qint64 trackId, const QString &title);
    void arrived(const QString &from, const QString &message); // another device has handed its music over to this one

private:
    void tryOpen();
    void lost(const QString &message);
    void heard(const QJsonObject &o);
    void endMove();
    void readState(const QJsonObject &o);

    QJsonObject queueToSend() const;
    QJsonObject songsToSend(const QVector<Track> &songs) const;
    void sendPlay();
    Match match(const QJsonObject &o) const;
    static QString leftOut(const Match &m, bool current, const QString &title, const QString &where);

    // being controlled
    void visitorSaid(int visitor, const QJsonObject &o);
    void tellAll(const QJsonObject &o);
    QJsonObject state() const;
    QJsonObject queueWindow();
    void sendCover(int visitor); // 0 = everyone
    void doIt(const QString &what, double value);

    Player *m_player;
    Library *m_library;
    SyncService *m_sync;
    QString m_coverFile;

    QString m_id, m_problem;
    bool m_connected = false;
    int m_tries = 0;
    QTimer m_again, m_tick;
    QVariantMap m_there;
    qint64 m_position = 0;
    double m_speed = 1;
    QElapsedTimer m_since;
    QString m_cover;
    int m_coverCount = 0;
    QVariantList m_queue;
    double m_queueRevision = 0;
    QString m_moving; // "" | take | hold | give | play
    bool m_stay = false; // the page is open: the connection is kept
    QJsonObject m_play;  // what playThere() has to send once there is a connection
    bool m_playing = false, m_adding = false; // it is on its way; playing: not only added
    qint64 m_playId = 0;
    bool m_wasPlaying = false;
    Match m_match;
    QString m_songThere;
    int m_lengthThere = 0;
    QTimer m_moveTimer;

    QHash<int, QString> m_visitors; // names
    QTimer m_tellState, m_tellQueue, m_beat;
    int m_myQueue = 1;              // counts its changes
    int m_first = 0, m_last = 0;    // the part of it the others have
    qint64 m_coverOf = -1;
};
