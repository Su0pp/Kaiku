#include "Player.h"

#include "MpvPlatform.h"
#include "TrackModel.h"

#include <utility>
#include <mpv/client.h>

#include <QRandomGenerator>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <QFileInfo>

namespace {

void wakeup(void *ctx)
{
    // Called from an mpv thread; hop over to the Qt thread.
    QMetaObject::invokeMethod(static_cast<Player *>(ctx), "processEvents", Qt::QueuedConnection);
}

} // namespace

namespace {

void wakeupSpare(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<Player *>(ctx), "drainSpare", Qt::QueuedConnection);
}

// An initialised mpv for playing songs (no events set up yet), or null.
mpv_handle *makeMpv()
{
    mpv_handle *h = mpv_create();
    if (!h) {
        qWarning("Player: mpv_create() failed");
        return nullptr;
    }
    auto opt = [h](const char *name, const char *value) {
        if (mpv_set_option_string(h, name, value) < 0)
            qWarning("Player: mpv option %s=%s was rejected", name, value);
    };

    opt("vid", "no");
    opt("audio-display", "no");
    opt("idle", "yes");
    opt("keep-open", "no");
    opt("load-scripts", "no");
    opt("ytdl", "no");
    // mpv's own scripts (its console, statistics, menus): Kaiku shows none of them, and each is a Lua engine with a thread.
    // Which there are depends on mpv's version, so an unknown one is no reason to complain.
    for (const char *script : {"osc", "load-osd-console", "load-console", "load-stats-overlay", "load-auto-profiles", "load-select",
                               "load-positioning", "load-commands", "load-context-menu"})
        mpv_set_option_string(h, script, "no");
    opt("input-default-bindings", "no");
    opt("input-vo-keyboard", "no");
    opt("audio-client-name", "Kaiku");
    opt("gapless-audio", "yes");
    opt("prefetch-playlist", "yes");
    opt("volume-max", "100");

    // Tests (and odd setups) can force an audio output, e.g. KAIKU_AO=null.
    const QByteArray ao = qgetenv("KAIKU_AO");
    if (!ao.isEmpty())
        opt("ao", ao.constData());

    MpvPlatform::prepare(h, true);
    if (mpv_initialize(h) < 0) {
        qWarning("Player: mpv_initialize() failed");
        mpv_terminate_destroy(h);
        return nullptr;
    }
    return h;
}

constexpr uint64_t kDeviceListReply = 1; // tells the answer to refreshAudioDevices()
constexpr uint64_t kDeviceWatch = 2;

QVector<Player::AudioDevice> readDevices(const mpv_node &list)
{
    QVector<Player::AudioDevice> out;
    if (list.format != MPV_FORMAT_NODE_ARRAY)
        return out;
    for (int i = 0; i < list.u.list->num; ++i) {
        const mpv_node &n = list.u.list->values[i];
        if (n.format != MPV_FORMAT_NODE_MAP)
            continue;
        Player::AudioDevice d;
        for (int k = 0; k < n.u.list->num; ++k) {
            const mpv_node &v = n.u.list->values[k];
            if (v.format != MPV_FORMAT_STRING)
                continue;
            if (qstrcmp(n.u.list->keys[k], "name") == 0)
                d.name = QString::fromUtf8(v.u.string);
            else if (qstrcmp(n.u.list->keys[k], "description") == 0)
                d.label = QString::fromUtf8(v.u.string);
        }
        out.append(d);
    }
    return out;
}

} // namespace

Player::Player(QObject *parent)
    : QObject(parent)
    , m_queueModel(new TrackModel(this))
{
    m_mpv = makeMpv();
    if (!m_mpv)
        return;

    m_fadeTimer.setInterval(30);
    connect(&m_fadeTimer, &QTimer::timeout, this, &Player::fadeTick);

    // The settings are saved when they change, not only when the Player is destroyed: on Android the app is
    // killed (or swiped away) without a normal shutdown.
    m_settingsTimer.setSingleShot(true);
    m_settingsTimer.setInterval(250);
    connect(&m_settingsTimer, &QTimer::timeout, this, &Player::saveSettings);
    m_sessionTimer.setSingleShot(true);
    m_sessionTimer.setInterval(400);
    connect(&m_sessionTimer, &QTimer::timeout, this, &Player::saveSession);
    m_sessionTick.setInterval(5000);
    connect(&m_sessionTick, &QTimer::timeout, this, [this] {
        if (m_state == Playing)
            saveSession();
    });
    connect(this, &Player::currentChanged, this, &Player::scheduleSessionSave);
    connect(this, &Player::queueChanged, this, &Player::scheduleSessionSave);
    connect(this, &Player::stateChanged, this, &Player::scheduleSessionSave);
    connect(this, &Player::seeked, this, &Player::scheduleSessionSave);

    mpv_observe_property(m_mpv, 0, "playlist-pos", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "idle-active", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_set_wakeup_callback(m_mpv, wakeup, this);

    loadSettings();
    double vol = m_volume * 100.0;
    mpv_set_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &vol);
    mpv_set_property_string(m_mpv, "replaygain", qPrintable(m_replayGain));
    mpv_set_property(m_mpv, "speed", MPV_FORMAT_DOUBLE, &m_speed);
    if (m_audioDevice != QLatin1String("auto")) {
        applyAudioDevice();
        watchAudioDevices(true);
    }
    setFlag("mute", m_muted);
    applyLoopMode();

    m_poll.setInterval(100);
    connect(&m_poll, &QTimer::timeout, this, &Player::pollPosition);
}

