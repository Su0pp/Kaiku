#pragma once

#include <QObject>
#include <QString>

class AppSettings;
class LyricsController;

// The line of the lyrics being sung, for the home-screen widget (Android). Empty when the setting is off, the
// song has no synced lyrics, or no line has started yet. Tells whoever listens only when it changes.
class WidgetLyrics : public QObject
{
    Q_OBJECT
public:
    WidgetLyrics(LyricsController *lyrics, AppSettings *settings, QObject *parent = nullptr);

    QString line() const { return m_line; }

signals:
    void lineChanged(const QString &line);

private:
    void update();

    LyricsController *m_lyrics;
    AppSettings *m_settings;
    QString m_line;
};
