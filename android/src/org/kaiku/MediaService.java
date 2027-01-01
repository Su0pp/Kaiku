package org.kaiku;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.Icon;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;

/**
 * Keeps Kaiku alive while music plays (foreground service, type mediaPlayback) and shows the media
 * notification, the lock-screen controls and the Bluetooth/headphone buttons through a MediaSession.
 * The playing itself stays in C++ (libmpv); this only mirrors it and sends the buttons back.
 */
public class MediaService extends Service {
    static volatile MediaService instance;

    private static final String CHANNEL = "playback";
    private static final int NOTIFICATION_ID = 1;
    private static final String A_PLAY = "org.kaiku.PLAY", A_PAUSE = "org.kaiku.PAUSE",
            A_NEXT = "org.kaiku.NEXT", A_PREV = "org.kaiku.PREVIOUS", A_STOP = "org.kaiku.STOP",
            A_SHUFFLE = "org.kaiku.SHUFFLE", A_REPEAT = "org.kaiku.REPEAT";

    private final Handler handler = new Handler(Looper.getMainLooper());
    private MediaSession session;
    private NotificationManager notifications;
    private AudioManager audio;
    private AudioFocusRequest focusRequest;
    private boolean haveFocus;
    private boolean pausedByFocusLoss;
    private boolean foreground;
    private String coverPath = "";
    private Bitmap cover;      // for the lock screen and the media player (large)
    private Bitmap coverSmall; // for the notification's own picture

    // When the music was playing as the headphones / Bluetooth speaker went away (0: not just now).
    private long noisyAt;
    private static final long RESUME_WINDOW_MS = 10 * 60 * 1000;

