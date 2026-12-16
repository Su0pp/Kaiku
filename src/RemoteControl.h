#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

#include <functional>

class Library;
class LyricsController;
class Player;
class QLocalSocket;

// Controls the running Kaiku from a terminal or a script (a Quickshell bar, a key binding): `kaiku --ctl <command>`
// talks to the Kaiku that is running through the same socket "Open with Kaiku" uses. MPRIS already gives players
// the basics; this adds what it has no place for, mainly the line of the lyrics being sung, and a stream of changes
// that needs no polling.
//
//   kaiku --ctl status              what is playing, as one line of JSON
//   kaiku --ctl lyric               the line being sung now (empty when there is none)
//   kaiku --ctl lyrics [json|lrc|lyricsfile]
//                                   all the lyrics of the song: json = every line with its timestamp (and the words
//                                   of a word-synced Lyricsfile with theirs), or the lyrics as LRC / Lyricsfile text
//   kaiku --ctl watch [status|lyric|lyrics|queue]  keeps running and prints a line each time that changes
//                                   (lyrics: the whole json again whenever other lyrics are loaded)
//   kaiku --ctl play | pause | toggle | stop | next | prev
//   kaiku --ctl seek <+s|-s|s>      seconds, relative with a sign
//   kaiku --ctl volume <+n|-n|n>    percent
//   kaiku --ctl shuffle [on|off|toggle]
//   kaiku --ctl repeat [off|all|one|cycle]
//   kaiku --ctl favorite [on|off|toggle]   the heart of the current song
//   kaiku --ctl queue               the queue: every song with its place, and which one is playing
//   kaiku --ctl search <text> [--limit n]   songs, albums, artists and playlists that match, as JSON
//   kaiku --ctl play [--song|--album|--artist|--playlist] <text|file>   replaces the queue and plays it
//   kaiku --ctl enqueue | playnext [--song|--album|--artist|--playlist] <text|file>   adds to the queue
//   kaiku --ctl jump <n> | remove <n>       a place of the queue (1 = the first)
//   kaiku --ctl clearqueue | shuffleall | mute [on|off|toggle] | speed <x>
//   kaiku --ctl show | hide | quit
class RemoteControl : public QObject
{
    Q_OBJECT
public:
    RemoteControl(Player *player, LyricsController *lyrics, Library *library, QObject *parent = nullptr);

    // "show", "hide" or "quit": what only the window's owner can do.
    void setWindowActions(std::function<void(const QString &)> actions) { m_window = std::move(actions); }

    // A request from `kaiku --ctl ...`: {"ctl": "status", "args": ["..."]}. Answers on the socket (one line of JSON),
    // then closes it; "watch" keeps it and writes a line whenever something changes.
    void handle(const QJsonObject &request, QLocalSocket *socket);

    QJsonObject status() const;
    // The line of the lyrics being sung now: synced lyrics, a line that has started; else "".
    QString lyricLine() const;
    // All the lyrics as JSON: {"status","source","synced","wordSynced","instrumental","title","artist","lines":[{"t","text","words":[{"t","text"}]}]}
    QJsonObject lyricsDocument() const;
    // The queue in play order: {"position": index of the playing song or -1, "length", "tracks": [{index, id, title, artist, album, duration, current}]}
    QJsonObject queueDocument() const;

    // The command line side: runs `kaiku --ctl <args>`, prints the answer, returns the exit code.
    static int runClient(const QStringList &args);

private:
    QJsonObject run(const QString &command, const QStringList &args);
    void changed();
    void push();

    struct Watcher {
        QPointer<QLocalSocket> socket;
        QString what; // "status" | "lyric"
        QString last;
    };

    Player *m_player;
    LyricsController *m_lyrics;
    Library *m_library;
    std::function<void(const QString &)> m_window;
    QList<Watcher> m_watchers;
    QTimer m_pushTimer; // several changes at once (a new song) make one line
};
