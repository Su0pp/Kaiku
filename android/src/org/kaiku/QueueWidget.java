package org.kaiku;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.appwidget.AppWidgetProvider;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.View;
import android.widget.RemoteViews;

/**
 * The second home-screen widget: a larger one with what is playing and the songs that come next, plus previous /
 * play-pause / next. Same data as KaikuWidget (MediaBridge); the queue arrives from C++ through setQueue().
 * How many queue rows show depends on the widget's height.
 */
public final class QueueWidget extends AppWidgetProvider {
    private static final String ACTION = "org.kaiku.queuewidget.BUTTON";
    private static final String EXTRA = "button";
    private static final String ACTION_ROW = "org.kaiku.queuewidget.ROW";
    static final String EXTRA_ROW = "row";

    private static String shownKey = "";

    @Override
    public void onUpdate(Context context, AppWidgetManager manager, int[] ids) {
        show(context, true);
    }

    @Override
    public void onAppWidgetOptionsChanged(Context context, AppWidgetManager manager, int id, Bundle options) {
        show(context, true);
    }

    @Override
    public void onEnabled(Context context) {
        show(context, true);
    }

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent != null && ACTION_ROW.equals(intent.getAction())) {
            int row = intent.getIntExtra(EXTRA_ROW, -1);
            if (MediaBridge.currentState() != null && row >= 0)
                MediaBridge.sendAction(MediaBridge.PLAY_UPCOMING, row); // the row-th of the songs that come next
            return;
        }
        if (intent != null && ACTION.equals(intent.getAction())) {
            int button = intent.getIntExtra(EXTRA, -1);
            if (MediaBridge.currentState() == null) {
                Intent i = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
                if (i != null) {
                    i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    context.startActivity(i);
                }
            } else if (button >= 0) {
                MediaBridge.sendAction(button, 0);
            }
            return;
        }
        super.onReceive(context, intent);
    }

    private static int res(Context context, String type, String name) {
        return context.getResources().getIdentifier(name, type, context.getPackageName());
    }

    private static PendingIntent button(Context context, int code, int action) {
        Intent i = new Intent(context, QueueWidget.class).setAction(ACTION).putExtra(EXTRA, action);
        return PendingIntent.getBroadcast(context, code, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    /** Called by MediaBridge whenever what is playing or the queue changes; does nothing without a widget or news. */
    static void refresh(Context context) {
        show(context, false);
    }

    private static synchronized void show(Context context, boolean force) {
        try {
            MediaBridge.State s = MediaBridge.currentState();
            String queue = s == null ? "" : MediaBridge.currentQueue();
            String key = s == null ? "" : s.title + "\n" + s.artist + "\n" + s.playing + "\n" + queue;
            if (!force && key.equals(shownKey))
                return;
            AppWidgetManager manager = AppWidgetManager.getInstance(context);
            int[] ids = manager.getAppWidgetIds(new ComponentName(context, QueueWidget.class));
            if (ids == null || ids.length == 0)
                return;
            shownKey = key;
            String[] rows = queue.isEmpty() ? new String[0] : queue.split("\n");
            Intent open = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
            PendingIntent openPending = open == null ? null
                    : PendingIntent.getActivity(context, 5, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

            for (int id : ids) {
                RemoteViews v = new RemoteViews(context.getPackageName(), res(context, "layout", "kaiku_queue_widget"));
                if (s == null) {
                    v.setTextViewText(res(context, "id", "qw_title"), "Nothing playing");
                    v.setTextViewText(res(context, "id", "qw_artist"), "Tap to open Kaiku");
                    v.setTextViewText(res(context, "id", "qw_dur"), "");
                    v.setImageViewResource(res(context, "id", "qw_cover"), res(context, "mipmap", "ic_launcher"));
                    v.setImageViewResource(res(context, "id", "qw_play"), res(context, "drawable", "ic_play"));
                } else {
                    v.setTextViewText(res(context, "id", "qw_title"), s.title.isEmpty() ? "Kaiku" : s.title);
                    v.setTextViewText(res(context, "id", "qw_artist"), s.artist);
                    v.setTextViewText(res(context, "id", "qw_dur"), length(s.durationMs));
                    Bitmap c = thumb(s.cover);
                    if (c != null) v.setImageViewBitmap(res(context, "id", "qw_cover"), c);
                    else v.setImageViewResource(res(context, "id", "qw_cover"), res(context, "mipmap", "ic_launcher"));
                    v.setImageViewResource(res(context, "id", "qw_play"), res(context, "drawable", s.playing ? "ic_pause" : "ic_play"));
                }
                int shown = s == null ? 0 : rows.length;
                v.setViewVisibility(res(context, "id", "qw_next_label"), shown > 0 ? View.VISIBLE : View.GONE);
                v.setViewVisibility(res(context, "id", "qw_list"), shown > 0 ? View.VISIBLE : View.GONE);
                // the list scrolls: its rows come from QueueWidgetService (one adapter per widget, hence the data)
                Intent adapter = new Intent(context, QueueWidgetService.class);
                adapter.putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, id);
                adapter.setData(Uri.parse(adapter.toUri(Intent.URI_INTENT_SCHEME)));
                setRows(v, res(context, "id", "qw_list"), adapter);
                Intent rowIntent = new Intent(context, QueueWidget.class).setAction(ACTION_ROW);
                v.setPendingIntentTemplate(res(context, "id", "qw_list"),
                        PendingIntent.getBroadcast(context, 14, rowIntent, PendingIntent.FLAG_MUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
                v.setOnClickPendingIntent(res(context, "id", "qw_prev"), button(context, 11, MediaBridge.PREVIOUS));
                v.setOnClickPendingIntent(res(context, "id", "qw_play"), button(context, 12, MediaBridge.TOGGLE));
                v.setOnClickPendingIntent(res(context, "id", "qw_next"), button(context, 13, MediaBridge.NEXT));
                if (openPending != null)
                    v.setOnClickPendingIntent(res(context, "id", "qw_root"), openPending);
                manager.updateAppWidget(id, v);
                rowsChanged(manager, id, res(context, "id", "qw_list"));
            }
        } catch (RuntimeException e) {
            Log.w("Kaiku", "queue widget: " + e);
        }
    }

    // Android 15 calls these two deprecated. What replaces them (RemoteCollectionItems) does not exist on Android 11, which
    // Kaiku supports, and sends the whole queue with its covers in one go instead of the rows that are looked at.
    @SuppressWarnings("deprecation")
    private static void setRows(RemoteViews v, int list, Intent adapter) {
        v.setRemoteAdapter(list, adapter);
    }

    @SuppressWarnings("deprecation")
    private static void rowsChanged(AppWidgetManager manager, int widget, int list) {
        manager.notifyAppWidgetViewDataChanged(widget, list);
    }

    /** 3:05 for a length in milliseconds ("" when unknown). */
    static String length(long ms) {
        if (ms <= 0)
            return "";
        long sec = Math.round(ms / 1000.0);
        return (sec / 60) + ":" + (sec % 60 < 10 ? "0" : "") + (sec % 60);
    }

    private static final java.util.LinkedHashMap<String, Bitmap> thumbs = new java.util.LinkedHashMap<String, Bitmap>(16, 0.75f, true) {
        @Override
        protected boolean removeEldestEntry(java.util.Map.Entry<String, Bitmap> eldest) {
            return size() > 24;
        }
    };

    /** A small square cover with rounded corners (a widget's pictures travel through a size-limited call); null if none. */
    static synchronized Bitmap thumb(String path) {
        if (path == null || path.isEmpty())
            return null;
        Bitmap hit = thumbs.get(path);
        if (hit != null)
            return hit;
        try {
            android.graphics.BitmapFactory.Options bounds = new android.graphics.BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            android.graphics.BitmapFactory.decodeFile(path, bounds);
            if (bounds.outWidth <= 0)
                return null;
            int sample = 1;
            while (bounds.outWidth / (sample * 2) >= 128 && bounds.outHeight / (sample * 2) >= 128)
                sample *= 2;
            android.graphics.BitmapFactory.Options o = new android.graphics.BitmapFactory.Options();
            o.inSampleSize = sample;
            Bitmap bmp = android.graphics.BitmapFactory.decodeFile(path, o);
            if (bmp == null)
                return null;
            int side = Math.min(bmp.getWidth(), bmp.getHeight()); // the middle square of a wide cover
            Bitmap square = Bitmap.createBitmap(bmp, (bmp.getWidth() - side) / 2, (bmp.getHeight() - side) / 2, side, side);
            int size = 120;
            Bitmap out = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
            android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG | android.graphics.Paint.FILTER_BITMAP_FLAG);
            android.graphics.BitmapShader shader = new android.graphics.BitmapShader(square, android.graphics.Shader.TileMode.CLAMP, android.graphics.Shader.TileMode.CLAMP);
            android.graphics.Matrix m = new android.graphics.Matrix();
            m.postScale((float) size / side, (float) size / side);
            shader.setLocalMatrix(m);
            p.setShader(shader);
            new android.graphics.Canvas(out).drawRoundRect(new android.graphics.RectF(0, 0, size, size), 20, 20, p);
            thumbs.put(path, out);
            return out;
        } catch (RuntimeException | OutOfMemoryError e) {
            Log.w("Kaiku", "queue widget: cover " + path + ": " + e);
            return null;
        }
    }
}
