package org.kaiku;

import android.Manifest;
import android.app.Activity;
import android.app.Application;
import android.os.Handler;
import android.os.Looper;
import android.os.Bundle;
import android.util.Log;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;

/**
 * Glue between Kaiku's C++ (AndroidMedia.cpp) and the media service.
 * C++ calls update()/clear() with what is playing; the service and the system's buttons call back
 * through onAction(), which is implemented in C++.
 */
public final class MediaBridge {
    // Same numbers as MediaControls::Action in src/MediaControls.h.
    public static final int PLAY = 0, PAUSE = 1, TOGGLE = 2, NEXT = 3, PREVIOUS = 4, STOP = 5, SEEK_TO = 6, SHUFFLE = 7, REPEAT = 8, PLAY_UPCOMING = 9;

    /** What is playing now; written by C++ (any thread), read by the service. */
    static final class State {
        String title = "", artist = "", album = "", cover = "";
        long durationMs, positionMs;
        boolean playing;
        float speed = 1f;
        boolean shuffle;
        int repeat; // 0 off, 1 all, 2 one
        long updatedAt = android.os.SystemClock.elapsedRealtime(); // when positionMs was true
    }

    private static volatile State state; // null: nothing to show
    /** Setting "Resume when headphones connect" (pushed from C++); read by MediaService. */
    static volatile boolean resumeOnConnect = true;

    public static void setResumeOnConnect(boolean on) {
        resumeOnConnect = on;
    }
    private static boolean askedForNotifications;
    private static boolean watchingActivity;
    private static final Handler ui = new Handler(Looper.getMainLooper());

    private MediaBridge() {}

    /** Implemented in C++ (registered with RegisterNatives). */
    private static native void onAction(int action, long arg);

    /** The service and the session call this; it is harmless if the app's C++ is not running. */
    static void sendAction(int action, long arg) {
        try {
            Log.i("Kaiku", "media: button " + action);
            showAtOnce(action);
            onAction(action, arg);
        } catch (UnsatisfiedLinkError e) {
            // the process was started for the service alone: nothing to control
            Log.w("Kaiku", "media: button " + action + " but the native handler is not registered: " + e);
        }
    }

    /**
     * Play/pause shown straight away, without waiting for the Qt thread (which may be frozen while the app is in
     * the background): the notification must not claim "playing" after the music was paused. The real state
     * from C++ replaces this as soon as it arrives.
     */
    private static void showAtOnce(int action) {
        State old = state;
        if (old == null || (action != PLAY && action != PAUSE && action != STOP && action != TOGGLE
                && action != SHUFFLE && action != REPEAT))
            return;
        long now = android.os.SystemClock.elapsedRealtime();
        State s = new State();
        s.title = old.title; s.artist = old.artist; s.album = old.album; s.cover = old.cover;
        s.durationMs = old.durationMs;
        s.speed = old.speed;
        s.positionMs = old.playing ? old.positionMs + (long) ((now - old.updatedAt) * old.speed) : old.positionMs;
        s.updatedAt = now;
        s.shuffle = action == SHUFFLE ? !old.shuffle : old.shuffle;
        s.repeat = action == REPEAT ? (old.repeat + 1) % 3 : old.repeat;
        boolean playingNow = old.playing;
        if (action == PLAY) playingNow = true;
        else if (action == PAUSE || action == STOP) playingNow = false;
        else if (action == TOGGLE) playingNow = !old.playing;
        s.playing = playingNow;
        state = s;
        MediaService service = MediaService.instance;
        if (service != null) {
            service.refreshFromAnyThread();
            KaikuWidget.refresh(service.getApplicationContext());
            QueueWidget.refresh(service.getApplicationContext());
        }
    }

    private static volatile String lyric = "";

    /** The line being sung ("" = none), for the widget; called from C++ when the setting is on. */
    public static void setLyric(Context context, String line) {
        lyric = line == null ? "" : line;
        KaikuWidget.refresh(context.getApplicationContext());
        QueueWidget.refresh(context.getApplicationContext());
    }