Player::~Player()
{
    saveSettings();
    saveSession();
    if (m_spare) {
        mpv_set_wakeup_callback(m_spare, nullptr, nullptr);
        mpv_terminate_destroy(m_spare);
        m_spare = nullptr;
    }
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

// ---------------------------------------------------------------------------
// settings
// ---------------------------------------------------------------------------

void Player::loadSettings()
{
    QSettings s;
    m_volume = std::clamp(s.value(QStringLiteral("player/volume"), 0.8).toDouble(), 0.0, 1.0);
    m_muted = s.value(QStringLiteral("player/muted"), false).toBool();
    m_shuffle = s.value(QStringLiteral("player/shuffle"), false).toBool();
    m_repeat = std::clamp(s.value(QStringLiteral("player/repeat"), 0).toInt(), 0, 2);
    const QString rg = s.value(QStringLiteral("player/replaygain"), QStringLiteral("track")).toString();
    m_replayGain = (rg == QLatin1String("no") || rg == QLatin1String("album")) ? rg : QStringLiteral("track");
    m_crossfade = std::clamp(s.value(QStringLiteral("player/crossfade"), 0).toInt(), 0, 12);
    m_crossfadeKeepAlbums = s.value(QStringLiteral("player/crossfadeKeepAlbums"), true).toBool();
    m_speed = std::clamp(std::round(s.value(QStringLiteral("player/speed"), 1.0).toDouble() * 20.0) / 20.0, 0.5, 2.0);
#ifndef Q_OS_ANDROID // (there the system decides)
    m_audioDevice = s.value(QStringLiteral("player/audioDevice"), QStringLiteral("auto")).toString();
    m_audioDeviceLabel = s.value(QStringLiteral("player/audioDeviceLabel")).toString();
    if (m_audioDevice.isEmpty())
        m_audioDevice = QStringLiteral("auto");
#endif
}

void Player::saveSettings() const
{
    QSettings s;
    s.setValue(QStringLiteral("player/volume"), m_volume);
    s.setValue(QStringLiteral("player/muted"), m_muted);
    s.setValue(QStringLiteral("player/shuffle"), m_shuffle);
    s.setValue(QStringLiteral("player/repeat"), m_repeat);
    s.setValue(QStringLiteral("player/replaygain"), m_replayGain);
    s.setValue(QStringLiteral("player/crossfade"), m_crossfade);
    s.setValue(QStringLiteral("player/crossfadeKeepAlbums"), m_crossfadeKeepAlbums);
    s.setValue(QStringLiteral("player/speed"), m_speed);
    s.setValue(QStringLiteral("player/audioDevice"), m_audioDevice);
    s.setValue(QStringLiteral("player/audioDeviceLabel"), m_audioDeviceLabel);
}

// ---------------------------------------------------------------------------
// the session: what was playing when Kaiku closed
// ---------------------------------------------------------------------------

void Player::scheduleSessionSave()
{
    if (m_sessionTracking)
        m_sessionTimer.start();
}

void Player::saveSession()
{
    if (!m_sessionTracking)
        return;
    QSettings s;
    QVariantList ids;
    const QVector<Track> inOrder = queueInPlayOrder();
    ids.reserve(inOrder.size());
    for (const Track &t : inOrder)
        ids.append(t.id);
    s.setValue(QStringLiteral("session/queue"), ids);
    s.setValue(QStringLiteral("session/index"), hasCurrent() ? m_pos : -1);
    s.setValue(QStringLiteral("session/currentId"), currentId());
    s.setValue(QStringLiteral("session/position"), hasCurrent() ? m_position : 0);
}

bool Player::restoreSession(bool restore)
{
    m_sessionTracking = true;
    if (m_state == Playing)
        m_sessionTick.start();
    if (!restore || !m_mpv || !m_lookup || !m_order.isEmpty())
        return false;

    QSettings s;
    const QVariantList ids = s.value(QStringLiteral("session/queue")).toList();
    const qint64 currentId = s.value(QStringLiteral("session/currentId"), 0).toLongLong();
    int index = s.value(QStringLiteral("session/index"), -1).toInt();
    qint64 position = s.value(QStringLiteral("session/position"), 0).toLongLong();
    if (ids.isEmpty() || index < 0 || index >= ids.size())
        return false;

    // songs that are gone from the library drop out of the queue; the current one is found again by id
    QVector<Track> tracks;
    int pos = -1;
    for (int i = 0; i < ids.size(); ++i) {
        const Track t = m_lookup(ids.at(i).toLongLong());
        if (!t.isValid())
            continue;
        if (i == index && t.id == currentId)
            pos = int(tracks.size());
        tracks.append(t);
    }
    if (pos < 0 || !QFileInfo::exists(tracks.at(pos).path))
        return false; // the song itself is gone: start fresh rather than guess

    m_queue = tracks;
    m_order.resize(m_queue.size());
    std::iota(m_order.begin(), m_order.end(), 0); // the saved queue is already in play order
    m_pos = pos;
    m_preparedPos = -1;
    const Track &cur = m_queue.at(pos);
    const qint64 dur = cur.durationMs;
    // a song that was nearly over starts again from the top
    m_pendingSeek = (position > 1000 && (dur <= 0 || position < dur - 1000)) ? position : 0;

    syncQueueModel();
    emit queueChanged();
    setFlag("pause", true); // opened, but silent until you press play
    const QByteArray path = cur.path.toUtf8();
    command("loadfile", path.constData(), "replace");
    m_duration = dur;
    setPosition(m_pendingSeek);
    emit currentChanged();
    emit durationChanged();
    prepareNext();
    return true;
}

// ---------------------------------------------------------------------------
// mpv helpers
// ---------------------------------------------------------------------------

void Player::command(const char *a0, const char *a1, const char *a2)
{
    if (!m_mpv)
        return;
    const char *args[4] = {a0, a1, a2, nullptr};
    mpv_command(m_mpv, args);
}

void Player::setFlag(const char *name, bool value)
{
    if (!m_mpv)
        return;
    int v = value ? 1 : 0;
    mpv_set_property(m_mpv, name, MPV_FORMAT_FLAG, &v);
    if (m_fading && m_spare) // the song that is fading out follows pause and mute
        mpv_set_property(m_spare, name, MPV_FORMAT_FLAG, &v);
}

void Player::pauseFromAnyThread()
{
    if (m_mpv) {
        int v = 1;
        mpv_set_property(m_mpv, "pause", MPV_FORMAT_FLAG, &v);
    }
}

void Player::resumeFromAnyThread()
{
    if (m_mpv) {
        int v = 0;
        mpv_set_property(m_mpv, "pause", MPV_FORMAT_FLAG, &v);
    }
}

void Player::applyLoopMode()
{
    if (m_mpv)
        mpv_set_property_string(m_mpv, "loop-file", m_repeat == RepeatOne ? "inf" : "no");
}

// ---------------------------------------------------------------------------
// queue
// ---------------------------------------------------------------------------

Track Player::currentTrack() const
{
    return hasCurrent() ? m_queue.at(m_order.at(m_pos)) : Track();
}

QVector<Track> Player::queueInPlayOrder() const
{
    QVector<Track> out;
    out.reserve(m_order.size());
    for (int idx : m_order)
        out.append(m_queue.at(idx));
    return out;
}

void Player::playModel(TrackModel *model, int row)
{
    if (!model)
        return;
    setQueue(model->viewTracks(), row);
}

void Player::playIds(const QVariantList &trackIds, int start)
{
    QVector<Track> tracks;
    int row = 0;
    for (int i = 0; i < trackIds.size(); ++i) {
        const Track t = m_lookup ? m_lookup(trackIds.at(i).toLongLong()) : Track();
        if (!t.isValid())
            continue;
        if (i == start)
            row = int(tracks.size());
        tracks.append(t);
    }
    if (!tracks.isEmpty())
        setQueue(tracks, row);
}

void Player::setQueue(const QVector<Track> &tracks, int start)
{
    if (tracks.isEmpty()) {
        stop();
        m_queue.clear();
        m_order.clear();
        m_pos = -1;
        syncQueueModel();
        emit queueChanged();
        emit currentChanged();
        return;
    }

    start = std::clamp(start, 0, int(tracks.size()) - 1);
    m_pendingSeek = 0;
    m_queue = tracks;
    m_order.resize(m_queue.size());
    std::iota(m_order.begin(), m_order.end(), 0);

    if (m_shuffle) {
        std::shuffle(m_order.begin(), m_order.end(), *QRandomGenerator::global());
        std::swap(m_order[0], m_order[m_order.indexOf(start)]); // chosen track plays first
        m_pos = 0;
    } else {
        m_pos = start;
    }

    syncQueueModel();
    emit queueChanged();
    loadAt(m_pos);
}

int Player::nextOrderPos() const
{
    if (m_order.isEmpty())
        return -1;
    if (m_pos + 1 < m_order.size())
        return m_pos + 1;
    if (m_repeat == RepeatAll)
        return 0;
    return -1;
}

void Player::continueFrom(const QVector<Track> &tracks, int index, qint64 position, bool shuffle, int repeat)
{
    if (tracks.isEmpty() || !m_mpv)
        return;
    setRepeatMode(repeat);
    if (m_shuffle != shuffle) { // (only the switch: the songs are in the order they are to be played in)
        m_shuffle = shuffle;
        saveSettings();
        emit modesChanged();
    }
    m_queue = tracks;
    m_order.resize(m_queue.size());
    std::iota(m_order.begin(), m_order.end(), 0);
    syncQueueModel();
    emit queueChanged();
    m_pendingSeek = 0;
    loadAt(std::clamp(index, 0, int(tracks.size()) - 1));
    const qint64 dur = currentTrack().durationMs;
    if (position > 1000 && (dur <= 0 || position < dur - 1000)) {
        m_pendingSeek = position; // once it is opened
        setPosition(position);
    }
}

void Player::loadAt(int orderPos)
{
    if (orderPos < 0 || orderPos >= m_order.size() || !m_mpv)
        return;

    abortFade();
    const qint64 previousId = hasCurrent() ? currentId() : -1;
    if (orderPos != m_pos)
        m_pendingSeek = 0; // (that was for another song)
    m_pos = orderPos;
    m_preparedPos = -1;

    const QByteArray path = m_queue.at(m_order.at(m_pos)).path.toUtf8();
    setFlag("pause", false);
    command("loadfile", path.constData(), "replace"); // also clears mpv's playlist

    m_duration = m_queue.at(m_order.at(m_pos)).durationMs;
    setPosition(0);
    emit currentChanged();
    emit durationChanged();
    // the same song starting over: its metadata does not change, so say so
    if (previousId == currentId())
        emit seeked(0);

    prepareNext();
}

void Player::prepareNext()
{
    m_preparedPos = -1;
    if (m_repeat == RepeatOne)
        return; // loop-file handles it
    const int n = nextOrderPos();
    if (n < 0)
        return;
    const QByteArray path = m_queue.at(m_order.at(n)).path.toUtf8();
    command("loadfile", path.constData(), "append");
    m_preparedPos = n;
}

void Player::reprepareNext()
{
    if (!m_mpv || m_idle) {
        m_preparedPos = -1;
        return;
    }
    command("playlist-clear"); // keeps the playing entry
    prepareNext();
}

void Player::rebuildOrderKeepingCurrent()
{
    if (m_queue.isEmpty())
        return;

    const int currentQueueIndex = hasCurrent() ? m_order.at(m_pos) : 0;
    m_order.resize(m_queue.size());
    std::iota(m_order.begin(), m_order.end(), 0);

    if (m_shuffle) {
        std::shuffle(m_order.begin(), m_order.end(), *QRandomGenerator::global());
        std::swap(m_order[0], m_order[m_order.indexOf(currentQueueIndex)]);
        m_pos = 0;
    } else {
        m_pos = currentQueueIndex;
    }
}

// ---------------------------------------------------------------------------
// queue editing
// ---------------------------------------------------------------------------

void Player::refreshTracks(const QList<qint64> &ids)
{
    if (!m_lookup)
        return;
    bool any = false, current = false;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (!ids.contains(m_queue[i].id))
            continue;
        const Track fresh = m_lookup(m_queue[i].id);
        if (!fresh.isValid())
            continue;
        const bool isCurrent = hasCurrent() && m_order.at(m_pos) == i;
        // the file on disk is the same one, so keep playing it as it is
        m_queue[i] = fresh;
        any = true;
        current = current || isCurrent;
    }
    if (!any)
        return;
    syncQueueModel();
    if (current)
        emit currentChanged();
}

