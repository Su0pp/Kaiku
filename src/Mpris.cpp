#include "Mpris.h"

#include "AppId.h"

#include "CoverCache.h"
#include "Player.h"

#include <QCoreApplication>
#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QUrl>

#include <algorithm>

namespace {
const char *kObjectPath = "/org/mpris/MediaPlayer2";
const char *kPlayerIface = "org.mpris.MediaPlayer2.Player";
}

// ---------------------------------------------------------------------------
// org.mpris.MediaPlayer2
// ---------------------------------------------------------------------------

class MprisRootAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ canQuit)
    Q_PROPERTY(bool CanRaise READ canRaise)
    Q_PROPERTY(bool HasTrackList READ hasTrackList)
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
    Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes)
    Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes)

public:
    explicit MprisRootAdaptor(Mpris *mpris)
        : QDBusAbstractAdaptor(mpris)
        , m_mpris(mpris)
    {
    }

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool hasTrackList() const { return false; }
    QString identity() const { return QStringLiteral("Kaiku"); }
    QString desktopEntry() const { return kaikuDesktopId(); }
    QStringList supportedUriSchemes() const { return {QStringLiteral("file")}; }
    QStringList supportedMimeTypes() const
    {
        return {QStringLiteral("audio/ogg"),  QStringLiteral("audio/opus"),
                QStringLiteral("audio/mpeg"), QStringLiteral("audio/mp4"),
                QStringLiteral("audio/flac"), QStringLiteral("audio/x-wav")};
    }

public Q_SLOTS:
    void Raise() { emit m_mpris->raiseRequested(); }
    void Quit() { emit m_mpris->quitRequested(); }

private:
    Mpris *m_mpris;
};

// ---------------------------------------------------------------------------
// org.mpris.MediaPlayer2.Player
// ---------------------------------------------------------------------------

class MprisPlayerAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(double Rate READ rate WRITE setRate)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double MinimumRate READ minimumRate)
    Q_PROPERTY(double MaximumRate READ maximumRate)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPause)
    Q_PROPERTY(bool CanSeek READ canSeek)
    Q_PROPERTY(bool CanControl READ canControl)

public:
    MprisPlayerAdaptor(Mpris *mpris, Player *player)
        : QDBusAbstractAdaptor(mpris)
        , m_mpris(mpris)
        , m_player(player)
    {
    }

    QString playbackStatus() const
    {
        switch (m_player->state()) {
        case Player::Playing: return QStringLiteral("Playing");
        case Player::Paused:  return QStringLiteral("Paused");
        default:              return QStringLiteral("Stopped");
        }
    }

    QString loopStatus() const
    {
        switch (m_player->repeatMode()) {
        case Player::RepeatOne: return QStringLiteral("Track");
        case Player::RepeatAll: return QStringLiteral("Playlist");
        default:                return QStringLiteral("None");
        }
    }
    void setLoopStatus(const QString &s)
    {
        if (s == QLatin1String("Track"))
            m_player->setRepeatMode(Player::RepeatOne);
        else if (s == QLatin1String("Playlist"))
            m_player->setRepeatMode(Player::RepeatAll);
        else
            m_player->setRepeatMode(Player::RepeatOff);
    }

    double rate() const { return m_player->speed(); }
    void setRate(double r) { m_player->setSpeed(r); }
    double minimumRate() const { return 0.5; }
    double maximumRate() const { return 2.0; }

    bool shuffle() const { return m_player->shuffle(); }
    void setShuffle(bool on) { m_player->setShuffle(on); }

    QVariantMap metadata() const { return m_mpris->metadata(); }

    double volume() const { return m_player->muted() ? 0.0 : m_player->volume(); }
    void setVolume(double v)
    {
        if (m_player->muted() && v > 0.0)
            m_player->setMuted(false);
        m_player->setVolume(v);
    }

    qlonglong position() const { return qlonglong(m_player->position()) * 1000; }

    bool canGoNext() const { return m_player->queueLength() > 0; }
    bool canGoPrevious() const { return m_player->queueLength() > 0; }
    bool canPlay() const { return m_player->queueLength() > 0; }
    bool canPause() const { return m_player->hasCurrent(); }
    bool canSeek() const { return m_player->hasCurrent(); }
    bool canControl() const { return true; }

public Q_SLOTS:
    void Next() { m_player->next(); }
    void Previous() { m_player->previous(); }
    void Pause() { m_player->pause(); }
    void PlayPause() { m_player->toggle(); }
    void Stop() { m_player->stop(); }
    void Play() { m_player->play(); }

    void Seek(qlonglong offsetUs) { m_player->seek(m_player->position() + offsetUs / 1000); }

    void SetPosition(const QDBusObjectPath &trackId, qlonglong positionUs)
    {
        if (!m_player->hasCurrent())
            return;
        const QString expected = QStringLiteral("/org/kaiku/track/%1").arg(m_player->currentId());
        if (trackId.path() == expected)
            m_player->seek(positionUs / 1000);
    }

    void OpenUri(const QString &) {} // not supported; the library is the source

Q_SIGNALS:
    void Seeked(qlonglong positionUs);

private:
    friend class Mpris;
    Mpris *m_mpris;
    Player *m_player;
};

// ---------------------------------------------------------------------------
// Mpris
// ---------------------------------------------------------------------------

