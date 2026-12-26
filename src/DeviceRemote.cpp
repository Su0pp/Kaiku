#include "DeviceRemote.h"

#include "Library.h"
#include "Player.h"
#include "SyncCompare.h"
#include "SyncService.h"
#include "SyncTransfer.h"
#include "CoverCache.h"
#include "TrackMatcher.h"
#include "TrackModel.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kAgainMs = 3000;
constexpr int kBeatMs = 3000;   // the position is told again this often while it plays: clocks drift, files open slowly
constexpr int kMoveMs = 20000;  // no answer for this long: the music stays where it was
constexpr int kCoverSide = 640;

QString what(const QJsonObject &o) { return o.value(QStringLiteral("what")).toString(); }
QJsonObject message(const char *w, QJsonObject o = {})
{
    o.insert(QStringLiteral("what"), QLatin1String(w));
    return o;
}
int clampedIndex(const QJsonValue &v) { return std::clamp(v.toInt(), 0, 10000000); }
} // namespace

DeviceRemote::DeviceRemote(Player *player, Library *library, SyncService *sync, const QString &dataDir, QObject *parent)
    : QObject(parent), m_player(player), m_library(library), m_sync(sync), m_coverFile(dataDir + QStringLiteral("/remote-cover.jpg"))
{
    m_again.setSingleShot(true);
    m_again.setInterval(kAgainMs);
    connect(&m_again, &QTimer::timeout, this, &DeviceRemote::tryOpen);
    m_tick.setInterval(250);
    connect(&m_tick, &QTimer::timeout, this, &DeviceRemote::positionChanged);
    m_moveTimer.setSingleShot(true);
    m_moveTimer.setInterval(kMoveMs);
    connect(&m_moveTimer, &QTimer::timeout, this, [this] {
        const QString name = deviceName();
        endMove();
        if (!m_stay)
            close();
        emit failed(tr("%1 does not answer").arg(name));
    });
    connect(sync, &SyncService::remoteOpened, this, [this] {
        m_connected = true;
        m_problem.clear();
        m_tries = 0;
        m_sync->tellRemote(message("watch"));
        QSettings().setValue(QStringLiteral("remote/last"), m_id);
        emit changed();
        sendPlay();
    });
    connect(sync, &SyncService::remoteClosed, this, &DeviceRemote::lost);
    connect(sync, &SyncService::remoteHeard, this, &DeviceRemote::heard);
    connect(sync, &SyncService::changed, this, [this] {
        if (!m_id.isEmpty() && (!m_sync->enabled() || deviceName().isEmpty()))
            close(); // sync was turned off, or the device forgotten
    });

    // being controlled
    connect(sync, &SyncService::visitorCame, this, [this](int v, const QString &name) { m_visitors.insert(v, name); });
    connect(sync, &SyncService::visitorLeft, this, [this](int v) {
        m_visitors.remove(v);
        if (m_visitors.isEmpty())
            m_beat.stop();
    });
    connect(sync, &SyncService::visitorHeard, this, &DeviceRemote::visitorSaid);
    m_tellState.setSingleShot(true);
    m_tellState.setInterval(20); // (one song change is several signals)
    connect(&m_tellState, &QTimer::timeout, this, [this] {
        tellAll(state());
        const int pos = m_player->queuePosition();
        if (pos >= 0 && m_player->queueLength() > m_last - m_first && (pos < m_first || (pos >= m_last - 1 && m_last < m_player->queueLength())))
            m_tellQueue.start(); // it has played out of the part they know
        if (m_player->currentId() != m_coverOf)
            sendCover(0);
    });
    m_tellQueue.setSingleShot(true);
    m_tellQueue.setInterval(60);
    connect(&m_tellQueue, &QTimer::timeout, this, [this] { tellAll(queueWindow()); });
    m_beat.setInterval(kBeatMs);
    connect(&m_beat, &QTimer::timeout, this, [this] {
        if (m_player->playing())
            tellAll(state());
    });
    const auto soon = [this] {
        if (!m_visitors.isEmpty() && !m_tellState.isActive())
            m_tellState.start();
    };
    connect(player, &Player::stateChanged, this, soon);
    connect(player, &Player::currentChanged, this, soon);
    connect(player, &Player::durationChanged, this, soon);
    connect(player, &Player::volumeChanged, this, soon);
    connect(player, &Player::speedChanged, this, soon);
    connect(player, &Player::modesChanged, this, soon);
    connect(player, &Player::seeked, this, soon);
    connect(player, &Player::queueChanged, this, [this, soon] {
        ++m_myQueue;
        if (!m_visitors.isEmpty())
            m_tellQueue.start();
        soon();
    });
}