void Player::syncQueueModel()
{
    // The queue page never searches, so skip building the search index.
    m_queueModel->setTracks(queueInPlayOrder(), false);
}

void Player::queueEdited()
{
    syncQueueModel();
    reprepareNext(); // the track after the current one may have changed
    emit queueChanged();
}

QVector<Track> Player::idsToTracks(const QVariantList &ids) const
{
    QVector<Track> out;
    if (!m_lookup)
        return out;
    for (const QVariant &v : ids) {
        const Track t = m_lookup(v.toLongLong());
        if (t.isValid())
            out.append(t);
    }
    return out;
}

void Player::playNext(const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;
    if (!hasCurrent()) {
        setQueue(tracks, 0);
        return;
    }
    const bool wasStopped = m_state == Stopped; // the queue had run out
    const int base = int(m_queue.size());
    m_queue += tracks;
    for (int i = 0; i < tracks.size(); ++i)
        m_order.insert(m_pos + 1 + i, base + i);
    if (wasStopped) {
        syncQueueModel();
        emit queueChanged();
        loadAt(m_pos + 1);
    } else {
        queueEdited();
    }
}

void Player::enqueue(const QVector<Track> &tracks)
{
    if (tracks.isEmpty())
        return;
    if (!hasCurrent()) {
        setQueue(tracks, 0);
        return;
    }
    const bool wasStopped = m_state == Stopped;
    const int base = int(m_queue.size());
    const int firstNew = int(m_order.size());
    m_queue += tracks;
    for (int i = 0; i < tracks.size(); ++i)
        m_order.append(base + i);
    if (wasStopped) {
        syncQueueModel();
        emit queueChanged();
        loadAt(firstNew);
    } else {
        queueEdited();
    }
}

