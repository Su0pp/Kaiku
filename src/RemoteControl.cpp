#include "RemoteControl.h"

#include "CoverCache.h"
#include "Library.h"
#include "LyricsController.h"
#include "Player.h"
#include "SingleInstance.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QTextStream>
#include <QUrl>

#include <algorithm>
#include <cstdio>

namespace {
QString repeatName(int mode)
{
    return mode == Player::RepeatAll ? QStringLiteral("all") : mode == Player::RepeatOne ? QStringLiteral("one") : QStringLiteral("off");
}

// "+5" / "-5" / "5": relative or absolute; `ok` is false for anything else
double number(const QString &text, bool *relative, bool *ok)
{
    *relative = text.startsWith(QLatin1Char('+')) || text.startsWith(QLatin1Char('-'));
    return text.toDouble(ok);
}

QByteArray line(const QJsonObject &o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}
} // namespace

RemoteControl::RemoteControl(Player *player, LyricsController *lyrics, Library *library, QObject *parent)
    : QObject(parent), m_player(player), m_lyrics(lyrics), m_library(library)
{
    m_pushTimer.setSingleShot(true);
    m_pushTimer.setInterval(40);
    connect(&m_pushTimer, &QTimer::timeout, this, &RemoteControl::push);
    for (auto signal : {&Player::stateChanged, &Player::currentChanged, &Player::volumeChanged, &Player::modesChanged,
                        &Player::durationChanged})
        connect(m_player, signal, this, &RemoteControl::changed);
    connect(m_lyrics, &LyricsController::currentLineChanged, this, &RemoteControl::changed);
    connect(m_lyrics, &LyricsController::changed, this, &RemoteControl::changed);
    connect(m_player, &Player::queueChanged, this, &RemoteControl::changed);
    connect(m_player, &Player::speedChanged, this, &RemoteControl::changed);
    connect(m_library, &Library::favoritesChanged, this, &RemoteControl::changed);
}

QString RemoteControl::lyricLine() const
{
    if (!m_player->hasCurrent() || !m_lyrics->synced() || m_lyrics->status() != QLatin1String("ready"))
        return {};
    return m_lyrics->lineText(m_lyrics->currentLine()).trimmed();
}

QJsonObject RemoteControl::lyricsDocument() const
{
    const Lyrics &l = m_lyrics->lyrics();
    QJsonObject o;
    o[QStringLiteral("status")] = m_player->hasCurrent() ? m_lyrics->status() : QStringLiteral("idle");
    o[QStringLiteral("source")] = l.source;
    o[QStringLiteral("synced")] = l.synced;
    o[QStringLiteral("wordSynced")] = l.hasWords();
    o[QStringLiteral("instrumental")] = l.instrumental;
    if (m_player->hasCurrent()) {
        const Track t = m_player->currentTrack();
        o[QStringLiteral("id")] = double(t.id);
        o[QStringLiteral("title")] = t.displayTitle();
        o[QStringLiteral("artist")] = t.displayArtist();
    }
    QJsonArray lines;
    for (int i = 0; i < l.lines.size(); ++i) {
        const LyricLine &line = l.lines.at(i);
        QJsonObject jl{{QStringLiteral("t"), double(line.timeMs)}, {QStringLiteral("text"), line.text}};
        const QString roman = m_lyrics->romanText(i); // the line in Latin letters, for lyrics in other scripts
        if (!roman.isEmpty())
            jl[QStringLiteral("roman")] = roman;
        if (!line.words.isEmpty()) {
            QJsonArray words;
            const QStringList latin = m_lyrics->romanWords(i);
            for (int k = 0; k < line.words.size(); ++k) {
                QJsonObject word{{QStringLiteral("t"), double(line.words.at(k).timeMs)}, {QStringLiteral("text"), line.words.at(k).text}};
                if (k < latin.size())
                    word[QStringLiteral("roman")] = latin.at(k);
                words.append(word);
            }
            jl[QStringLiteral("words")] = words;
        }
        lines.append(jl);
    }
    o[QStringLiteral("lines")] = lines;
    return o;
}

