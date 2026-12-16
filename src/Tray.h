#pragma once

#include <QIcon>
#include <QObject>

class Player;
class QMenu;
class QAction;
class QQuickWindow;
class QSystemTrayIcon;

// The system tray icon. While it is up, closing the window only hides it and the
// music keeps playing; "Quit" in the tray menu is what ends the app.
class Tray : public QObject
{
    Q_OBJECT
public:
    Tray(Player *player, QQuickWindow *window, QObject *parent = nullptr);

    // The app icon, drawn in code so it needs no image files.
    static QIcon appIcon();
    // The five light bars for the system tray (no background).
    static QIcon trayIcon();
    static bool available();

    bool visible() const;

private:
    void toggleWindow();
    void showWindow();
    void updateMenu();

    Player *m_player;
    QQuickWindow *m_window;
    QSystemTrayIcon *m_icon = nullptr;
    QMenu *m_menu = nullptr;
    QAction *m_playAction = nullptr;
};
