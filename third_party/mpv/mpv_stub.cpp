// A stand-in for libmpv's client API, for builds that have no libmpv to link (the first Android
// builds, and desktop builds with -DKAIKU_STUB_MPV=ON). The app starts, scans, shows and edits
// the library, but cannot play: every command fails with a message that says why.
#include <mpv/client.h>

#include <chrono>
#include <thread>

namespace {
struct Dummy {
    int unused = 0;
};
Dummy g_dummy;
mpv_event g_none = {MPV_EVENT_NONE, 0, 0, nullptr};
} // namespace

extern "C" {

mpv_handle *mpv_create(void) { return reinterpret_cast<mpv_handle *>(&g_dummy); }
int mpv_initialize(mpv_handle *) { return 0; }
void mpv_terminate_destroy(mpv_handle *) {}
int mpv_set_option_string(mpv_handle *, const char *, const char *) { return 0; }
int mpv_set_property(mpv_handle *, const char *, mpv_format, void *) { return 0; }
int mpv_set_property_string(mpv_handle *, const char *, const char *) { return 0; }
int mpv_get_property(mpv_handle *, const char *, mpv_format, void *) { return MPV_ERROR_PROPERTY_UNAVAILABLE; }
char *mpv_get_property_string(mpv_handle *, const char *) { return nullptr; }
void mpv_free(void *) {}
int mpv_command(mpv_handle *, const char **) { return MPV_ERROR_UNSUPPORTED; }
int mpv_observe_property(mpv_handle *, uint64_t, const char *, mpv_format) { return 0; }
int mpv_unobserve_property(mpv_handle *, uint64_t) { return 0; }
void mpv_set_wakeup_callback(mpv_handle *, void (*)(void *), void *) {}

mpv_event *mpv_wait_event(mpv_handle *, double timeout)
{
    if (timeout > 0)
        std::this_thread::sleep_for(std::chrono::duration<double>(timeout));
    return &g_none;
}

const char *mpv_error_string(int) { return "this build has no audio engine (libmpv is not linked)"; }

} // extern "C"
