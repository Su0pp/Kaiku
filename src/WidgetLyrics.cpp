#include "WidgetLyrics.h"

#include "AppSettings.h"
#include "LyricsController.h"

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

WidgetLyrics::WidgetLyrics(LyricsController *lyrics, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_lyrics(lyrics)
    , m_settings(settings)
{
    connect(lyrics, &LyricsController::currentLineChanged, this, &WidgetLyrics::update);
    connect(lyrics, &LyricsController::changed, this, &WidgetLyrics::update);
    connect(settings, &AppSettings::changed, this, &WidgetLyrics::update);
    update();
}

void WidgetLyrics::update()
{
    QString now;
    if (m_settings->widgetLyrics() && m_lyrics->synced() && m_lyrics->currentLine() >= 0)
        now = m_lyrics->lineText(m_lyrics->currentLine()).trimmed();
    if (now == m_line)
        return;
    m_line = now;
#ifdef Q_OS_ANDROID
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (context.isValid())
        QJniObject::callStaticMethod<void>("org/kaiku/MediaBridge", "setLyric", "(Landroid/content/Context;Ljava/lang/String;)V",
                                           context.object(), QJniObject::fromString(now).object<jstring>());
#endif
    emit lineChanged(now);
}