void Player::playNextIds(const QVariantList &trackIds)
{
    playNext(idsToTracks(trackIds));
}

void Player::enqueueIds(const QVariantList &trackIds)
{
    enqueue(idsToTracks(trackIds));
}

void Player::playNextModel(TrackModel *model)
{
    if (model)
        playNext(model->viewTracks());
}

void Player::enqueueModel(TrackModel *model)
{
    if (model)
        enqueue(model->viewTracks());
}

void Player::shuffleModel(TrackModel *model)
{
    if (!model || model->count() == 0)
        return;
    setShuffle(true);
    setQueue(model->viewTracks(), QRandomGenerator::global()->bounded(int(model->count())));
}

void Player::jumpTo(int queueRow)
{
    if (queueRow < 0 || queueRow >= m_order.size())
        return;
    loadAt(queueRow);
}

void Player::moveInQueue(int from, int to)
{
    const int n = int(m_order.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to)
        return;
    m_order.move(from, to);
    if (m_pos == from)
        m_pos = to;
    else if (from < m_pos && to >= m_pos)
        --m_pos;
    else if (from > m_pos && to <= m_pos)
        ++m_pos;
    queueEdited();
}

void Player::insertIdsAt(const QVariantList &trackIds, int queueRow)
{
    const QVector<Track> tracks = idsToTracks(trackIds);
    if (tracks.isEmpty())
        return;
    if (!hasCurrent() || m_state == Stopped || queueRow >= m_order.size()) {
        enqueue(tracks);
        return;
    }
    const int row = qMax(0, queueRow);
    const int base = int(m_queue.size());
    m_queue += tracks;
    for (int i = 0; i < tracks.size(); ++i)
        m_order.insert(row + i, base + i);
    if (row <= m_pos)
        m_pos += int(tracks.size());
    queueEdited();
}