QJsonObject RemoteControl::queueDocument() const
{
    QJsonArray tracks;
    const QVector<Track> order = m_player->queueInPlayOrder();
    const int playing = m_player->queuePosition();
    for (int i = 0; i < order.size(); ++i) {
        const Track &t = order.at(i);
        tracks.append(QJsonObject{{QStringLiteral("index"), i + 1},
                                  {QStringLiteral("id"), double(t.id)},
                                  {QStringLiteral("title"), t.displayTitle()},
                                  {QStringLiteral("artist"), t.displayArtist()},
                                  {QStringLiteral("album"), t.displayAlbum()},
                                  {QStringLiteral("duration"), double(t.durationMs)},
                                  {QStringLiteral("current"), i == playing}});
    }
    return {{QStringLiteral("position"), playing >= 0 ? playing + 1 : -1},
            {QStringLiteral("length"), int(order.size())},
            {QStringLiteral("tracks"), tracks}};
}

QJsonObject RemoteControl::status() const
{
    QJsonObject o;
    o[QStringLiteral("running")] = true;
    o[QStringLiteral("playing")] = m_player->playing();
    o[QStringLiteral("paused")] = m_player->paused();
    o[QStringLiteral("hasTrack")] = m_player->hasCurrent();
    o[QStringLiteral("volume")] = int(std::lround(m_player->volume() * 100));
    o[QStringLiteral("muted")] = m_player->muted();
    o[QStringLiteral("shuffle")] = m_player->shuffle();
    o[QStringLiteral("repeat")] = repeatName(m_player->repeatMode());
    o[QStringLiteral("queueLength")] = m_player->queueLength();
    o[QStringLiteral("speed")] = m_player->speed();
    if (m_player->hasCurrent()) {
        const Track t = m_player->currentTrack();
        o[QStringLiteral("id")] = double(t.id);
        o[QStringLiteral("title")] = t.displayTitle();
        o[QStringLiteral("artist")] = t.displayArtist();
        o[QStringLiteral("album")] = t.displayAlbum();
        o[QStringLiteral("path")] = t.path;
        o[QStringLiteral("position")] = double(m_player->position());
        o[QStringLiteral("duration")] = double(m_player->duration() > 0 ? m_player->duration() : t.durationMs);
        o[QStringLiteral("favorite")] = m_library->isFavorite(t.id);
        o[QStringLiteral("cover")] = t.hasCover ? QUrl(CoverCache::artUrl(t)).toLocalFile() : QString();
        o[QStringLiteral("lyric")] = lyricLine();
        o[QStringLiteral("lyricRoman")] = lyricLine().isEmpty() ? QString() : m_lyrics->romanText(m_lyrics->currentLine());
        o[QStringLiteral("lyricIndex")] = m_lyrics->synced() ? m_lyrics->currentLine() : -1;
        o[QStringLiteral("lyricWord")] = m_lyrics->currentWord();
        o[QStringLiteral("lyricsSource")] = m_lyrics->source();
        o[QStringLiteral("wordSynced")] = m_lyrics->wordSynced();
        o[QStringLiteral("lyricsSynced")] = m_lyrics->synced() && m_lyrics->status() == QLatin1String("ready");
    }
    return o;
}

