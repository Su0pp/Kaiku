#include "YtDlpAndroid.h"

#include <android/log.h>

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMetaObject>
#include <QPointer>

namespace {
constexpr const char *kBridge = "org/kaiku/YtDlp";
QPointer<YtDlpAndroid> g_runner;

// The three below are called by Java on its own threads: hand the news over to the Qt thread.
void JNICALL nativeOnLine(JNIEnv *env, jclass, jlong id, jstring line)
{
    const QString text = QJniObject::fromLocalRef(env->NewLocalRef(line)).toString();
    if (g_runner)
        QMetaObject::invokeMethod(g_runner.data(), [id = qint64(id), text] {
            if (g_runner)
                emit g_runner->line(id, text);
        }, Qt::QueuedConnection);
}

void JNICALL nativeOnDone(JNIEnv *env, jclass, jlong id, jint code, jstring error)
{
    const QString text = error ? QJniObject::fromLocalRef(env->NewLocalRef(error)).toString() : QString();
    if (g_runner)
        QMetaObject::invokeMethod(g_runner.data(), [id = qint64(id), code = int(code), text] {
            if (g_runner)
                emit g_runner->finished(id, code, text);
        }, Qt::QueuedConnection);
}

void JNICALL nativeOnUpdated(JNIEnv *env, jclass, jboolean ok, jstring message)
{
    const QString text = message ? QJniObject::fromLocalRef(env->NewLocalRef(message)).toString() : QString();
    if (g_runner)
        QMetaObject::invokeMethod(g_runner.data(), [ok = bool(ok), text] {
            if (g_runner)
                emit g_runner->updated(ok, text);
        }, Qt::QueuedConnection);
}

QJniObject context()
{
    return QNativeInterface::QAndroidApplication::context();
}
} // namespace

YtDlpAndroid::YtDlpAndroid(QObject *parent) : DownloadRunner(parent)
{
    g_runner = this;
    QJniEnvironment env;
    const JNINativeMethod methods[] = {
        {"onLine", "(JLjava/lang/String;)V", reinterpret_cast<void *>(nativeOnLine)},
        {"onDone", "(JILjava/lang/String;)V", reinterpret_cast<void *>(nativeOnDone)},
        {"onUpdated", "(ZLjava/lang/String;)V", reinterpret_cast<void *>(nativeOnUpdated)},
    };
    if (env.registerNativeMethods(kBridge, methods, 3))
        __android_log_print(ANDROID_LOG_INFO, "Kaiku", "ytdlp: native handlers registered");
    else
        __android_log_print(ANDROID_LOG_ERROR, "Kaiku", "ytdlp: could not register the native methods of org.kaiku.YtDlp");
    __android_log_print(ANDROID_LOG_INFO, "Kaiku", "ytdlp: library %s (%s)", available() ? "found" : "missing",
                        qPrintable(problem()));
}

YtDlpAndroid::~YtDlpAndroid()
{
    g_runner = nullptr;
}

bool YtDlpAndroid::available() const
{
    return QJniObject::callStaticMethod<jboolean>(kBridge, "present", "()Z");
}

bool YtDlpAndroid::ffmpegAvailable() const
{
    return QJniObject::callStaticMethod<jboolean>(kBridge, "ffmpegPresent", "()Z");
}

QString YtDlpAndroid::problem() const
{
    return QJniObject::callStaticObjectMethod(kBridge, "problem", "()Ljava/lang/String;").toString();
}

void YtDlpAndroid::start(qint64 id, const QStringList &args)
{
    QJniEnvironment env;
    const jclass stringClass = env->FindClass("java/lang/String");
    jobjectArray array = env->NewObjectArray(jsize(args.size()), stringClass, nullptr);
    for (int i = 0; i < args.size(); ++i) {
        const QJniObject s = QJniObject::fromString(args.at(i));
        env->SetObjectArrayElement(array, i, s.object<jstring>());
    }
    QJniObject::callStaticMethod<void>(kBridge, "run", "(Landroid/content/Context;J[Ljava/lang/String;)V",
                                       context().object(), jlong(id), array);
    env->DeleteLocalRef(array);
    env->DeleteLocalRef(stringClass);
}

void YtDlpAndroid::cancel(qint64 id)
{
    QJniObject::callStaticMethod<void>(kBridge, "cancel", "(J)V", jlong(id));
}

void YtDlpAndroid::update()
{
    QJniObject::callStaticMethod<void>(kBridge, "update", "(Landroid/content/Context;)V", context().object());
}