    private final BroadcastReceiver noisy = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            // headphones unplugged / Bluetooth disconnected: do not blast the speaker
            MediaBridge.State s = MediaBridge.currentState();
            noisyAt = s != null && s.playing ? android.os.SystemClock.elapsedRealtime() : 0;
            MediaBridge.sendAction(MediaBridge.PAUSE, 0);
        }
    };

    /** Headphones, a headset, a Bluetooth speaker or a USB sound device: something to listen on. */
    private static boolean isListeningDevice(android.media.AudioDeviceInfo d) {
        if (!d.isSink()) return false;
        switch (d.getType()) {
            case 3:  // wired headset
            case 4:  // wired headphones
            case 8:  // Bluetooth A2DP
            case 11: // USB device (a DAC)
            case 22: // USB headset
            case 23: // hearing aid
            case 26: // Bluetooth LE headset (Android 12+)
            case 27: // Bluetooth LE broadcast
                return true;
            default:
                return false;
        }
    }

    // Connected again soon after the music stopped because they were gone: carry on.
    private final android.media.AudioDeviceCallback devices = new android.media.AudioDeviceCallback() {
        @Override
        public void onAudioDevicesAdded(android.media.AudioDeviceInfo[] added) {
            if (noisyAt == 0 || !MediaBridge.resumeOnConnect) return;
            if (android.os.SystemClock.elapsedRealtime() - noisyAt > RESUME_WINDOW_MS) {
                noisyAt = 0;
                return;
            }
            for (android.media.AudioDeviceInfo d : added) {
                if (!isListeningDevice(d)) continue;
                MediaBridge.State s = MediaBridge.currentState();
                noisyAt = 0;
                if (s != null && !s.playing) {
                    Log.i("Kaiku", "media: headphones connected again (type " + d.getType() + "), resuming");
                    MediaBridge.sendAction(MediaBridge.PLAY, 0);
                }
                return;
            }
        }
    };

    private final AudioManager.OnAudioFocusChangeListener focusListener = new AudioManager.OnAudioFocusChangeListener() {
        @Override
        public void onAudioFocusChange(int change) {
            MediaBridge.State s = MediaBridge.currentState();
            if (change == AudioManager.AUDIOFOCUS_LOSS) {
                pausedByFocusLoss = false;
                haveFocus = false;
                MediaBridge.sendAction(MediaBridge.PAUSE, 0);
            } else if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT
                    || change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK) {
                // a call or another app speaking: pause, and carry on afterwards
                if (s != null && s.playing) {
                    pausedByFocusLoss = true;
                    MediaBridge.sendAction(MediaBridge.PAUSE, 0);
                }
            } else if (change == AudioManager.AUDIOFOCUS_GAIN) {
                if (pausedByFocusLoss) {
                    pausedByFocusLoss = false;
                    MediaBridge.sendAction(MediaBridge.PLAY, 0);
                }
            }
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        instance = this;
        notifications = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        audio = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Playback", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        notifications.createNotificationChannel(channel);

        session = new MediaSession(this, "Kaiku");
        session.setCallback(new MediaSession.Callback() {
            @Override public void onPlay() { MediaBridge.sendAction(MediaBridge.PLAY, 0); }
            @Override public void onPause() { MediaBridge.sendAction(MediaBridge.PAUSE, 0); }
            @Override public void onSkipToNext() { MediaBridge.sendAction(MediaBridge.NEXT, 0); }
            @Override public void onSkipToPrevious() { MediaBridge.sendAction(MediaBridge.PREVIOUS, 0); }
            @Override public void onStop() { MediaBridge.sendAction(MediaBridge.STOP, 0); }
            @Override public void onSeekTo(long pos) { MediaBridge.sendAction(MediaBridge.SEEK_TO, pos); }
            @Override public void onCustomAction(String action, android.os.Bundle extras) {
                if (A_SHUFFLE.equals(action)) MediaBridge.sendAction(MediaBridge.SHUFFLE, 0);
                else if (A_REPEAT.equals(action)) MediaBridge.sendAction(MediaBridge.REPEAT, 0);
            }
        });
        session.setActive(true);

        IntentFilter filter = new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY);
        if (Build.VERSION.SDK_INT >= 33)
            registerReceiver(noisy, filter, Context.RECEIVER_NOT_EXPORTED);
        else
            registerReceiver(noisy, filter);
        audio.registerAudioDeviceCallback(devices, handler);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent == null ? null : intent.getAction();
        if (action != null) {
            switch (action) {
                case A_PLAY: MediaBridge.sendAction(MediaBridge.PLAY, 0); break;
                case A_PAUSE: MediaBridge.sendAction(MediaBridge.PAUSE, 0); break;
                case A_NEXT: MediaBridge.sendAction(MediaBridge.NEXT, 0); break;
                case A_PREV: MediaBridge.sendAction(MediaBridge.PREVIOUS, 0); break;
                case A_STOP: MediaBridge.sendAction(MediaBridge.STOP, 0); break;
                case A_SHUFFLE: MediaBridge.sendAction(MediaBridge.SHUFFLE, 0); break;
                case A_REPEAT: MediaBridge.sendAction(MediaBridge.REPEAT, 0); break;
                default: break;
            }
        }
        refresh();
        return START_NOT_STICKY;
    }

    /** Swiped away from the recent apps: quit, so the music stops (Qt would otherwise keep running). */
    @Override
    public void onTaskRemoved(Intent rootIntent) {
        stopForeground(STOP_FOREGROUND_REMOVE);
        notifications.cancel(NOTIFICATION_ID);
        MediaBridge.quit(this);
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        instance = null;
        notifications.cancel(NOTIFICATION_ID);
        abandonFocus();
        audio.unregisterAudioDeviceCallback(devices);
        try {
            unregisterReceiver(noisy);
        } catch (RuntimeException e) {
            // not registered
        }
        session.setActive(false);
        session.release();
        super.onDestroy();
    }

    void refreshFromAnyThread() {
        handler.post(new Runnable() {
            @Override
            public void run() {
                refresh();
            }
        });
    }

    /** Mirrors MediaBridge's state into the session and the notification (main thread). */
    private void refresh() {
        MediaBridge.State s = MediaBridge.currentState();
        if (s == null) {
            abandonFocus();
            stopForeground(STOP_FOREGROUND_REMOVE);
            notifications.cancel(NOTIFICATION_ID); // (a paused one is not the service's any more, see below)
            foreground = false;
            stopSelf();
            return;
        }
        if (!s.cover.equals(coverPath)) {
            coverPath = s.cover;
            float density = getResources().getDisplayMetrics().density;
            cover = loadCover(coverPath, Math.round(320 * density));
            coverSmall = cover; // some players take the notification's picture instead: the same sharp one
        }
        if (s.playing)
            requestFocus();

        MediaMetadata.Builder meta = new MediaMetadata.Builder()
                .putString(MediaMetadata.METADATA_KEY_TITLE, s.title)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, s.artist)
                .putString(MediaMetadata.METADATA_KEY_ALBUM, s.album)
                .putLong(MediaMetadata.METADATA_KEY_DURATION, s.durationMs);
        if (cover != null)
            meta.putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, cover).putBitmap(MediaMetadata.METADATA_KEY_ART, cover);
        session.setMetadata(meta.build());

        long actions = PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE
                | PlaybackState.ACTION_SKIP_TO_NEXT | PlaybackState.ACTION_SKIP_TO_PREVIOUS
                | PlaybackState.ACTION_SEEK_TO | PlaybackState.ACTION_STOP;
        // Android 13+ builds the lock screen and quick-settings player from the session, not the notification's
        // buttons: shuffle and repeat go in as custom actions (they take the free slots left and right of
        // previous / play / next).
        PlaybackState.Builder state = new PlaybackState.Builder()
                .setActions(actions)
                .addCustomAction(new PlaybackState.CustomAction.Builder(A_SHUFFLE,
                        s.shuffle ? "Shuffle on" : "Shuffle off",
                        drawable(s.shuffle ? "ic_shuffle_on" : "ic_shuffle")).build())
                .addCustomAction(new PlaybackState.CustomAction.Builder(A_REPEAT,
                        s.repeat == 2 ? "Repeat one" : s.repeat == 1 ? "Repeat all" : "Repeat off",
                        drawable(s.repeat == 2 ? "ic_repeat_one" : s.repeat == 1 ? "ic_repeat_all" : "ic_repeat")).build());
        session.setPlaybackState(state
                .setState(s.playing ? PlaybackState.STATE_PLAYING : PlaybackState.STATE_PAUSED,
                        s.playing ? s.positionMs + (long) ((SystemClock.elapsedRealtime() - s.updatedAt) * s.speed)
                                  : s.positionMs,
                        s.playing ? s.speed : 0f, SystemClock.elapsedRealtime())
                .build());

        Notification n = buildNotification(s);
        if (s.playing) {
            if (!foreground) {
                if (Build.VERSION.SDK_INT >= 29)
                    startForeground(NOTIFICATION_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
                else
                    startForeground(NOTIFICATION_ID, n);
                foreground = true;
            } else {
                notifications.notify(NOTIFICATION_ID, n);
            }
        } else {
            if (foreground) {
                // paused: the notification stays (and can be swiped away) but the service may be stopped
                stopForeground(STOP_FOREGROUND_DETACH);
                foreground = false;
            }
            notifications.notify(NOTIFICATION_ID, n);
        }
    }

    private Notification buildNotification(MediaBridge.State s) {
        Notification.Builder b = new Notification.Builder(this, CHANNEL);
        b.setSmallIcon(drawable("ic_stat_kaiku"));
        b.setContentTitle(s.title);
        b.setContentText(s.artist.isEmpty() ? s.album : s.artist);
        b.setSubText(s.artist.isEmpty() ? null : s.album);
        if (coverSmall != null)
            b.setLargeIcon(coverSmall);
        b.setOnlyAlertOnce(true);
        b.setShowWhen(false);
        b.setVisibility(Notification.VISIBILITY_PUBLIC);
        b.setOngoing(s.playing);
        b.setCategory(Notification.CATEGORY_TRANSPORT);

        Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (launch != null)
            b.setContentIntent(PendingIntent.getActivity(this, 0, launch,
                    PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
        b.setDeleteIntent(servicePending(A_STOP));

        // shuffle, previous, play/pause, next, repeat: the compact view shows the middle three
        b.addAction(action(s.shuffle ? "ic_shuffle_on" : "ic_shuffle", s.shuffle ? "Shuffle on" : "Shuffle off", A_SHUFFLE));
        b.addAction(action("ic_prev", "Previous", A_PREV));
        if (s.playing)
            b.addAction(action("ic_pause", "Pause", A_PAUSE));
        else
            b.addAction(action("ic_play", "Play", A_PLAY));
        b.addAction(action("ic_next", "Next", A_NEXT));
        b.addAction(action(s.repeat == 2 ? "ic_repeat_one" : s.repeat == 1 ? "ic_repeat_all" : "ic_repeat",
                s.repeat == 2 ? "Repeat one" : s.repeat == 1 ? "Repeat all" : "Repeat off", A_REPEAT));

        b.setStyle(new Notification.MediaStyle()
                .setMediaSession(session.getSessionToken())
                .setShowActionsInCompactView(1, 2, 3));
        return b.build();
    }

    private Notification.Action action(String icon, String label, String intentAction) {
        return new Notification.Action.Builder(Icon.createWithResource(this, drawable(icon)), label,
                servicePending(intentAction)).build();
    }

    private PendingIntent servicePending(String intentAction) {
        Intent i = new Intent(this, MediaService.class).setAction(intentAction);
        return PendingIntent.getService(this, 0, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private int drawable(String name) {
        return getResources().getIdentifier(name, "drawable", getPackageName());
    }

    /**
     * The cover at about `target` pixels on its longer side, scaled down smoothly. The system would otherwise
     * shrink the full-size picture itself with a cheap filter, which looks jagged and blurry in the notification.
     */
    private static Bitmap loadCover(String path, int target) {
        if (path == null || path.isEmpty())
            return null;
        try {
            BitmapFactory.Options bounds = new BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            BitmapFactory.decodeFile(path, bounds);
            int sample = 1;
            // decode at no less than twice the target, then halve with a smooth filter
            while (bounds.outWidth / (sample * 2) >= target * 2 && bounds.outHeight / (sample * 2) >= target * 2)
                sample *= 2;
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inSampleSize = sample;
            o.inPreferredConfig = Bitmap.Config.ARGB_8888;
            Bitmap bmp = BitmapFactory.decodeFile(path, o);
            if (bmp == null)
                return null;
            Log.i("Kaiku", "media: cover " + bounds.outWidth + "x" + bounds.outHeight + " (decoded " + bmp.getWidth()
                    + "x" + bmp.getHeight() + "), shown at up to " + target);
            // The players show the picture square. A wide one (a 1280x720 thumbnail, say) is cut to its middle
            // square here, once and with care, so the system need not crop and stretch it with its cheap filter.
            if (bmp.getWidth() != bmp.getHeight()) {
                int side = Math.min(bmp.getWidth(), bmp.getHeight());
                Bitmap square = Bitmap.createBitmap(bmp, (bmp.getWidth() - side) / 2, (bmp.getHeight() - side) / 2,
                        side, side);
                if (square != bmp)
                    bmp.recycle();
                bmp = square;
            }
            if (bmp.getWidth() < target && bmp.getWidth() * 2 >= target) {
                // a little short of the size it is shown at: enlarge it once, smoothly, to exactly that
                Bitmap big = Bitmap.createScaledBitmap(bmp, target, target, true);
                if (big != bmp)
                    bmp.recycle();
                bmp = big;
            }
            while (Math.max(bmp.getWidth(), bmp.getHeight()) > target) {
                int longer = Math.max(bmp.getWidth(), bmp.getHeight());
                int next = Math.max(target, longer / 2); // never more than half at a time: each step stays sharp
                int w = Math.max(1, Math.round(bmp.getWidth() * (float) next / longer));
                int h = Math.max(1, Math.round(bmp.getHeight() * (float) next / longer));
                Bitmap scaled = Bitmap.createScaledBitmap(bmp, w, h, true);
                if (scaled != bmp)
                    bmp.recycle();
                bmp = scaled;
            }
            return bmp;
        } catch (RuntimeException | OutOfMemoryError e) {
            return null;
        }
    }

    private void requestFocus() {
        if (haveFocus)
            return;
        if (focusRequest == null) {
            focusRequest = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(new AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_MEDIA)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build())
                    .setOnAudioFocusChangeListener(focusListener, handler)
                    .build();
        }
        haveFocus = audio.requestAudioFocus(focusRequest) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
    }

    private void abandonFocus() {
        if (focusRequest != null && haveFocus)
            audio.abandonAudioFocusRequest(focusRequest);
        haveFocus = false;
        pausedByFocusLoss = false;
    }
}