QJsonObject RemoteControl::run(const QString &command, const QStringList &args)
{
    auto fail = [](const QString &why) { return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), why}}; };
    const QString arg = args.value(0).toLower();
    QJsonObject ok{{QStringLiteral("ok"), true}};

    if (command == QLatin1String("status"))
        return status();
    if (command == QLatin1String("lyric")) {
        ok[QStringLiteral("line")] = lyricLine();
        return ok;
    }
    if (command == QLatin1String("lyrics")) {
        const QString format = arg.isEmpty() ? QStringLiteral("json") : arg;
        const Lyrics &l = m_lyrics->lyrics();
        if (format == QLatin1String("json"))
            return lyricsDocument();
        if (!m_player->hasCurrent() || l.isEmpty())
            return fail(QStringLiteral("no lyrics"));
        const Track t = m_player->currentTrack();
        if (format == QLatin1String("lrc")) ok[QStringLiteral("text")] = l.toLrc();
        else if (format == QLatin1String("lyricsfile"))
            ok[QStringLiteral("text")] = l.toLyricsfile(t.displayTitle(), t.displayArtist(), t.displayAlbum(), t.durationMs);
        else return fail(QStringLiteral("lyrics: json, lrc or lyricsfile"));
        return ok;
    }
    if (command == QLatin1String("queue"))
        return queueDocument();
    if (command == QLatin1String("search") || command == QLatin1String("play") || command == QLatin1String("enqueue")
        || command == QLatin1String("playnext")) {
        // [--song|--album|--artist|--playlist] [--limit n] <text...>
        QString kind;
        int limit = 8;
        QStringList words;
        for (int i = 0; i < args.size(); ++i) {
            const QString a = args.at(i);
            if (a == QLatin1String("--song") || a == QLatin1String("--album") || a == QLatin1String("--artist") || a == QLatin1String("--playlist"))
                kind = a.mid(2);
            else if (a == QLatin1String("--limit") && i + 1 < args.size())
                limit = std::max(1, args.at(++i).toInt());
            else
                words << a;
        }
        const QString text = words.join(QLatin1Char(' ')).trimmed();
        if (command == QLatin1String("search")) {
            if (text.isEmpty()) return fail(QStringLiteral("search needs some text"));
            return QJsonObject::fromVariantMap(m_library->globalSearch(text, limit));
        }
        if (command == QLatin1String("play") && text.isEmpty()) {
            m_player->play(); // plain "play" resumes
            return ok;
        }
        if (text.isEmpty()) return fail(QStringLiteral("%1 needs a song, album, artist or playlist").arg(command));
        QString what;
        const QVector<Track> found = m_library->resolveRequest(kind, text, &what);
        if (found.isEmpty()) return fail(QStringLiteral("nothing found for \"%1\"").arg(text));
        if (command == QLatin1String("play")) m_player->setQueue(found, 0);
        else if (command == QLatin1String("enqueue")) m_player->enqueue(found);
        else m_player->playNext(found);
        ok[QStringLiteral("count")] = int(found.size());
        ok[QStringLiteral("message")] = what;
        return ok;
    }
    if (command == QLatin1String("jump") || command == QLatin1String("remove")) {
        bool good = false;
        const int n = args.value(0).toInt(&good);
        if (!good || n < 1 || n > m_player->queueLength())
            return fail(QStringLiteral("%1 needs a place of the queue, 1 to %2").arg(command).arg(m_player->queueLength()));
        if (command == QLatin1String("jump")) m_player->jumpTo(n - 1);
        else m_player->removeFromQueue(n - 1);
        return ok;
    }
    if (command == QLatin1String("clearqueue")) m_player->clearQueue();
    else if (command == QLatin1String("shuffleall")) m_player->shuffleModel(m_library->tracks());
    else if (command == QLatin1String("mute")) {
        if (arg.isEmpty() || arg == QLatin1String("toggle")) m_player->setMuted(!m_player->muted());
        else if (arg == QLatin1String("on") || arg == QLatin1String("off")) m_player->setMuted(arg == QLatin1String("on"));
        else return fail(QStringLiteral("mute: on, off or toggle"));
    } else if (command == QLatin1String("speed")) {
        bool good = false;
        const double v = args.value(0).toDouble(&good);
        if (!good || v < 0.25 || v > 4) return fail(QStringLiteral("speed needs a number from 0.25 to 4"));
        m_player->setSpeed(v);
    } else if (command == QLatin1String("pause")) m_player->pause();
    else if (command == QLatin1String("toggle")) m_player->toggle();
    else if (command == QLatin1String("stop")) m_player->stop();
    else if (command == QLatin1String("next")) m_player->next();
    else if (command == QLatin1String("prev") || command == QLatin1String("previous")) m_player->previous();
    else if (command == QLatin1String("seek")) {
        bool rel = false, good = false;
        const double s = number(args.value(0), &rel, &good);
        if (!good) return fail(QStringLiteral("seek needs seconds: +10, -10 or 30"));
        m_player->seek(qint64((rel ? m_player->position() / 1000.0 + s : s) * 1000));
    } else if (command == QLatin1String("volume")) {
        bool rel = false, good = false;
        const double v = number(args.value(0), &rel, &good);
        if (!good) return fail(QStringLiteral("volume needs a percent: 50, +5 or -5"));
        m_player->setVolume((rel ? m_player->volume() * 100 + v : v) / 100.0);
    } else if (command == QLatin1String("shuffle")) {
        if (arg.isEmpty() || arg == QLatin1String("toggle")) m_player->setShuffle(!m_player->shuffle());
        else if (arg == QLatin1String("on") || arg == QLatin1String("off")) m_player->setShuffle(arg == QLatin1String("on"));
        else return fail(QStringLiteral("shuffle: on, off or toggle"));
    } else if (command == QLatin1String("repeat")) {
        if (arg.isEmpty() || arg == QLatin1String("cycle")) m_player->cycleRepeat();
        else if (arg == QLatin1String("off")) m_player->setRepeatMode(Player::RepeatOff);
        else if (arg == QLatin1String("all")) m_player->setRepeatMode(Player::RepeatAll);
        else if (arg == QLatin1String("one")) m_player->setRepeatMode(Player::RepeatOne);
        else return fail(QStringLiteral("repeat: off, all, one or cycle"));
    } else if (command == QLatin1String("favorite")) {
        if (!m_player->hasCurrent()) return fail(QStringLiteral("nothing is playing"));
        const qint64 id = m_player->currentId();
        if (arg.isEmpty() || arg == QLatin1String("toggle")) m_library->toggleFavorite(id);
        else if (arg == QLatin1String("on") || arg == QLatin1String("off")) m_library->setFavorite(id, arg == QLatin1String("on"));
        else return fail(QStringLiteral("favorite: on, off or toggle"));
    } else if (command == QLatin1String("show") || command == QLatin1String("hide") || command == QLatin1String("quit")) {
        if (!m_window) return fail(QStringLiteral("no window"));
        m_window(command);
    } else {
        return fail(QStringLiteral("unknown command \"%1\"").arg(command));
    }
    return ok;
}