void Player::removeFromQueue(int queueRow)
{
    if (queueRow < 0 || queueRow >= m_order.size())
        return;

    const bool removingCurrent = hasCurrent() && queueRow == m_pos;
    const int queueIndex = m_order.at(queueRow);

    // Remove the track from both lists and close the gap in the indices.
    m_queue.removeAt(queueIndex);
    m_order.removeAt(queueRow);
    for (int &idx : m_order) {
        if (idx > queueIndex)
            --idx;
    }

    if (m_order.isEmpty()) {
        stop();
        m_pos = -1;
        m_preparedPos = -1;
        syncQueueModel();
        emit queueChanged();
        emit currentChanged();
        return;
    }

    if (removingCurrent) {
        // Carry on with whatever took its place; past the end, wrap or stop.
        if (queueRow < m_order.size()) {
            m_pos = queueRow;
            syncQueueModel();
            emit queueChanged();
            loadAt(m_pos);
        } else if (m_repeat == RepeatAll) {
            m_pos = 0;
            syncQueueModel();
            emit queueChanged();
            loadAt(m_pos);
        } else {
            stop();
            m_pos = int(m_order.size()) - 1; // keep showing the last track
            syncQueueModel();
            emit queueChanged();
            emit currentChanged();
        }
        return;
    }

    if (queueRow < m_pos)
        --m_pos; // the current track moved up one place
    emit currentChanged(); // queuePosition changed
    queueEdited();
}

void Player::clearQueue()
{
    m_undo = QueueSnapshot();
    if (!m_order.isEmpty()) {
        m_undo.queue = m_queue;
        m_undo.order = m_order;
        m_undo.pos = m_pos;
        m_undo.position = m_position;
        m_undo.wasPlaying = m_state == Playing;
    }
    setQueue({}, 0);
}

void Player::undoClearQueue()
{
    if (!canUndoClear() || !m_mpv)
        return;
    abortFade();
    const QueueSnapshot snap = std::exchange(m_undo, QueueSnapshot());
    m_queue = snap.queue;
    m_order = snap.order;
    m_pos = snap.pos;
    m_preparedPos = -1;
    if (!hasCurrent())
        m_pos = m_order.isEmpty() ? -1 : 0;
    const Track cur = currentTrack();
    const qint64 dur = cur.durationMs;
    m_pendingSeek = (snap.position > 1000 && (dur <= 0 || snap.position < dur - 1000)) ? snap.position : 0;

    syncQueueModel();
    emit queueChanged();
    setFlag("pause", !snap.wasPlaying);
    const QByteArray path = cur.path.toUtf8();
    command("loadfile", path.constData(), "replace");
    m_duration = dur;
    setPosition(m_pendingSeek);
    emit currentChanged();
    emit durationChanged();
    prepareNext();
}

// ---------------------------------------------------------------------------
// transport
// ---------------------------------------------------------------------------

void Player::play()
{
    if (!m_mpv || m_order.isEmpty())
        return;
    if (m_idle) {
        loadAt(hasCurrent() ? m_pos : 0);
        return;
    }
    setFlag("pause", false);
}

void Player::pause()
{
    if (m_mpv && !m_idle)
        setFlag("pause", true);
}

void Player::toggle()
{
    if (m_state == Playing)
        pause();
    else
        play();
}

void Player::stop()
{
    if (!m_mpv)
        return;
    abortFade();
    m_preparedPos = -1;
    command("stop");
}

void Player::next()
{
    if (m_order.isEmpty())
        return;
    int n = m_pos + 1;
    if (n >= m_order.size()) {
        if (m_repeat == RepeatAll) {
            n = 0;
        } else {
            stop(); // fell off the end of the queue
            return;
        }
    }
    loadAt(n);
}

void Player::previous()
{
    if (m_order.isEmpty())
        return;
    // Like most players: within the first seconds go to the previous track,
    // later just restart the current one.
    if (m_position > 3000 || (m_pos == 0 && m_repeat != RepeatAll)) {
        seek(0);
        return;
    }
    loadAt(m_pos > 0 ? m_pos - 1 : int(m_order.size()) - 1);
}

void Player::seek(qint64 ms)
{
    if (!m_mpv || m_idle)
        return;
    ms = std::max<qint64>(0, ms);
    if (m_duration > 0)
        ms = std::min(ms, m_duration);

    const QByteArray secs = QByteArray::number(double(ms) / 1000.0, 'f', 3);
    command("seek", secs.constData(), "absolute");
    setPosition(ms);
    emit seeked(ms);
}

// ---------------------------------------------------------------------------
// volume, modes
// ---------------------------------------------------------------------------

void Player::setVolume(double v)
{
    v = std::clamp(v, 0.0, 1.0);
    if (qFuzzyCompare(v + 1.0, m_volume + 1.0))
        return;
    m_volume = v;
    applyVolume();
    m_settingsTimer.start();
    emit volumeChanged();
}

void Player::setMuted(bool m)
{
    if (m == m_muted)
        return;
    m_muted = m;
    setFlag("mute", m);
    saveSettings();
    emit volumeChanged();
}

void Player::toggleMute()
{
    setMuted(!m_muted);
}

void Player::setShuffle(bool on)
{
    if (on == m_shuffle)
        return;
    m_shuffle = on;
    rebuildOrderKeepingCurrent();
    reprepareNext();
    syncQueueModel();
    saveSettings();
    emit modesChanged();
}

void Player::setRepeatMode(int mode)
{
    mode = std::clamp(mode, 0, 2);
    if (mode == m_repeat)
        return;
    m_repeat = mode;
    applyLoopMode();
    reprepareNext();
    saveSettings();
    emit modesChanged();
}

void Player::cycleRepeat()
{
    setRepeatMode((m_repeat + 1) % 3);
}

void Player::setSpeed(double speed)
{
    speed = std::clamp(std::round(speed * 20.0) / 20.0, 0.5, 2.0); // steps of 0.05
    if (speed == m_speed)
        return;
    m_speed = speed;
    for (mpv_handle *h : {m_mpv, m_spare})
        if (h)
            mpv_set_property(h, "speed", MPV_FORMAT_DOUBLE, &speed);
    saveSettings();
    emit speedChanged();
}