// ---------------------------------------------------------------------------
// controlling another device
// ---------------------------------------------------------------------------

QString DeviceRemote::deviceName() const
{
    for (const QVariant &d : m_sync->devices())
        if (const QVariantMap m = d.toMap(); m.value(QStringLiteral("id")) == m_id && m.value(QStringLiteral("paired")).toBool())
            return m.value(QStringLiteral("name")).toString();
    return {};
}

void DeviceRemote::open(const QString &deviceId)
{
    QString id = deviceId;
    if (id.isEmpty()) {
        const QString last = QSettings().value(QStringLiteral("remote/last")).toString();
        int best = 0;
        for (const QVariant &d : m_sync->devices()) {
            const QVariantMap m = d.toMap();
            if (!m.value(QStringLiteral("paired")).toBool())
                continue;
            const QString one = m.value(QStringLiteral("id")).toString();
            const int score = 1 + 4 * m.value(QStringLiteral("online")).toBool() + 2 * (one == last);
            if (score > best) {
                best = score;
                id = one;
            }
        }
    }
    if (id == m_id && !id.isEmpty()) {
        m_stay = true;
        return;
    }
    close();
    if (id.isEmpty())
        return;
    m_stay = true;
    m_id = id;
    m_tries = 0;
    tryOpen();
}

void DeviceRemote::close()
{
    if (m_id.isEmpty())
        return;
    if (m_stay && m_moving == QLatin1String("play")) {
        m_stay = false; // (the page is closed while songs are on their way: they still get there)
        return;
    }
    m_stay = false;
    m_play = {};
    endMove();
    m_again.stop();
    m_tick.stop();
    m_sync->closeRemote();
    m_connected = false;
    m_id.clear();
    m_problem.clear();
    m_there.clear();
    m_cover.clear();
    m_queue.clear();
    emit changed();
    emit stateChanged();
    emit queueChanged();
}

void DeviceRemote::tryOpen()
{
    if (m_id.isEmpty())
        return;
    // (asking the whole network every few seconds would be rude)
    const QString no = m_sync->openRemote(m_id, m_tries++ % 6 == 0);
    if (!no.isEmpty())
        lost(no);
    else
        emit changed();
}

void DeviceRemote::lost(const QString &message)
{
    if (m_id.isEmpty())
        return;
    const bool was = std::exchange(m_connected, false);
    m_problem = message.isEmpty() ? tr("The connection was lost") : message;
    m_tick.stop();
    if (!m_moving.isEmpty()) {
        const QString why = m_problem;
        endMove();
        emit failed(why);
        if (!m_stay) {
            close();
            return;
        }
    }
    if (was) {
        m_there.clear();
        m_cover.clear();
        m_queue.clear();
        emit stateChanged();
        emit queueChanged();
    }
    m_again.start();
    emit changed();
}

qint64 DeviceRemote::position() const
{
    if (!m_there.value(QStringLiteral("playing")).toBool())
        return m_position;
    const qint64 now = m_position + qint64(double(m_since.elapsed()) * m_speed);
    const qint64 length = m_there.value(QStringLiteral("duration")).toLongLong();
    return length > 0 ? std::min(now, length) : now;
}

void DeviceRemote::readState(const QJsonObject &o)
{
    m_there = o.toVariantMap();
    m_there.remove(QStringLiteral("what"));
    m_there.remove(QStringLiteral("t"));
    m_position = qint64(o.value(QStringLiteral("position")).toDouble());
    m_speed = std::clamp(o.value(QStringLiteral("speed")).toDouble(1), 0.1, 10.0);
    m_since.start();
    if (o.value(QStringLiteral("playing")).toBool())
        m_tick.start();
    else
        m_tick.stop();
    emit stateChanged();
    emit positionChanged();
}

void DeviceRemote::press(const QString &button, double value)
{
    if (!m_connected)
        return;
    m_sync->tellRemote(message("do", {{QStringLiteral("button"), button}, {QStringLiteral("value"), value}, {QStringLiteral("queue"), m_queueRevision}}));
    if (button == QLatin1String("seek")) { // (the handle must not jump back until the answer is here)
        m_position = qint64(value);
        m_since.start();
        emit positionChanged();
    }
}

