#include "AndroidMedia.h"

#include <android/log.h>

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMetaObject>
#include <QPointer>

namespace {

QPointer<MediaControls> g_controls;

// Called by Java on its own thread: hand the button over to the thread the player lives in.
void JNICALL nativeOnAction(JNIEnv *, jclass, jint action, jlong arg)
{
    __android_log_print(ANDROID_LOG_INFO, "Kaiku", "media: button %d reached native code", int(action));
    if (!g_controls) {
        __android_log_print(ANDROID_LOG_WARN, "Kaiku", "media: no MediaControls to receive it");
        return;
    }
    // pausing needs no event loop: do it right here, then let the normal path catch the rest up
    g_controls->immediate(int(action));
    QMetaObject::invokeMethod(
        g_controls.data(), [a = int(action), v = qint64(arg)] {
            __android_log_print(ANDROID_LOG_INFO, "Kaiku", "media: button %d handled on the Qt thread", a);
            if (g_controls)
                g_controls->handleAction(a, v);
        },
        Qt::QueuedConnection);
}

QJniObject jstr(const QString &s)
{
    return QJniObject::fromString(s);
}

} // namespace

void AndroidMediaSink::registerNatives(MediaControls *controls)
{
    g_controls = controls;
    QJniEnvironment env;
    const JNINativeMethod methods[] = {
        {"onAction", "(IJ)V", reinterpret_cast<void *>(nativeOnAction)},
    };
    if (env.registerNativeMethods("org/kaiku/MediaBridge", methods, 1))
        __android_log_print(ANDROID_LOG_INFO, "Kaiku", "media: native button handler registered");
    else
        __android_log_print(ANDROID_LOG_ERROR, "Kaiku", "media: could not register org.kaiku.MediaBridge's native method");
}

void AndroidMediaSink::publish(const MediaState &s)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid())
        return;
    if (!s.active) {
        QJniObject::callStaticMethod<void>("org/kaiku/MediaBridge", "clear", "(Landroid/content/Context;)V",
                                           context.object());
        return;
    }
    QJniObject::callStaticMethod<void>(
        "org/kaiku/MediaBridge", "update",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;JJZFZI)V",
        context.object(), jstr(s.title).object<jstring>(), jstr(s.artist).object<jstring>(),
        jstr(s.album).object<jstring>(), jstr(s.coverPath).object<jstring>(), jlong(s.durationMs),
        jlong(s.positionMs), jboolean(s.playing), jfloat(s.speed), jboolean(s.shuffle), jint(s.repeat));
}

void AndroidMediaSink::publishQueue(const QStringList &upcoming)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid())
        return;
    QJniObject::callStaticMethod<void>("org/kaiku/MediaBridge", "setQueue", "(Landroid/content/Context;Ljava/lang/String;)V",
                                       context.object(), jstr(upcoming.join(QLatin1Char('\n'))).object<jstring>());
}
