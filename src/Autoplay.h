#pragma once

#include "Track.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QVector>

class AppSettings;
class Library;
class Player;

// "Keep playing when the queue ends": when the last song of the queue starts, one more song from the library that goes
// with what was playing is added behind it, and so on with every song. One at a time, so that songs you queue yourself
// come right after it, and the next song is known early enough for gapless playback and crossfade.
//
// It works from the library alone (nothing is looked up online): songs by the same artists, of the same genre or time,
// and songs you often heard close to these ones. Nothing is added while repeat is on.
class Autoplay : public QObject
{
    Q_OBJECT
public:
    Autoplay(Player *player, Library *library, AppSettings *settings, QObject *parent = nullptr);

    struct Heard {
        qint64 trackId = 0;
        qint64 at = 0; // seconds since epoch
    };
    // How well each song of `library` goes with `seeds` (the newest last); the songs in `skip` are left out, and so are
    // the ones that have nothing in common with the seeds.
    static QHash<qint64, double> scores(const QVector<Track> &library, const QVector<Track> &seeds,
                                        const QVector<Heard> &heard, const QSet<qint64> &skip);

private:
    void schedule();
    void topUp();
    qint64 pick() const;

    Player *m_player;
    Library *m_library;
    AppSettings *m_settings;
    bool m_pending = false;
    QVector<qint64> m_added; // what this has put into the queue lately: not suggested again when it is taken out
};
