#include "Platform.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QWindow>
#include <QEvent>
#include <QKeyEvent>
#include <QCoreApplication>
#include <QMouseEvent>
#include <QTouchEvent>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QVariant>
#include <QJniObject>
#include <QtCore/qnativeinterface.h>
#endif

Platform::Platform(QObject *parent) : QObject(parent)
{
    m_hadAccess = hasStorageAccess();
#ifdef Q_OS_ANDROID
    // the person comes back from the settings page: look again
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s != Qt::ApplicationActive)
            return;
        const bool now = hasStorageAccess();
        if (now != m_hadAccess) {
            m_hadAccess = now;
            emit storageAccessChanged();
        }
    });
#endif
}

QMarginsF Platform::safeArea() const
{
    if (m_pretendInsets)
        return m_pretendedInsets;
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (m_window)
        return QMarginsF(m_window->safeAreaMargins());
#endif
    return {};
}

bool Platform::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window) {
        if (event->type() == QEvent::TouchBegin) {
            const auto *te = static_cast<QTouchEvent *>(event);
            if (!te->points().isEmpty())
                emit pressedAt(te->points().first().position().x(), te->points().first().position().y());
        } else if (event->type() == QEvent::MouseButtonPress) {
            const auto *me = static_cast<QMouseEvent *>(event);
            if (me->source() == Qt::MouseEventNotSynthesized) // a touch was reported by its TouchBegin
                emit pressedAt(me->position().x(), me->position().y());
        }
    }
    return false;
}

void Platform::setWindow(QWindow *window)
{
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (m_window)
        m_window->installEventFilter(this);
#ifdef Q_OS_ANDROID
    // The interface is dark: light icons in the status bar and the navigation bar, whatever the system theme
    // (when the window reaches under them they would otherwise follow it and can vanish).
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() -> QVariant {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid()) {
            QJniObject win = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
            QJniObject controller = win.isValid() ? win.callObjectMethod("getInsetsController",
                                                                         "()Landroid/view/WindowInsetsController;")
                                                  : QJniObject();
            if (win.isValid()) {
                // turning the screen: the old picture fades into the new one (the default turns the window with a
                // black background showing for a moment while the surface is made again)
                QJniObject attrs = win.callObjectMethod("getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
                if (attrs.isValid()) {
                    attrs.setField<jint>("rotationAnimation", 1); // ROTATION_ANIMATION_CROSSFADE
                    win.callMethod<void>("setAttributes", "(Landroid/view/WindowManager$LayoutParams;)V", attrs.object());
                }
                // the app's dark colour behind everything, in the bars too (Android 14 and older draw them
                // apart from the app; newer ones draw the app under them and these calls change nothing)
                const jint dark = static_cast<jint>(0xFF16161Eu);     // Theme.bg
                const jint surface = static_cast<jint>(0xFF1A1B26u);  // Theme.surface (the bottom bar)
                QJniObject colour("android/graphics/drawable/ColorDrawable", "(I)V", dark);
                if (colour.isValid())
                    win.callMethod<void>("setBackgroundDrawable", "(Landroid/graphics/drawable/Drawable;)V", colour.object());
                win.callMethod<void>("setStatusBarColor", "(I)V", dark);
                win.callMethod<void>("setNavigationBarColor", "(I)V", surface);
            }
            if (controller.isValid()) // APPEARANCE_LIGHT_STATUS_BARS | APPEARANCE_LIGHT_NAVIGATION_BARS cleared
                controller.callMethod<void>("setSystemBarsAppearance", "(II)V", jint(0), jint(8 | 16));
        }
        QJniEnvironment().checkAndClearExceptions();
        return {};
    });
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (window)
        connect(window, &QWindow::safeAreaMarginsChanged, this, &Platform::safeAreaChanged);
#endif
    emit safeAreaChanged();
}

void Platform::pretendSafeArea(double top, double bottom, double left, double right)
{
    m_pretendInsets = true;
    m_pretendedInsets = QMarginsF(left, top, right, bottom);
    emit safeAreaChanged();
}

bool Platform::isAndroid() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return m_pretendAndroid;
#endif
}

void Platform::pretendToBeAnAndroidPhoneWithoutStorageAccess()
{
    m_pretendAndroid = true;
    m_pretendAccess = false;
    emit storageAccessChanged();
}

void Platform::pretendToBeAPhone(bool on)
{
    m_pretendPhone = on;
    emit storageAccessChanged();
}