// --- where the sound goes ---

QVector<Player::AudioDevice> Player::usableDevices(const QVector<AudioDevice> &all, const QString &driver)
{
    auto of = [&](const QString &system) {
        QVector<AudioDevice> out;
        for (const AudioDevice &d : all)
            if (d.name.startsWith(system + QLatin1Char('/')) && !out.contains(d)) // (a bare "pipewire" is its default: "auto" is that)
                out.append(d);
        return out;
    };
    QStringList systems{QStringLiteral("pipewire"), QStringLiteral("pulse"), QStringLiteral("alsa")};
    if (!driver.isEmpty())
        systems.prepend(driver);
    for (const QString &s : std::as_const(systems))
        if (const QVector<AudioDevice> found = of(s); !found.isEmpty())
            return found;
    return {};
}

void Player::refreshAudioDevices()
{
    // asynchronous: asking the sound system can take a moment
    if (m_mpv)
        mpv_get_property_async(m_mpv, kDeviceListReply, "audio-device-list", MPV_FORMAT_NODE);
}

void Player::setKnownDevices(const QVector<AudioDevice> &all)
{
    if (all == m_devices)
        return;
    m_devices = all;
    applyAudioDevice(); // the chosen one may have gone or come back
    emit audioDevicesChanged();
}

bool Player::deviceMissing() const
{
    return m_audioDevice != QLatin1String("auto") && !m_devices.isEmpty()
           && std::none_of(m_devices.cbegin(), m_devices.cend(), [this](const AudioDevice &d) { return d.name == m_audioDevice; });
}

void Player::applyAudioDevice()
{
    // mpv would stay silent with an output that is not there
    const QByteArray name = deviceMissing() ? QByteArray("auto") : m_audioDevice.toUtf8();
    for (mpv_handle *h : {m_mpv, m_spare}) {
        if (!h)
            continue;
        char *v = mpv_get_property_string(h, "audio-device");
        const bool same = v && name == v;
        mpv_free(v);
        if (!same)
            mpv_set_property_string(h, "audio-device", name.constData()); // (setting it reopens the output)
    }
}

void Player::watchAudioDevices(bool on)
{
    if (!m_mpv)
        return;
    mpv_unobserve_property(m_mpv, kDeviceWatch);
    if (on)
        mpv_observe_property(m_mpv, kDeviceWatch, "audio-device-list", MPV_FORMAT_NODE);
}

QVariantList Player::audioDevices() const
{
    auto entry = [](const QString &name, const QString &label, bool missing) {
        return QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("label"), label}, {QStringLiteral("missing"), missing}};
    };
    QVariantList out{entry(QStringLiteral("auto"), tr("System default"), false)};
    bool found = m_audioDevice == QLatin1String("auto");
    const QString driver = found ? mpvProperty("current-ao") : m_audioDevice.section(QLatin1Char('/'), 0, 0);
    for (const AudioDevice &d : usableDevices(m_devices, driver)) {
        out << entry(d.name, d.label.isEmpty() ? d.name : d.label, false);
        found = found || d.name == m_audioDevice;
    }
    if (!found)
        out << entry(m_audioDevice, m_audioDeviceLabel.isEmpty() ? m_audioDevice : m_audioDeviceLabel, deviceMissing());
    return out;
}

void Player::setAudioDevice(const QString &name)
{
    if (name.isEmpty() || name == m_audioDevice)
        return;
    m_audioDevice = name;
    m_audioDeviceLabel.clear();
    for (const AudioDevice &d : std::as_const(m_devices))
        if (d.name == name)
            m_audioDeviceLabel = d.label;
    applyAudioDevice();
    watchAudioDevices(name != QLatin1String("auto")); // to notice when it goes and comes back
    saveSettings();
    emit audioDevicesChanged();
}

void Player::setAudioFilter(const QString &af)
{
    m_audioFilter = af;
    for (mpv_handle *h : {m_mpv, m_spare})
        if (h)
            mpv_set_property_string(h, "af", qPrintable(af));
}

QString Player::mpvProperty(const char *name) const
{
    if (!m_mpv)
        return {};
    char *v = mpv_get_property_string(m_mpv, name);
    const QString out = v ? QString::fromUtf8(v) : QString();
    mpv_free(v);
    return out;
}

QString Player::activeFilter() const
{
    if (!m_mpv)
        return {};
    char *v = mpv_get_property_string(m_mpv, "af");
    const QString out = v ? QString::fromUtf8(v) : QString();
    mpv_free(v);
    return out;
}

void Player::setReplayGain(const QString &mode)
{
    if (mode == m_replayGain || (mode != QLatin1String("no") && mode != QLatin1String("track") && mode != QLatin1String("album")))
        return;
    m_replayGain = mode;
    if (m_mpv)
        mpv_set_property_string(m_mpv, "replaygain", qPrintable(mode));
    if (m_spare)
        mpv_set_property_string(m_spare, "replaygain", qPrintable(mode));
    saveSettings();
    emit modesChanged();
}

// ---------------------------------------------------------------------------
// events from mpv
// ---------------------------------------------------------------------------

