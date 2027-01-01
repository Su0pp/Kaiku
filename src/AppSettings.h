#pragma once

#include <QObject>
#include <QVariantList>

// The app-wide switches of the Settings page, kept in QSettings. (Playback, lyrics and download
// options belong to their own objects and are shown on the page from there.)
class AppSettings : public QObject
{
    Q_OBJECT
    // look for changes in the library folders and pick them up by itself
    Q_PROPERTY(bool watchLibrary READ watchLibrary WRITE setWatchLibrary NOTIFY changed)
    // the window's close button hides it to the tray instead of quitting
    Q_PROPERTY(bool closeToTray READ closeToTray WRITE setCloseToTray NOTIFY changed)
    // open hidden in the tray instead of showing the window
    Q_PROPERTY(bool startMinimized READ startMinimized WRITE setStartMinimized NOTIFY changed)
    // bring back the last session's queue and song at start-up
    Q_PROPERTY(bool resumeSession READ resumeSession WRITE setResumeSession NOTIFY changed)
    // the mouse wheel glides instead of jumping
    Q_PROPERTY(bool smoothScrolling READ smoothScrolling WRITE setSmoothScrolling NOTIFY changed)
    // offer "Match on MusicBrainz…" in the song menu (nothing is sent until you search there)
    Q_PROPERTY(bool musicBrainz READ musicBrainz WRITE setMusicBrainz NOTIFY changed)
    // the AcoustID application key used to identify songs by their sound
    Q_PROPERTY(QString acoustidKey READ acoustidKey WRITE setAcoustidKey NOTIFY changed)
    // how the full-screen player draws the spectrum, and in which colours (see Visualizer in VisualizerItem.h)
    Q_PROPERTY(QString visualizerStyle READ visualizerStyle WRITE setVisualizerStyle NOTIFY changed)
    Q_PROPERTY(QString visualizerPalette READ visualizerPalette WRITE setVisualizerPalette NOTIFY changed)
    // there is a tray icon (set by the app; the tray options mean nothing without one)
    // a desktop notification for each song that starts, and whether it is skipped while the window is in front
    Q_PROPERTY(bool nowPlayingNotice READ nowPlayingNotice WRITE setNowPlayingNotice NOTIFY changed)
    Q_PROPERTY(bool nowPlayingNoticeBackgroundOnly READ nowPlayingNoticeBackgroundOnly WRITE setNowPlayingNoticeBackgroundOnly NOTIFY changed)
    // Android: the line being sung shows on the home-screen widget (synced lyrics only)
    Q_PROPERTY(bool widgetLyrics READ widgetLyrics WRITE setWidgetLyrics NOTIFY changed)
    // Android: playback carries on by itself when the headphones / Bluetooth speaker that were unplugged (or went
    // out of range) while playing are connected again
    Q_PROPERTY(bool coverTheme READ coverTheme WRITE setCoverTheme NOTIFY changed)
    // desktop: Discord Rich Presence ("Listening to Kaiku"); needs the Application ID of the user's own Discord app
    Q_PROPERTY(bool discordPresence READ discordPresence WRITE setDiscordPresence NOTIFY changed)
    Q_PROPERTY(QString discordClientId READ discordClientId WRITE setDiscordClientId NOTIFY changed)
    Q_PROPERTY(QString discordStatus READ discordStatus NOTIFY changed) // what the Discord line says is going on (set by the app)
    Q_PROPERTY(bool discordCover READ discordCover WRITE setDiscordCover NOTIFY changed)
    // when the queue ends, songs from the library that go with it play on (see Autoplay)
    Q_PROPERTY(bool autoplay READ autoplay WRITE setAutoplay NOTIFY changed)
    // the full-screen player's seek bar shows the loudness of the song
    Q_PROPERTY(bool waveformSeek READ waveformSeek WRITE setWaveformSeek NOTIFY changed)
    Q_PROPERTY(bool sidebarCollapsed READ sidebarCollapsed WRITE setSidebarCollapsed NOTIFY changed)
    Q_PROPERTY(bool resumeOnHeadphones READ resumeOnHeadphones WRITE setResumeOnHeadphones NOTIFY changed)
    // the mini player stays above other windows (a compositor may ignore this)
    Q_PROPERTY(bool miniOnTop READ miniOnTop WRITE setMiniOnTop NOTIFY changed)
    // print what the mouse wheel sends (--debug-wheel)
    Q_PROPERTY(bool debugWheel READ debugWheel CONSTANT)
    Q_PROPERTY(bool trayAvailable READ trayAvailable WRITE setTrayAvailable NOTIFY changed)

public:
    explicit AppSettings(QObject *parent = nullptr);

