#pragma once

typedef struct mpv_handle mpv_handle;

namespace MpvPlatform {

// Things this system needs before an mpv handle is initialised: on Android the Java VM for
// ffmpeg's JNI parts and the Android audio outputs. Nothing on the desktop. Call it for every
// handle that will be initialised, before mpv_initialize(); `forPlayback` is false for the
// handle that only decodes to a file.
void prepare(mpv_handle *h, bool forPlayback);

} // namespace MpvPlatform