void Player::processEvents()
{
    while (m_mpv) {
        mpv_event *ev = mpv_wait_event(m_mpv, 0);
        if (ev->event_id == MPV_EVENT_NONE)
            break;

        switch (ev->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *prop = static_cast<mpv_event_property *>(ev->data);
            const QByteArray name = prop->name;
            if (name == "audio-device-list") {
                if (prop->format == MPV_FORMAT_NODE)
                    setKnownDevices(readDevices(*static_cast<mpv_node *>(prop->data)));
            } else if (name == "playlist-pos") {
                handlePlaylistPos();
            } else if (name == "idle-active") {
                // Events are queued, so the payload can be stale: mpv sends an
                // initial "idle" event when the property is first observed,
                // which may only be handled after we already started a track.
                // Always act on the live value.
                int idle = 1;
                mpv_get_property(m_mpv, "idle-active", MPV_FORMAT_FLAG, &idle);
                m_idle = idle != 0;
                if (m_idle) {
                    m_preparedPos = -1;
                    setPosition(0);
                }
                updateState();
            } else if (name == "pause") {
                int paused = 0;
                mpv_get_property(m_mpv, "pause", MPV_FORMAT_FLAG, &paused);
                m_paused = paused != 0;
                updateState();
            } else if (name == "duration") {
                if (prop->format == MPV_FORMAT_DOUBLE) {
                    const qint64 ms = qint64(*static_cast<double *>(prop->data) * 1000.0 + 0.5);
                    if (ms != m_duration) {
                        m_duration = ms;
                        emit durationChanged();
                    }
                }
            }
            break;
        }
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<mpv_event_end_file *>(ev->data);
            if (end->reason == MPV_END_FILE_REASON_ERROR) {
                const QString who = hasCurrent() ? QFileInfo(currentTrack().path).fileName() : QString();
                const bool missing = hasCurrent() && !QFileInfo::exists(currentTrack().path);
                emit errorOccurred(missing ? tr("Can't play %1: the file is missing").arg(who)
                                           : tr("Can't play %1: %2").arg(who, QString::fromUtf8(mpv_error_string(end->error))));
            }
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            // a restored song opens paused: move to where it was
            if (m_pendingSeek > 0) {
                const QByteArray secs = QByteArray::number(double(m_pendingSeek) / 1000.0, 'f', 3);
                command("seek", secs.constData(), "absolute");
                m_pendingSeek = 0;
            }
            break;
        case MPV_EVENT_GET_PROPERTY_REPLY:
            if (ev->reply_userdata == kDeviceListReply && ev->error >= 0) {
                const auto *prop = static_cast<mpv_event_property *>(ev->data);
                if (prop->format == MPV_FORMAT_NODE)
                    setKnownDevices(readDevices(*static_cast<mpv_node *>(prop->data)));
            }
            break;
        case MPV_EVENT_SHUTDOWN:
            return;
        default:
            break;
        }
    }
}

// mpv moved on to the entry we appended: make our queue follow.
void Player::handlePlaylistPos()
{
    if (!m_mpv)
        return;
    // Read the live value rather than trusting the (possibly stale) event.
    int64_t pos = -1;
    if (mpv_get_property(m_mpv, "playlist-pos", MPV_FORMAT_INT64, &pos) < 0)
        return;
    if (pos < 1 || m_preparedPos < 0)
        return;

    const qint64 previousId = hasCurrent() ? currentId() : -1;
    m_pos = m_preparedPos;
    m_preparedPos = -1;
    command("playlist-remove", "0"); // drop the finished entry
    prepareNext();

    const qint64 dur = m_queue.at(m_order.at(m_pos)).durationMs;
    m_duration = dur;
    setPosition(0);
    emit currentChanged();
    emit durationChanged();
    if (previousId == currentId())
        emit seeked(0); // a one-song queue on repeat-all: same song, starting over
}

void Player::updateState()
{
    const State s = m_idle ? Stopped : (m_paused ? Paused : Playing);
    if (s == m_state)
        return;
    m_state = s;
    if (s == Playing) { // (nothing moves otherwise: no need to wake up ten times a second)
        m_poll.start();
        if (m_sessionTracking)
            m_sessionTick.start();
    } else {
        m_poll.stop();
        m_sessionTick.stop();
    }
    emit stateChanged();
}

void Player::setPosition(qint64 ms)
{
    if (ms == m_position)
        return;
    m_position = ms;
    emit positionChanged();
}

qint64 Player::exactPosition() const
{
    double t = 0;
    if (!m_mpv || m_state != Playing || mpv_get_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &t) < 0)
        return m_position;
    return std::max<qint64>(0, qint64(t * 1000.0));
}

void Player::pollPosition()
{
    if (!m_mpv || m_state != Playing)
        return;
    double t = 0;
    if (mpv_get_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &t) < 0)
        return;
    const qint64 now = qint64(t * 1000.0);
    // Going back by more than playback could explain means the track restarted
    // on its own (repeat one, or a one-song queue on repeat all): tell MPRIS.
    const bool looped = now + 1000 < m_position;
    setPosition(now);
    if (looped)
        emit seeked(now);
    maybeStartCrossfade(now);
}

// ---------------------------------------------------------------------------
// crossfade
// ---------------------------------------------------------------------------
//
// mpv has no crossfade, so a second mpv helps: when the song is about to end, the next one is
// loaded into the spare mpv, which then *becomes* the player (the queue moves on, the bar shows
// the new song, events come from it) while the first one is left to play out its last seconds,
// quieter and quieter, as the "spare". Nothing needs to be handed over at the end of the fade.

void Player::setCrossfadeSeconds(int seconds)
{
    seconds = std::clamp(seconds, 0, 12);
    if (seconds == m_crossfade)
        return;
    m_crossfade = seconds;
    saveSettings();
    emit modesChanged();
}

void Player::setCrossfadeKeepAlbums(bool on)
{
    if (on == m_crossfadeKeepAlbums)
        return;
    m_crossfadeKeepAlbums = on;
    saveSettings();
    emit modesChanged();
}

