#pragma once

#include <QMarginsF>
#include <QObject>
#include <QPointer>

class QWindow;

// What the QML needs to know about the system it runs on, and the few things only the system can
// do. On the desktop everything is simply "yes"; on Android it asks the system.
class Platform : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isAndroid READ isAndroid NOTIFY storageAccessChanged)
    // A phone-sized, touch-first interface (the same as isAndroid for now)
    Q_PROPERTY(bool isMobile READ isMobile NOTIFY storageAccessChanged)
    // Can songs be handed to another app (the system's share sheet)? Android only.
    Q_PROPERTY(bool canShare READ canShare NOTIFY storageAccessChanged)
    // May the app read the music folders? (Android asks for "all files access")
    Q_PROPERTY(bool hasStorageAccess READ hasStorageAccess NOTIFY storageAccessChanged)

    // The parts of the window that the system covers (status bar, cut-outs, gesture bar), in pixels the QML
    // uses. Zero where the window is placed inside the system bars already, and on the desktop.
    Q_PROPERTY(double safeTop READ safeTop NOTIFY safeAreaChanged)
    Q_PROPERTY(double safeBottom READ safeBottom NOTIFY safeAreaChanged)
    Q_PROPERTY(double safeLeft READ safeLeft NOTIFY safeAreaChanged)
    Q_PROPERTY(double safeRight READ safeRight NOTIFY safeAreaChanged)

public:
    explicit Platform(QObject *parent = nullptr);

    bool isAndroid() const;
    bool isMobile() const { return isAndroid() || m_pretendPhone; }
    bool hasStorageAccess() const;
    bool canShare() const;

    // Android: the screen stays on while music is sent or received (a phone that sleeps drops the connection).
    void keepAwake(bool on);

    // Opens the share sheet with these song files.
    Q_INVOKABLE void shareFiles(const QStringList &paths);
    // For pictures the app draws (SharePopup): where to put one before it is shared or copied, ...
    Q_INVOKABLE QString pictureFile(const QString &name) const;
    // ... to the clipboard, ...
    Q_INVOKABLE bool copyPicture(const QString &path);
    // ... and into the Pictures folder, under Kaiku (Android, where there is no save dialog worth the name).
    // Where it went, "" if that failed.
    Q_INVOKABLE QString keepPicture(const QString &path);
    // Tests: pretend sharing works; what was shared is kept here.
    void pretendToShare(bool on = true) { m_pretendShare = on; emit storageAccessChanged(); }
    QStringList lastShared() const { return m_lastShared; }

    double safeTop() const { return safeArea().top(); }
    double safeBottom() const { return safeArea().bottom(); }
    double safeLeft() const { return safeArea().left(); }
    double safeRight() const { return safeArea().right(); }

    // Follow this window's safe area (Qt 6.9 and newer; older versions never report one).
    void setWindow(QWindow *window);
    // Tests: pretend the system covers these parts of the window.
    void pretendSafeArea(double top, double bottom, double left, double right);

    // Opens the system's settings page where the person can allow it (Android only).
    Q_INVOKABLE void requestStorageAccess();

    // The system's Back button at the very first page: Android puts the app away (the music goes on) instead of
    // closing it. Elsewhere Back closes the window as usual.
    Q_INVOKABLE bool backMinimizes() const;
    Q_INVOKABLE void moveToBack();
    // Presses and releases Escape in the window: what closes the topmost popup.
    Q_INVOKABLE void sendEscape();
    // Tests: pretend Back minimizes, and how often it was asked to.
    void pretendBackMinimizes(bool on = true) { m_pretendBackMinimizes = on; }
    int movedToBackCount() const { return m_movedToBack; }

    // Tests: behave like an Android phone that has not yet allowed access to the files; asking for
    // it (requestStorageAccess) then grants it.
    void pretendToBeAnAndroidPhoneWithoutStorageAccess();
    // Tests: the phone-sized interface on a desktop (with the files accessible).
    void pretendToBeAPhone(bool on = true);

signals:
    void storageAccessChanged();
    void safeAreaChanged();
    // A finger (or the mouse) went down somewhere in the window, in window coordinates. Only watched: the
    // press goes on to whatever it hit. The QML uses it to put the keyboard away.
    void pressedAt(double x, double y);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QMarginsF safeArea() const;

    QPointer<QWindow> m_window;
    bool m_pretendInsets = false;
    QMarginsF m_pretendedInsets;
    bool m_hadAccess = false;
    bool m_pretendAndroid = false;
    bool m_pretendPhone = false;
    bool m_pretendBackMinimizes = false;
    bool m_pretendShare = false;
    QStringList m_lastShared;
    int m_movedToBack = 0;
    bool m_pretendAccess = true;
};