    bool debugWheel() const { return m_debugWheel; }
    void setDebugWheel(bool on) { m_debugWheel = on; } // (before the window is made)
    bool watchLibrary() const { return m_watchLibrary; }
    bool closeToTray() const { return m_closeToTray; }
    bool miniOnTop() const { return m_miniOnTop; }
    void setMiniOnTop(bool on);
    bool startMinimized() const { return m_startMinimized; }
    bool resumeSession() const { return m_resumeSession; }
    bool smoothScrolling() const { return m_smoothScrolling; }
    bool trayAvailable() const { return m_trayAvailable; }
    bool musicBrainz() const { return m_musicBrainz; }
    QString acoustidKey() const { return m_acoustidKey; }
    void setAcoustidKey(const QString &key);
    QString visualizerStyle() const { return m_visStyle; }
    QString visualizerPalette() const { return m_visPalette; }
    void setVisualizerStyle(const QString &style);
    // The three colours of a palette, for the little previews.
    Q_INVOKABLE QVariantList visualizerSwatch(const QString &palette) const;
    void setVisualizerPalette(const QString &palette);
    void setWatchLibrary(bool on) { set(m_watchLibrary, on, "watchLibrary"); }
    void setCloseToTray(bool on) { set(m_closeToTray, on, "closeToTray"); }
    void setStartMinimized(bool on) { set(m_startMinimized, on, "startMinimized"); }
    void setResumeSession(bool on) { set(m_resumeSession, on, "resumeSession"); }
    void setSmoothScrolling(bool on) { set(m_smoothScrolling, on, "smoothScrolling"); }
    bool nowPlayingNotice() const { return m_nowPlayingNotice; }
    bool coverTheme() const { return m_coverTheme; }
    void setCoverTheme(bool on) { set(m_coverTheme, on, "coverTheme"); }
    bool discordPresence() const { return m_discordPresence; }
    void setDiscordPresence(bool on) { set(m_discordPresence, on, "discordPresence"); }
    QString discordStatus() const { return m_discordStatus; }
    void setDiscordStatus(const QString &s);
    bool discordCover() const { return m_discordCover; }
    void setDiscordCover(bool on) { set(m_discordCover, on, "discordCover"); }
    QString discordClientId() const { return m_discordClientId; }
    void setDiscordClientId(const QString &id);
    bool autoplay() const { return m_autoplay; }
    void setAutoplay(bool on) { set(m_autoplay, on, "autoplay"); }
    bool waveformSeek() const { return m_waveformSeek; }
    void setWaveformSeek(bool on) { set(m_waveformSeek, on, "waveformSeek"); }
    bool sidebarCollapsed() const { return m_sidebarCollapsed; }
    void setSidebarCollapsed(bool on) { set(m_sidebarCollapsed, on, "sidebarCollapsed"); }
    bool resumeOnHeadphones() const { return m_resumeOnHeadphones; }
    void setResumeOnHeadphones(bool on) { set(m_resumeOnHeadphones, on, "resumeOnHeadphones"); }
    bool widgetLyrics() const { return m_widgetLyrics; }
    void setWidgetLyrics(bool on) { set(m_widgetLyrics, on, "widgetLyrics"); }
    bool nowPlayingNoticeBackgroundOnly() const { return m_noticeBackgroundOnly; }
    void setNowPlayingNotice(bool on) { set(m_nowPlayingNotice, on, "nowPlayingNotice"); }
    void setNowPlayingNoticeBackgroundOnly(bool on) { set(m_noticeBackgroundOnly, on, "nowPlayingNoticeBackgroundOnly"); }
    void setMusicBrainz(bool on) { set(m_musicBrainz, on, "musicBrainz"); }
    void setTrayAvailable(bool on);

signals:
    void changed();

private:
    bool m_debugWheel = false;
    void set(bool &member, bool on, const char *key);

    bool m_watchLibrary = true;
    bool m_closeToTray = true;
    bool m_startMinimized = false;
    bool m_resumeSession = true;
    bool m_smoothScrolling = true;
    bool m_musicBrainz = true;
    bool m_nowPlayingNotice = true;
    bool m_noticeBackgroundOnly = true;
    bool m_widgetLyrics = false;
    bool m_coverTheme = true;
    bool m_autoplay = true;
    bool m_waveformSeek = true;
    bool m_sidebarCollapsed = false;
    bool m_discordPresence = false;
    bool m_discordCover = true;
    QString m_discordClientId;
    QString m_discordStatus;
    bool m_resumeOnHeadphones = true;
    bool m_miniOnTop = true;
    QString m_acoustidKey;
    QString m_visStyle = QStringLiteral("bars");
    QString m_visPalette = QStringLiteral("mono");
    bool m_trayAvailable = false;
};