void RemoteControl::handle(const QJsonObject &request, QLocalSocket *socket)
{
    const QString command = request.value(QStringLiteral("ctl")).toString().toLower();
    QStringList args;
    for (const QJsonValue &v : request.value(QStringLiteral("args")).toArray())
        args << v.toString();

    if (command == QLatin1String("watch")) {
        const QString what = args.value(0).isEmpty() ? QStringLiteral("status") : args.value(0).toLower();
        if (what != QLatin1String("status") && what != QLatin1String("lyric") && what != QLatin1String("lyrics") && what != QLatin1String("queue")) {
            socket->write(line({{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("watch: status, lyric, lyrics or queue")}}));
            socket->disconnectFromServer();
            return;
        }
        m_watchers.append({socket, what, {}});
        push(); // what is the case now
        return;
    }
    socket->write(line(run(command, args)));
    socket->disconnectFromServer();
}

void RemoteControl::changed()
{
    if (!m_watchers.isEmpty())
        m_pushTimer.start();
}

void RemoteControl::push()
{
    m_watchers.removeIf([](const Watcher &w) { return !w.socket || w.socket->state() != QLocalSocket::ConnectedState; });
    for (Watcher &w : m_watchers) {
        const QByteArray out = w.what == QLatin1String("lyric")    ? line({{QStringLiteral("line"), lyricLine()}})
                               : w.what == QLatin1String("lyrics") ? line(lyricsDocument())
                               : w.what == QLatin1String("queue")  ? line(queueDocument())
                                                                   : line(status());
        if (QString::fromUtf8(out) == w.last)
            continue;
        w.last = QString::fromUtf8(out);
        w.socket->write(out);
    }
}

// ---------------------------------------------------------------------------------------------- the command line

