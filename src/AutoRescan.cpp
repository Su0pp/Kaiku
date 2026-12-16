#include "AutoRescan.h"

#include "Library.h"

#include <QGuiApplication>

AutoRescan::AutoRescan(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    m_timer.setInterval(3 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &AutoRescan::check);
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState s) { setActive(s == Qt::ApplicationActive); });
    // a scan that somebody else started counts too
    connect(m_library, &Library::scanFinished, this, [this] { m_since.restart(); });
    setActive(qGuiApp->applicationState() == Qt::ApplicationActive);
}

void AutoRescan::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    if (active) {
        m_timer.start();
        check();
    } else {
        m_timer.stop();
    }
}

void AutoRescan::check()
{
    if (!m_library->watching() || m_library->scanning() || m_library->folders().isEmpty())
        return;
    if (m_since.isValid() && m_since.elapsed() < m_minimumGap)
        return;
    m_since.restart();
    ++m_started;
    m_library->rescan();
}