bool Platform::hasStorageAccess() const
{
#ifdef Q_OS_ANDROID
    // Android 11 and newer: the "all files access" switch in the app's settings
    return QJniObject::callStaticMethod<jboolean>("android/os/Environment", "isExternalStorageManager");
#else
    return m_pretendAccess;
#endif
}

bool Platform::canShare() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return m_pretendShare;
#endif
}

void Platform::shareFiles(const QStringList &paths)
{
    m_lastShared = paths;
    if (paths.isEmpty())
        return;
#ifdef Q_OS_ANDROID
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid())
        return;
    QJniEnvironment env;
    jobjectArray array = env->NewObjectArray(jsize(paths.size()), env->FindClass("java/lang/String"), nullptr);
    for (int i = 0; i < paths.size(); ++i)
        env->SetObjectArrayElement(array, i, QJniObject::fromString(paths.at(i)).object<jstring>());
    QJniObject::callStaticMethod<void>("org/kaiku/Share", "send", "(Landroid/app/Activity;[Ljava/lang/String;)V",
                                       activity.object(), array);
    env.checkAndClearExceptions();
#endif
}

QString Platform::pictureFile(const QString &name) const
{
    // (Android: the one folder besides songs that ShareProvider hands files out of)
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/share");
    QDir().mkpath(dir);
    for (const QFileInfo &old : QDir(dir).entryInfoList({QStringLiteral("*.png")}, QDir::Files)) // yesterday's are not needed any more
        if (old.lastModified().secsTo(QDateTime::currentDateTime()) > 24 * 3600)
            QFile::remove(old.filePath());
    QString clean = name;
    static const QRegularExpression bad(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
    clean.replace(bad, QStringLiteral("_"));
    return dir + QLatin1Char('/') + clean.left(80).trimmed() + QStringLiteral(".png");
}

bool Platform::copyPicture(const QString &path)
{
    const QImage img(path);
    if (img.isNull())
        return false;
    QGuiApplication::clipboard()->setImage(img);
    return true;
}

QString Platform::keepPicture(const QString &path)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/Kaiku");
    QDir().mkpath(dir);
    const QFileInfo f(path);
    QString to = dir + QLatin1Char('/') + f.fileName();
    for (int n = 2; QFile::exists(to); ++n)
        to = dir + QLatin1Char('/') + f.completeBaseName() + QStringLiteral(" %1.").arg(n) + f.suffix();
    if (!QFile::copy(path, to))
        return {};
#ifdef Q_OS_ANDROID
    // tells the gallery about it
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid()) {
        QJniObject::callStaticMethod<void>("org/kaiku/Share", "announce", "(Landroid/content/Context;Ljava/lang/String;)V",
                                           activity.object(), QJniObject::fromString(to).object<jstring>());
        QJniEnvironment().checkAndClearExceptions();
    }
#endif
    return to;
}

bool Platform::backMinimizes() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return m_pretendBackMinimizes;
#endif
}

void Platform::sendEscape()
{
    if (!m_window)
        return;
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(m_window, &press);
    QCoreApplication::sendEvent(m_window, &release);
}

void Platform::moveToBack()
{
    ++m_movedToBack;
#ifdef Q_OS_ANDROID
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid())
        activity.callMethod<jboolean>("moveTaskToBack", "(Z)Z", jboolean(true));
    QJniEnvironment().checkAndClearExceptions();
#endif
}

void Platform::requestStorageAccess()
{
    if (m_pretendAndroid) {
        m_pretendAccess = true;
        emit storageAccessChanged();
        return;
    }
#ifdef Q_OS_ANDROID
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid())
        return;
    const QJniObject package = activity.callObjectMethod("getPackageName", "()Ljava/lang/String;");
    const QJniObject uri = QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(QStringLiteral("package:") + package.toString()).object<jstring>());
    const QJniObject action = QJniObject::fromString(QStringLiteral("android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION"));
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;Landroid/net/Uri;)V", action.object<jstring>(), uri.object());
    activity.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object());
    QJniEnvironment env;
    env.checkAndClearExceptions();
#endif
}

void Platform::keepAwake(bool on)
{
#ifdef Q_OS_ANDROID
    static bool now = false;
    if (on == now)
        return;
    now = on;
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([on]() -> QVariant {
        constexpr jint kKeepScreenOn = 0x80; // WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid()) {
            QJniObject win = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
            if (win.isValid())
                win.callMethod<void>(on ? "addFlags" : "clearFlags", "(I)V", kKeepScreenOn);
        }
        QJniEnvironment().checkAndClearExceptions();
        return {};
    });
#else
    Q_UNUSED(on)
#endif
}