    private static volatile String queue = "";

    /** The songs that come next ("title\tartist" per line), for the queue widget; called from C++. */
    public static void setQueue(Context context, String upcoming) {
        queue = upcoming == null ? "" : upcoming;
        QueueWidget.refresh(context.getApplicationContext());
    }

    static String currentQueue() {
        return queue;
    }

    static String currentLyric() {
        return lyric;
    }

    static State currentState() {
        return state;
    }

    public static void update(Context context, String title, String artist, String album, String cover,
                              long durationMs, long positionMs, boolean playing, float speed,
                              boolean shuffle, int repeat) {
        State s = new State();
        s.title = title == null ? "" : title;
        s.artist = artist == null ? "" : artist;
        s.album = album == null ? "" : album;
        s.cover = cover == null ? "" : cover;
        s.durationMs = durationMs;
        s.positionMs = positionMs;
        s.playing = playing;
        s.speed = speed;
        s.shuffle = shuffle;
        s.repeat = repeat;
        state = s;
        askForNotifications(context);
        watchActivity(context);
        poke(context);
        KaikuWidget.refresh(context.getApplicationContext());
        QueueWidget.refresh(context.getApplicationContext());
    }

    public static void clear(Context context) {
        state = null;
        poke(context);
        KaikuWidget.refresh(context.getApplicationContext());
        QueueWidget.refresh(context.getApplicationContext());
    }

    private static void poke(Context context) {
        try {
            if (MediaService.instance != null) {
                MediaService.instance.refreshFromAnyThread();
            } else if (state != null) {
                Intent i = new Intent(context, MediaService.class);
                if (state.playing)
                    context.startForegroundService(i);
                else
                    context.startService(i);
            }
        } catch (RuntimeException e) {
            // e.g. not allowed to start a service from the background: the next change tries again
            android.util.Log.w("Kaiku", "media service: " + e);
        }
    }

    private static void watchActivity(Context context) {
        if (watchingActivity || !(context instanceof Activity))
            return;
        watchingActivity = true;
        final Activity activity = (Activity) context;
        activity.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityDestroyed(Activity a) {
                if (a.isFinishing())
                    quit(a);
            }
            @Override public void onActivityStopped(Activity a) {}
            @Override public void onActivityStarted(Activity a) {}
            @Override public void onActivityCreated(Activity a, Bundle b) {}
            @Override public void onActivityResumed(Activity a) {}
            @Override public void onActivityPaused(Activity a) {}
            @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
        });
    }

    /**
     * The activity is finishing for good (swiped out of the recent apps, closed): stop the music and end the
     * process. Qt would otherwise leave the process half alive, still playing, and crash on the next start.
     */
    static void quit(Context context) {
        Log.i("Kaiku", "media: the app was closed, stopping");
        state = null;
        KaikuWidget.refresh(context.getApplicationContext());
        QueueWidget.refresh(context.getApplicationContext());
        try {
            context.stopService(new Intent(context, MediaService.class));
        } catch (RuntimeException e) {
            // already gone
        }
        // On its own thread: Qt's shutdown can keep the UI thread busy (or stuck), and this must not wait for it.
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    Thread.sleep(400); // a moment for Qt to save and close the library
                } catch (InterruptedException e) {
                    // go on
                }
                android.os.Process.killProcess(android.os.Process.myPid());
            }
        }).start();
    }

    /** Android 13+ shows no notification (and so no lock-screen controls) without this permission. */
    private static void askForNotifications(final Context context) {
        if (Build.VERSION.SDK_INT < 33 || askedForNotifications || !(context instanceof Activity))
            return;
        if (context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED)
            return;
        askedForNotifications = true;
        final Activity activity = (Activity) context;
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                activity.requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 4711);
            }
        });
    }
}
