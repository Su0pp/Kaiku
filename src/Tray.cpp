#include "Tray.h"

#include "Player.h"

#include <QAction>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QQuickWindow>
#include <QSystemTrayIcon>

namespace {
// The six bars of data/icons/kaiku.svg (x, y, height in its 512 square; 28 wide, fully rounded).
struct Bar { int x, y, h; QRgb color; };
constexpr Bar kBars[] = {
    {122, 216, 80, 0x7dcfff}, {170, 176, 160, 0x7aa2f7}, {218, 136, 240, 0xbb9af7},
    {266, 186, 140, 0xbb9af7}, {314, 156, 200, 0x7aa2f7}, {362, 206, 100, 0x7dcfff},
};
}

QIcon Tray::appIcon()
{
    QIcon icon;
    for (int size : {16, 22, 24, 32, 48, 64, 128, 256}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 512.0, size / 512.0);
        // the master icon: a dark rounded square with the six coloured bars
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1a, 0x1b, 0x26));
        p.drawRoundedRect(QRectF(0, 0, 512, 512), 112, 112);
        for (const Bar &b : kBars) {
            p.setBrush(QColor::fromRgb(b.color));
            p.drawRoundedRect(QRectF(b.x, b.y, 28, b.h), 14, 14);
        }
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

QIcon Tray::trayIcon()
{
    // data's tray icon: five light bars, no background, so it sits on the panel like the other tray icons
    static constexpr double bars[5][3] = {{2.75, 8, 8}, {6.75, 5, 14}, {10.75, 2, 20}, {14.75, 6, 12}, {18.75, 4, 16}};
    QIcon icon;
    for (int size : {16, 22, 24, 32, 48, 64}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 24.0, size / 24.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xc0, 0xca, 0xf5));
        for (const auto &b : bars)
            p.drawRoundedRect(QRectF(b[0], b[1], 2.5, b[2]), 1.25, 1.25);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

bool Tray::available()
{
    return qEnvironmentVariableIsEmpty("KAIKU_NO_TRAY") && QSystemTrayIcon::isSystemTrayAvailable();
}

Tray::Tray(Player *player, QQuickWindow *window, QObject *parent)
    : QObject(parent), m_player(player), m_window(window)
{
    m_menu = new QMenu;
    m_menu->addAction(tr("Show / Hide Kaiku"), this, [this] { toggleWindow(); });
    m_menu->addSeparator();
    m_playAction = m_menu->addAction(QString(), m_player, &Player::toggle);
    m_menu->addAction(tr("Next"), m_player, &Player::next);
    m_menu->addAction(tr("Previous"), m_player, &Player::previous);
    m_menu->addSeparator();
    m_menu->addAction(tr("Quit"), qApp, &QGuiApplication::quit);
    connect(m_menu, &QMenu::aboutToShow, this, &Tray::updateMenu);

    m_icon = new QSystemTrayIcon(trayIcon(), this);
    m_icon->setToolTip(QStringLiteral("Kaiku"));
    m_icon->setContextMenu(m_menu);
    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            toggleWindow();
        else if (reason == QSystemTrayIcon::MiddleClick)
            m_player->toggle();
    });
    connect(m_player, &Player::currentChanged, this, [this] {
        m_icon->setToolTip(m_player->hasCurrent() ? m_player->title() + QStringLiteral(" — ") + m_player->artist()
                                                  : QStringLiteral("Kaiku"));
    });
    updateMenu();
    m_icon->show();
}

bool Tray::visible() const
{
    return m_icon && m_icon->isVisible();
}

void Tray::showWindow()
{
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}

void Tray::toggleWindow()
{
    if (m_window->isVisible() && !(m_window->windowStates() & Qt::WindowMinimized))
        m_window->hide();
    else {
        m_window->setWindowStates(m_window->windowStates() & ~Qt::WindowMinimized);
        showWindow();
    }
}

void Tray::updateMenu()
{
    m_playAction->setText(tr("Play / Pause"));
}