Mpris::Mpris(Player *player, QObject *parent)
    : QObject(parent)
    , m_player(player)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qWarning("Mpris: no D-Bus session bus, media keys and widgets will not see this player");
        return;
    }

    new MprisRootAdaptor(this);
    m_playerAdaptor = new MprisPlayerAdaptor(this, player);

    if (!bus.registerObject(QString::fromLatin1(kObjectPath), this, QDBusConnection::ExportAdaptors)) {
        qWarning("Mpris: cannot register object on the bus");
        return;
    }

    m_service = QStringLiteral("org.mpris.MediaPlayer2.kaiku");
    if (!bus.registerService(m_service)) {
        // another instance is running
        m_service += QStringLiteral(".instance%1").arg(QCoreApplication::applicationPid());
        if (!bus.registerService(m_service)) {
            qWarning("Mpris: cannot register service name");
            return;
        }
    }
    m_registered = true;

    connect(player, &Player::stateChanged, this, &Mpris::onStateChanged);
    connect(player, &Player::currentChanged, this, &Mpris::onCurrentChanged);
    connect(player, &Player::durationChanged, this, &Mpris::onCurrentChanged);
    connect(player, &Player::queueChanged, this, &Mpris::onCurrentChanged);
    connect(player, &Player::volumeChanged, this, &Mpris::onVolumeChanged);
    connect(player, &Player::speedChanged, this, [this] { notifyPlayer({{QStringLiteral("Rate"), m_playerAdaptor->rate()}}); });
    connect(player, &Player::modesChanged, this, &Mpris::onModesChanged);
    connect(player, &Player::seeked, this, &Mpris::onSeeked);
}

QVariantMap Mpris::metadata() const
{
    QVariantMap m;
    if (!m_player->hasCurrent()) {
        m.insert(QStringLiteral("mpris:trackid"),
                 QVariant::fromValue(QDBusObjectPath(QStringLiteral("/org/mpris/MediaPlayer2/TrackList/NoTrack"))));
        return m;
    }

    const Track t = m_player->currentTrack();
    m.insert(QStringLiteral("mpris:trackid"),
             QVariant::fromValue(QDBusObjectPath(QStringLiteral("/org/kaiku/track/%1").arg(t.id))));
    m.insert(QStringLiteral("mpris:length"), qlonglong(m_player->duration()) * 1000);
    m.insert(QStringLiteral("xesam:title"), t.displayTitle());
    if (!t.artist.isEmpty())
        m.insert(QStringLiteral("xesam:artist"), Track::splitNames(t.artist));
    if (!t.album.isEmpty())
        m.insert(QStringLiteral("xesam:album"), t.album);
    if (!t.albumArtist.isEmpty())
        m.insert(QStringLiteral("xesam:albumArtist"), QStringList{t.albumArtist});
    if (t.trackNo > 0)
        m.insert(QStringLiteral("xesam:trackNumber"), t.trackNo);
    if (t.discNo > 0)
        m.insert(QStringLiteral("xesam:discNumber"), t.discNo);
    if (!t.genre.isEmpty())
        m.insert(QStringLiteral("xesam:genre"), QStringList{t.genre});
    m.insert(QStringLiteral("xesam:url"), QUrl::fromLocalFile(t.path).toString(QUrl::FullyEncoded));

    const QString art = CoverCache::artUrl(t);
    if (!art.isEmpty())
        m.insert(QStringLiteral("mpris:artUrl"), art);
    return m;
}

void Mpris::notifyPlayer(const QVariantMap &changed)
{
    if (!m_registered)
        return;
    QDBusMessage sig = QDBusMessage::createSignal(QString::fromLatin1(kObjectPath),
                                                  QStringLiteral("org.freedesktop.DBus.Properties"),
                                                  QStringLiteral("PropertiesChanged"));
    sig << QString::fromLatin1(kPlayerIface) << changed << QStringList();
    QDBusConnection::sessionBus().send(sig);
}

void Mpris::onStateChanged()
{
    notifyPlayer({{QStringLiteral("PlaybackStatus"), m_playerAdaptor->playbackStatus()},
                  {QStringLiteral("CanPlay"), m_playerAdaptor->canPlay()},
                  {QStringLiteral("CanPause"), m_playerAdaptor->canPause()}});
}

void Mpris::onCurrentChanged()
{
    notifyPlayer({{QStringLiteral("Metadata"), metadata()},
                  {QStringLiteral("CanGoNext"), m_playerAdaptor->canGoNext()},
                  {QStringLiteral("CanGoPrevious"), m_playerAdaptor->canGoPrevious()},
                  {QStringLiteral("CanPlay"), m_playerAdaptor->canPlay()},
                  {QStringLiteral("CanPause"), m_playerAdaptor->canPause()},
                  {QStringLiteral("CanSeek"), m_playerAdaptor->canSeek()}});
}

void Mpris::onVolumeChanged()
{
    notifyPlayer({{QStringLiteral("Volume"), m_playerAdaptor->volume()}});
}

void Mpris::onModesChanged()
{
    notifyPlayer({{QStringLiteral("LoopStatus"), m_playerAdaptor->loopStatus()},
                  {QStringLiteral("Shuffle"), m_playerAdaptor->shuffle()}});
}

void Mpris::onSeeked(qint64 ms)
{
    emit m_playerAdaptor->Seeked(qlonglong(ms) * 1000);
}

#include "Mpris.moc"