int RemoteControl::runClient(const QStringList &args)
{
    QTextStream err(stderr);
    if (args.isEmpty() || args.first() == QLatin1String("help") || args.first() == QLatin1String("--help")) {
        QTextStream(stdout) << "kaiku --ctl <command>\n"
                               "  status                    what is playing, as JSON\n"
                               "  lyric                     the line being sung now\n"
                               "  lyrics [json|lrc|lyricsfile]  all the lyrics with timestamps (and word timings)\n"
                               "  watch [status|lyric|lyrics|queue]  keep running, print a line at every change\n"
                               "  play | pause | toggle | stop | next | prev\n"
                               "  seek <+s|-s|s>            seconds\n"
                               "  volume <+n|-n|n>          percent\n"
                               "  shuffle [on|off|toggle]   repeat [off|all|one|cycle]   favorite [on|off|toggle]\n"
                               "  queue                     the queue as JSON\n"
                               "  search <text> [--limit n]  what matches, as JSON\n"
                               "  play|enqueue|playnext [--song|--album|--artist|--playlist] <text or file>\n"
                               "  jump <n> | remove <n>     a place of the queue (1 = first)\n"
                               "  clearqueue | shuffleall | mute [on|off|toggle] | speed <x>\n"
                               "  show | hide | quit\n";
        return args.isEmpty() ? 1 : 0;
    }
    const QString command = args.first().toLower();
    QJsonArray rest;
    for (int i = 1; i < args.size(); ++i)
        rest.append(args.at(i));

    QLocalSocket socket;
    socket.connectToServer(SingleInstance::serverName());
    if (!socket.waitForConnected(1000)) {
        if (command == QLatin1String("status")) {
            std::fputs("{\"running\":false}\n", stdout);
            return 0;
        }
        if (command == QLatin1String("lyric")) {
            std::fputs("\n", stdout);
            return 0;
        }
        err << "Kaiku is not running\n";
        return 2;
    }
    socket.write(line({{QStringLiteral("ctl"), command}, {QStringLiteral("args"), rest}}));
    socket.flush();

    const bool streaming = command == QLatin1String("watch");
    const bool lyricOnly = command == QLatin1String("lyric") || (streaming && args.value(1).toLower() == QLatin1String("lyric"));
    int code = 0;
    QByteArray buffer;
    auto emitLine = [&](const QByteArray &raw) {
        const QJsonObject o = QJsonDocument::fromJson(raw).object();
        if (o.contains(QStringLiteral("ok")) && !o.value(QStringLiteral("ok")).toBool()) {
            err << o.value(QStringLiteral("error")).toString() << "\n";
            code = 1;
            return;
        }
        if (lyricOnly)
            std::fputs((o.value(QStringLiteral("line")).toString().toUtf8() + '\n').constData(), stdout);
        else if (o.contains(QStringLiteral("message")) && !streaming)
            std::fputs((o.value(QStringLiteral("message")).toString().toUtf8() + '\n').constData(), stdout);
        else if (o.contains(QStringLiteral("text")))
            std::fputs(o.value(QStringLiteral("text")).toString().toUtf8().constData(), stdout); // lrc / lyricsfile as is
        else if (command == QLatin1String("status") || command == QLatin1String("lyrics") || command == QLatin1String("queue")
                 || command == QLatin1String("search") || streaming)
            std::fputs((raw.trimmed() + '\n').constData(), stdout);
        std::fflush(stdout);
    };
    while (true) {
        if (!socket.waitForReadyRead(streaming ? -1 : 3000)) {
            if (socket.state() != QLocalSocket::ConnectedState && socket.bytesAvailable() == 0)
                break; // closed
            if (!streaming) {
                err << "no answer from Kaiku\n";
                return 1;
            }
        }
        buffer += socket.readAll();
        int nl;
        while ((nl = buffer.indexOf('\n')) >= 0) {
            emitLine(buffer.left(nl));
            buffer.remove(0, nl + 1);
        }
    }
    if (!buffer.trimmed().isEmpty())
        emitLine(buffer);
    return code;
}