void DeviceRemote::heard(const QJsonObject &o)
{
    const QString w = what(o);
    if (w == QLatin1String("state")) {
        readState(o);
    } else if (w == QLatin1String("queue")) {
        m_queueRevision = o.value(QStringLiteral("revision")).toDouble();
        const int first = clampedIndex(o.value(QStringLiteral("first")));
        m_queue.clear();
        const QJsonArray songs = o.value(QStringLiteral("songs")).toArray();
        for (int i = 0; i < songs.size() && i < kQueueShown; ++i) {
            const QJsonArray s = songs.at(i).toArray();
            m_queue << QVariantMap{{QStringLiteral("title"), s.at(0).toString()}, {QStringLiteral("artist"), s.at(1).toString()},
                                   {QStringLiteral("duration"), s.at(2).toDouble()}, {QStringLiteral("index"), first + i}};
        }
        emit queueChanged();
    } else if (w == QLatin1String("cover")) {
        const QByteArray jpeg = QByteArray::fromBase64(o.value(QStringLiteral("jpeg")).toString().toLatin1());
        QFile f(m_coverFile);
        m_cover.clear();
        // (named after a count: the image provider keeps what it has seen under a name)
        if (!jpeg.isEmpty() && f.open(QIODevice::WriteOnly) && f.write(jpeg) == jpeg.size())
            m_cover = QStringLiteral("file-") + QString::fromLatin1(m_coverFile.toUtf8().toHex()) + QStringLiteral("-r%1").arg(++m_coverCount);
        f.close();
        emit stateChanged();
    } else if (w == QLatin1String("songs") && m_moving == QLatin1String("take")) {
        m_lengthThere = clampedIndex(o.value(QStringLiteral("length")));
        m_songThere = o.value(QStringLiteral("song")).toString();
        m_match = match(o);
        if (m_match.from(clampedIndex(o.value(QStringLiteral("index"))), m_lengthThere) < 0) {
            endMove();
            emit failed(m_lengthThere == 0 ? tr("Nothing is playing on %1").arg(deviceName()) : tr("None of these songs are on this device"));
            return;
        }
        m_moving = QStringLiteral("hold");
        m_sync->tellRemote(message("hold"));
    } else if (w == QLatin1String("held") && m_moving == QLatin1String("hold")) {
        const int index = clampedIndex(o.value(QStringLiteral("index")));
        const int start = m_match.from(index, m_lengthThere);
        const bool same = m_match.at.contains(index);
        const Match m = std::exchange(m_match, Match());
        endMove();
        m_player->continueFrom(m.songs, start, same ? qint64(o.value(QStringLiteral("position")).toDouble()) : 0,
                               o.value(QStringLiteral("shuffle")).toBool(), std::clamp(o.value(QStringLiteral("repeat")).toInt(), 0, 2));
        emit moved(tr("Playing on this device") + leftOut(m, same, o.value(QStringLiteral("song")).toString(), tr("this device")));
    } else if (w == QLatin1String("given") && m_moving == QLatin1String("play")) {
        const QString no = o.value(QStringLiteral("no")).toString(), name = deviceName(), id = m_id;
        const bool added = m_adding;
        Match m;
        m.missing = clampedIndex(o.value(QStringLiteral("missing")));
        endMove();
        if (!m_stay)
            close();
        if (no == QLatin1String("song"))
            emit notThere(id, m_playId, m_songThere);
        else if (!no.isEmpty())
            emit failed(tr("None of these songs are on %1").arg(name));
        else {
            if (!added) {
                m_player->pause(); // (not both at once)
                emit left();
            }
            emit played(id, (added ? tr("Added to the queue on %1") : tr("Playing on %1")).arg(name) + leftOut(m, true, QString(), name));
        }
    } else if (w == QLatin1String("given") && m_moving == QLatin1String("give")) {
        const QString no = o.value(QStringLiteral("no")).toString();
        if (no.isEmpty())
            m_wasPlaying = false; // it plays there now
        endMove();
        Match m;
        m.missing = clampedIndex(o.value(QStringLiteral("missing")));
        if (no.isEmpty())
            emit left();
        if (no.isEmpty())
            emit moved(tr("Playing on %1").arg(deviceName()) + leftOut(m, o.value(QStringLiteral("same")).toBool(), m_songThere, deviceName()));
        else
            emit failed(no == QLatin1String("songs") ? tr("None of these songs are on %1").arg(deviceName()) : tr("%1 cannot play this").arg(deviceName()));
    }
}

