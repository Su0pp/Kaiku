#include "AppSettings.h"
#include "VisualizerItem.h"

#include <QSettings>

AppSettings::AppSettings(QObject *parent)
    : QObject(parent)
{
    QSettings s;
    m_acoustidKey = s.value(QStringLiteral("app/acoustidKey")).toString();
    m_musicBrainz = s.value(QStringLiteral("app/musicBrainz"), true).toBool();
    m_watchLibrary = s.value(QStringLiteral("app/watchLibrary"), true).toBool();
    m_miniOnTop = s.value(QStringLiteral("app/miniOnTop"), true).toBool();
    m_nowPlayingNotice = s.value(QStringLiteral("app/nowPlayingNotice"), true).toBool();
    m_noticeBackgroundOnly = s.value(QStringLiteral("app/nowPlayingNoticeBackgroundOnly"), true).toBool();
    m_widgetLyrics = s.value(QStringLiteral("app/widgetLyrics"), false).toBool();
    m_coverTheme = s.value(QStringLiteral("app/coverTheme"), true).toBool();
    m_discordPresence = s.value(QStringLiteral("app/discordPresence"), false).toBool();
    m_discordCover = s.value(QStringLiteral("app/discordCover"), true).toBool();
    m_discordClientId = s.value(QStringLiteral("app/discordClientId")).toString();
    m_autoplay = s.value(QStringLiteral("app/autoplay"), true).toBool();
    m_waveformSeek = s.value(QStringLiteral("app/waveformSeek"), true).toBool();
    m_sidebarCollapsed = s.value(QStringLiteral("app/sidebarCollapsed"), false).toBool();
    m_resumeOnHeadphones = s.value(QStringLiteral("app/resumeOnHeadphones"), true).toBool();
    m_closeToTray = s.value(QStringLiteral("app/closeToTray"), true).toBool();
    m_startMinimized = s.value(QStringLiteral("app/startMinimized"), false).toBool();
    m_resumeSession = s.value(QStringLiteral("app/resumeSession"), true).toBool();
    const QString vs = s.value(QStringLiteral("visualizer/style")).toString();
    if (VisualizerItem::styles().contains(vs))
        m_visStyle = vs;
    const QString vp = s.value(QStringLiteral("visualizer/palette")).toString();
    if (VisualizerItem::palettes().contains(vp))
        m_visPalette = vp;
    m_smoothScrolling = s.value(QStringLiteral("app/smoothScrolling"), true).toBool();
}

void AppSettings::set(bool &member, bool on, const char *key)
{
    if (member == on)
        return;
    member = on;
    QSettings().setValue(QStringLiteral("app/") + QLatin1String(key), on);
    emit changed();
}

void AppSettings::setAcoustidKey(const QString &key)
{
    const QString k = key.trimmed();
    if (m_acoustidKey == k)
        return;
    m_acoustidKey = k;
    QSettings().setValue(QStringLiteral("app/acoustidKey"), k);
    emit changed();
}

void AppSettings::setDiscordClientId(const QString &id)
{
    QString digits; // an Application ID is a long number; keep only that, whatever was pasted around it
    for (const QChar c : id)
        if (c.isDigit())
            digits += c;
    if (m_discordClientId == digits)
        return;
    m_discordClientId = digits;
    QSettings().setValue(QStringLiteral("app/discordClientId"), digits);
    emit changed();
}

void AppSettings::setDiscordStatus(const QString &s)
{
    if (m_discordStatus == s)
        return;
    m_discordStatus = s;
    emit changed();
}

void AppSettings::setTrayAvailable(bool on)
{
    if (m_trayAvailable == on)
        return;
    m_trayAvailable = on;
    emit changed();
}

void AppSettings::setVisualizerStyle(const QString &style)
{
    if (style == m_visStyle || !VisualizerItem::styles().contains(style))
        return;
    m_visStyle = style;
    QSettings().setValue(QStringLiteral("visualizer/style"), style);
    emit changed();
}

void AppSettings::setVisualizerPalette(const QString &palette)
{
    if (palette == m_visPalette || !VisualizerItem::palettes().contains(palette))
        return;
    m_visPalette = palette;
    QSettings().setValue(QStringLiteral("visualizer/palette"), palette);
    emit changed();
}

QVariantList AppSettings::visualizerSwatch(const QString &palette) const
{
    QVariantList l;
    for (const QColor &c : VisualizerItem::paletteColors(palette, QColor(192, 202, 245), QColor(247, 118, 142)))
        l << c;
    return l;
}

void AppSettings::setMiniOnTop(bool on)
{
    if (on == m_miniOnTop)
        return;
    m_miniOnTop = on;
    QSettings().setValue(QStringLiteral("app/miniOnTop"), on);
    emit changed();
}
