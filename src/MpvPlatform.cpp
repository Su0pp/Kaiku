#include "MpvPlatform.h"

#include <mpv/client.h>

#include <QByteArray>
#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>

#include <dlfcn.h>
#endif

namespace MpvPlatform {

#ifdef Q_OS_ANDROID
namespace {

// ffmpeg (inside libmpv's libavcodec) and mpv's AudioTrack output reach Android through JNI and
// need to be told which Java VM they live in.
void giveFfmpegTheJavaVm()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    void *lib = dlopen("libavcodec.so", RTLD_NOW); // already loaded with libmpv: this finds it
    if (!lib) {
        qWarning("mpv: libavcodec.so is not loaded (%s)", dlerror());
        return;
    }
    using SetJavaVm = int (*)(void *vm, void *log_ctx);
    const auto set = reinterpret_cast<SetJavaVm>(dlsym(lib, "av_jni_set_java_vm"));
    if (!set) {
        qWarning("mpv: av_jni_set_java_vm not found in libavcodec.so");
        return;
    }
    if (set(QJniEnvironment::javaVM(), nullptr) < 0)
        qWarning("mpv: av_jni_set_java_vm failed");
}

} // namespace
#endif

void prepare(mpv_handle *h, bool forPlayback)
{
#ifdef Q_OS_ANDROID
    giveFfmpegTheJavaVm();
    if (forPlayback && qgetenv("KAIKU_AO").isEmpty()) {
        if (const int r = mpv_set_option_string(h, "ao", "audiotrack,opensles"); r < 0)
            qWarning("mpv: ao=audiotrack,opensles: %s", mpv_error_string(r));
    }
#else
    Q_UNUSED(h)
    Q_UNUSED(forPlayback)
#endif
}

} // namespace MpvPlatform