QString DeviceRemote::leftOut(const Match &m, bool current, const QString &title, const QString &where)
{
    if (!current && m.missing > 1)
        return QStringLiteral(". ") + tr("“%1” is not on %2, so it goes on with the next song. %3 songs are left out in all").arg(title, where).arg(m.missing);
    if (!current)
        return QStringLiteral(". ") + tr("“%1” is not on %2, so it goes on with the next song").arg(title, where);
    if (m.missing == 1)
        return QStringLiteral(". ") + tr("1 song is not on %1 and was left out").arg(where);
    return m.missing > 0 ? QStringLiteral(". ") + tr("%1 songs are not on %2 and were left out").arg(m.missing).arg(where) : QString();
}

void DeviceRemote::endMove()
{
    if (m_moving == QLatin1String("give") && std::exchange(m_wasPlaying, false))
        m_player->play(); // nothing came of it: it goes on here
    m_moveTimer.stop();
    m_play = {};
    if (!m_moving.isEmpty()) {
        m_moving.clear();
        emit changed();
    }
}

void DeviceRemote::continueHere()
{
    if (!m_connected || moving())
        return;
    m_moving = QStringLiteral("take");
    m_moveTimer.start();
    m_sync->tellRemote(message("take"));
    emit changed();
}

void DeviceRemote::continueThere()
{
    if (!m_connected || moving() || !m_player->hasCurrent())
        return;
    m_moving = QStringLiteral("give");
    m_moveTimer.start();
    m_wasPlaying = m_player->playing();
    m_songThere = m_player->title();
    const QJsonObject o = queueToSend(); // (with the position of this moment)
    m_player->pause();
    m_sync->tellRemote(message("give", o));
    emit changed();
}

void DeviceRemote::playThere(const QString &deviceId, const QVariantList &trackIds, int index, bool add, bool picked)
{
    if (moving())
        return;
    QVector<Track> songs;
    for (const QVariant &v : trackIds)
        songs.append(m_library->trackById(v.toLongLong()));
    if (index < 0 || index >= songs.size())
        return;
    const QString no = m_sync->playProblem(deviceId);
    if (!no.isEmpty()) {
        emit failed(no);
        return;
    }
    if (deviceId != m_id) {
        close();
        m_id = deviceId;
    }
    m_songThere = songs.at(index).displayTitle();
    m_playId = songs.at(index).id;
    m_adding = add;
    m_play = songsToSend(songs);
    m_play.insert(QStringLiteral("index"), index);
    m_play.insert(QStringLiteral("exact"), picked);
    m_moving = QStringLiteral("play");
    m_moveTimer.start();
    emit changed();
    if (m_connected) {
        sendPlay();
    } else {
        m_again.stop();
        m_tries = 1; // (it has just been seen: no need to look around)
        tryOpen();
    }
}

void DeviceRemote::sendPlay()
{
    if (!m_play.isEmpty())
        m_sync->tellRemote(message(m_adding ? "add" : "play", std::exchange(m_play, {})));
}

// ---------------------------------------------------------------------------
// a queue on its way
// ---------------------------------------------------------------------------

QJsonObject DeviceRemote::songsToSend(const QVector<Track> &order) const
{
    QVector<CompareSong> songs;
    QJsonArray places; // (songs opened from outside the library have none and stay here: the places keep the count right)
    for (int i = 0; i < order.size(); ++i) {
        CompareSong s;
        s.track = m_library->trackById(order.at(i).id);
        if (!s.track.isValid())
            continue;
        const QString path = m_library->pathInLibrary(s.track.path), safe = SyncTransfer::safePath(path);
        s.track.path = QLatin1Char('/') + (safe.isEmpty() ? path : safe);
        songs.append(s);
        places.append(i);
    }
    return {{QStringLiteral("songs"), SyncCompare::toJson(songs)},
            {QStringLiteral("places"), places},
            {QStringLiteral("length"), int(order.size())}};
}