double Player::mpvVolume(bool spare) const
{
    mpv_handle *h = spare ? m_spare : m_mpv;
    double v = -1;
    if (h)
        mpv_get_property(h, "volume", MPV_FORMAT_DOUBLE, &v);
    return v;
}

void Player::applyVolume(double inGain, double outGain)
{
    if (m_mpv) {
        double percent = m_volume * 100.0 * inGain;
        mpv_set_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &percent);
    }
    if (m_fading && m_spare) {
        double percent = m_volume * 100.0 * outGain;
        mpv_set_property(m_spare, "volume", MPV_FORMAT_DOUBLE, &percent);
    }
}

void Player::drainSpare()
{
    while (m_spare) {
        mpv_event *ev = mpv_wait_event(m_spare, 0);
        if (ev->event_id == MPV_EVENT_NONE)
            break;
    }
}

void Player::maybeStartCrossfade(qint64 now)
{
    if (m_crossfade <= 0 || m_fading || m_state != Playing || m_preparedPos < 0 || m_repeat == RepeatOne || !hasCurrent())
        return;
    const qint64 fade = qint64(m_crossfade) * 1000;
    const qint64 remaining = m_duration - now;
    // a short song is not faded into: there must be room for the fade and some song on both sides
    // (the song's time runs faster or slower than the clock: the fade takes `fade` of the clock)
    const qint64 fadeInSong = qint64(double(fade) * m_speed);
    if (m_duration < 2 * fadeInSong + 2000 || remaining > fadeInSong + 100 || remaining < 300)
        return;

    const Track cur = currentTrack();
    const Track nxt = m_queue.at(m_order.at(m_preparedPos));
    if (nxt.id == cur.id)
        return;
    if (m_crossfadeKeepAlbums && !cur.album.trimmed().isEmpty() && cur.albumKey() == nxt.albumKey()
        && (nxt.discNo > cur.discNo || (nxt.discNo == cur.discNo && nxt.trackNo > cur.trackNo)))
        return; // the next song of the same album: gapless, as the album was made

    if (!m_spare) {
        m_spare = makeMpv();
        if (!m_spare) {
            m_crossfade = 0; // no second player to be had: do without
            emit modesChanged();
            return;
        }
        mpv_set_wakeup_callback(m_spare, wakeupSpare, this);
        applyAudioDevice();
    }

    // the incoming song starts silent in the spare mpv ...
    const QByteArray path = nxt.path.toUtf8();
    double zero = 0;
    int off = 0;
    int muted = m_muted ? 1 : 0;
    mpv_set_property(m_spare, "volume", MPV_FORMAT_DOUBLE, &zero);
    mpv_set_property(m_spare, "pause", MPV_FORMAT_FLAG, &off);
    mpv_set_property(m_spare, "mute", MPV_FORMAT_FLAG, &muted);
    mpv_set_property_string(m_spare, "replaygain", qPrintable(m_replayGain));
    mpv_set_property_string(m_spare, "af", qPrintable(m_audioFilter));
    mpv_set_property(m_spare, "speed", MPV_FORMAT_DOUBLE, &m_speed);
    mpv_set_property_string(m_spare, "loop-file", "no");
    const char *load[] = {"loadfile", path.constData(), "replace", nullptr};
    if (mpv_command(m_spare, load) < 0)
        return; // cannot start it: the song ends the plain way

    // ... and takes over; the playing mpv keeps its song, without the one that was queued behind it
    const char *clear[] = {"playlist-clear", nullptr};
    mpv_command(m_mpv, clear);
    mpv_set_wakeup_callback(m_mpv, wakeupSpare, this);
    mpv_unobserve_property(m_mpv, 0);
    watchAudioDevices(false);
    std::swap(m_mpv, m_spare);
    watchAudioDevices(m_audioDevice != QLatin1String("auto"));
    mpv_set_wakeup_callback(m_mpv, wakeup, this);
    mpv_observe_property(m_mpv, 0, "playlist-pos", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "idle-active", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);

    m_fading = true;
    m_fadeTotal = std::max<qint64>(qint64(double(remaining) / m_speed), 300); // on the clock
    m_fadeElapsed = 0;
    m_fadeClock.restart();
    m_fadeTimer.start();
    emit crossfadingChanged();

    // the queue moves on, as it does when mpv advances by itself
    const qint64 previousId = currentId();
    m_pos = m_preparedPos;
    m_preparedPos = -1;
    m_idle = false;
    m_paused = false;
    applyLoopMode();
    prepareNext();
    m_duration = m_queue.at(m_order.at(m_pos)).durationMs;
    setPosition(0);
    emit currentChanged();
    emit durationChanged();
    if (previousId == currentId())
        emit seeked(0);
    applyVolume(0.0, 1.0);
}

void Player::fadeTick()
{
    if (!m_fading)
        return;
    const qint64 dt = m_fadeClock.restart();
    if (m_state == Playing)
        m_fadeElapsed += dt; // a pause holds the fade
    const double p = std::clamp(double(m_fadeElapsed) / double(m_fadeTotal), 0.0, 1.0);
    // equal power: the two songs together keep the same loudness
    applyVolume(std::sin(p * M_PI / 2.0), std::cos(p * M_PI / 2.0));
    if (p >= 1.0)
        abortFade();
}

// Ends the fade now: the song fading out is stopped, the new one plays at full volume.
void Player::abortFade()
{
    if (!m_fading)
        return;
    m_fading = false;
    m_fadeTimer.stop();
    if (m_spare) {
        const char *stop[] = {"stop", nullptr};
        mpv_command(m_spare, stop);
    }
    applyVolume();
    emit crossfadingChanged();
}
