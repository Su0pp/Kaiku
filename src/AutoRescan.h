#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

class Library;

// On a phone the library's folders are not watched reliably: files that arrive from another app, a sync
// tool or a USB cable raise no change events there. So the folders are looked through again when Kaiku comes
// back to the front and every few minutes while it is in front. (Only with "Watch folders for changes" on;
// a scan that finds nothing new is quick, as only files that changed are read again.)
class AutoRescan : public QObject
{
    Q_OBJECT
public:
    explicit AutoRescan(Library *library, QObject *parent = nullptr);

    void setInterval(int ms) { m_timer.setInterval(ms); }
    // the least time between two scans started here
    void setMinimumGap(int ms) { m_minimumGap = ms; }
    // the app came to the front (or a minute passed in front): scan if it is time
    void check();
    // the app went to the back: no scans on the timer
    void setActive(bool active);
    int started() const { return m_started; }

private:
    Library *m_library;
    QTimer m_timer;
    QElapsedTimer m_since;
    int m_minimumGap = 20000;
    int m_started = 0;
    bool m_active = false;
};