QJsonObject DeviceRemote::queueToSend() const
{
    QJsonObject o = songsToSend(m_player->queueInPlayOrder());
    o.insert(QStringLiteral("index"), std::max(0, m_player->queuePosition()));
    o.insert(QStringLiteral("song"), m_player->title());
    o.insert(QStringLiteral("position"), double(m_player->exactPosition()));
    o.insert(QStringLiteral("shuffle"), m_player->shuffle());
    o.insert(QStringLiteral("repeat"), m_player->repeatMode());
    return o;
}

DeviceRemote::Match DeviceRemote::match(const QJsonObject &o) const
{
    Match m;
    const QVector<CompareSong> songs = SyncCompare::fromJson(o.value(QStringLiteral("songs")).toArray());
    const QJsonArray places = o.value(QStringLiteral("places")).toArray();
    const SongFinder finder(m_library->tracks()->allTracks());
    for (int i = 0; i < songs.size() && i < places.size(); ++i) {
        const Track &t = songs.at(i).track;
        const Track mine = finder.find(t.path, t.title, t.artist, t.album, t.durationMs);
        if (!mine.isValid())
            continue;
        m.at.insert(places.at(i).toInt(), int(m.songs.size()));
        m.songs.append(mine);
    }
    m.missing = std::max(0, clampedIndex(o.value(QStringLiteral("length"))) - int(m.songs.size()));
    return m;
}

int DeviceRemote::Match::from(int index, int length) const
{
    if (songs.isEmpty())
        return -1;
    for (int i = index; i < length; ++i)
        if (const auto it = at.constFind(i); it != at.cend())
            return *it;
    return 0; // nothing after it: from the top
}

// ---------------------------------------------------------------------------
// being controlled
// ---------------------------------------------------------------------------

void DeviceRemote::tellAll(const QJsonObject &o)
{
    for (auto it = m_visitors.cbegin(); it != m_visitors.cend(); ++it)
        m_sync->tellVisitor(it.key(), o);
}

QJsonObject DeviceRemote::state() const
{
    return message("state", {{QStringLiteral("song"), m_player->hasCurrent()},
                             {QStringLiteral("title"), m_player->title()},
                             {QStringLiteral("artist"), m_player->artist()},
                             {QStringLiteral("album"), m_player->album()},
                             {QStringLiteral("playing"), m_player->playing()},
                             {QStringLiteral("position"), double(m_player->exactPosition())},
                             {QStringLiteral("speed"), m_player->speed()},
                             {QStringLiteral("duration"), double(m_player->duration())},
                             // (a phone has its volume keys and shows no volume of Kaiku's own: turned down from
                             // elsewhere it could not be turned up again there)
                             {QStringLiteral("volume"), m_sync->isMobile() ? -1.0 : m_player->volume()},
                             {QStringLiteral("muted"), m_player->muted()},
                             {QStringLiteral("shuffle"), m_player->shuffle()},
                             {QStringLiteral("repeat"), m_player->repeatMode()},
                             {QStringLiteral("index"), m_player->queuePosition()},
                             {QStringLiteral("length"), m_player->queueLength()}});
}

QJsonObject DeviceRemote::queueWindow()
{
    const QVector<Track> order = m_player->queueInPlayOrder();
    const int size = int(order.size());
    m_first = std::clamp(m_player->queuePosition() - kQueueShown / 4, 0, std::max(0, size - kQueueShown));
    m_last = std::min(size, m_first + kQueueShown);
    QJsonArray songs;
    for (int i = m_first; i < m_last; ++i)
        songs.append(QJsonArray{order.at(i).displayTitle(), order.at(i).displayArtist(), double(order.at(i).durationMs)});
    return message("queue", {{QStringLiteral("revision"), m_myQueue}, {QStringLiteral("first"), m_first}, {QStringLiteral("songs"), songs}});
}

void DeviceRemote::sendCover(int visitor)
{
    m_coverOf = m_player->currentId();
    QString jpeg;
    if (m_player->currentHasCover()) {
        QImage img = QImage(QUrl(CoverCache::artUrl(m_player->currentTrack())).toLocalFile());
        if (!img.isNull()) {
            if (img.width() > kCoverSide || img.height() > kCoverSide)
                img = img.scaled(kCoverSide, kCoverSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            img.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPG", 86);
            jpeg = QString::fromLatin1(bytes.toBase64());
        }
    }
    const QJsonObject o = message("cover", {{QStringLiteral("jpeg"), jpeg}});
    if (visitor)
        m_sync->tellVisitor(visitor, o);
    else
        tellAll(o);
}

void DeviceRemote::visitorSaid(int visitor, const QJsonObject &o)
{
    const QString w = what(o);
    if (w == QLatin1String("watch")) {
        m_sync->tellVisitor(visitor, state());
        m_sync->tellVisitor(visitor, queueWindow());
        sendCover(visitor);
        m_beat.start();
    } else if (w == QLatin1String("do")) {
        const QString button = o.value(QStringLiteral("button")).toString();
        if (button == QLatin1String("jump") && o.value(QStringLiteral("queue")).toDouble() != m_myQueue)
            return; // the queue has just changed: this would be another song (the new queue is on its way)
        doIt(button, o.value(QStringLiteral("value")).toDouble());
    } else if (w == QLatin1String("take")) {
        m_sync->tellVisitor(visitor, message("songs", queueToSend()));
    } else if (w == QLatin1String("hold")) {
        const QJsonObject at{{QStringLiteral("index"), std::max(0, m_player->queuePosition())},
                             {QStringLiteral("song"), m_player->title()},
                             {QStringLiteral("position"), double(m_player->exactPosition())},
                             {QStringLiteral("shuffle"), m_player->shuffle()},
                             {QStringLiteral("repeat"), m_player->repeatMode()}};
        m_player->pause();
        m_sync->tellVisitor(visitor, message("held", at));
        emit left();
    } else if (w == QLatin1String("play") || w == QLatin1String("add")) {
        const Match m = match(o);
        const int index = clampedIndex(o.value(QStringLiteral("index")));
        const int start = m.from(index, clampedIndex(o.value(QStringLiteral("length"))));
        const char *no = start < 0 && !o.value(QStringLiteral("exact")).toBool() ? "songs"
                         : o.value(QStringLiteral("exact")).toBool() && !m.at.contains(index) ? "song" : "";
        if (!*no && w == QLatin1String("play"))
            m_player->setQueue(m.songs, start); // (shuffle and repeat stay as they are here)
        else if (!*no)
            m_player->enqueue(m.songs);
        m_sync->tellVisitor(visitor, message("given", {{QStringLiteral("no"), QLatin1String(no)}, {QStringLiteral("missing"), m.missing}}));
    } else if (w == QLatin1String("give")) {
        const Match m = match(o);
        const int index = clampedIndex(o.value(QStringLiteral("index")));
        const int start = m.from(index, clampedIndex(o.value(QStringLiteral("length"))));
        if (start < 0) {
            m_sync->tellVisitor(visitor, message("given", {{QStringLiteral("no"), QStringLiteral("songs")}}));
            return;
        }
        const bool same = m.at.contains(index);
        m_player->continueFrom(m.songs, start, same ? qint64(o.value(QStringLiteral("position")).toDouble()) : 0,
                               o.value(QStringLiteral("shuffle")).toBool(), std::clamp(o.value(QStringLiteral("repeat")).toInt(), 0, 2));
        m_sync->tellVisitor(visitor, message("given", {{QStringLiteral("missing"), m.missing}, {QStringLiteral("same"), same}}));
        emit arrived(m_visitors.value(visitor), leftOut(m, same, o.value(QStringLiteral("song")).toString(), tr("this device")));
    }
}

void DeviceRemote::doIt(const QString &what, double value)
{
    if (!std::isfinite(value))
        return;
    if (what == QLatin1String("toggle"))
        m_player->toggle();
    else if (what == QLatin1String("next"))
        m_player->next();
    else if (what == QLatin1String("previous"))
        m_player->previous();
    else if (what == QLatin1String("seek"))
        m_player->seek(qint64(std::clamp(value, 0.0, double(std::max<qint64>(0, m_player->duration())))));
    else if (what == QLatin1String("shuffle"))
        m_player->setShuffle(!m_player->shuffle());
    else if (what == QLatin1String("repeat"))
        m_player->cycleRepeat();
    else if (what == QLatin1String("jump") && value >= 0 && value < m_player->queueLength())
        m_player->jumpTo(int(value));
    else if (what == QLatin1String("mute") && !m_sync->isMobile())
        m_player->toggleMute();
    else if (what == QLatin1String("volume") && !m_sync->isMobile()) {
        m_player->setMuted(false);
        m_player->setVolume(std::clamp(value, 0.0, 1.0));
    }
}
