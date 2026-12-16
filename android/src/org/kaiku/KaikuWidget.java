package org.kaiku;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.appwidget.AppWidgetProvider;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.Bundle;
import android.util.Log;
import android.view.View;
import android.widget.RemoteViews;

/**
 * The home-screen widget: what is playing, and previous / play-pause / next. The state comes from MediaBridge (the
 * same as the notification); the buttons go back through MediaBridge.sendAction, like the notification's.
 * If Kaiku is not running (nothing is playing), a tap on a button starts it instead.
 */
public final class KaikuWidget extends AppWidgetProvider {
    private static final String ACTION = "org.kaiku.widget.BUTTON";
    private static final String EXTRA = "button";

    private static String shownKey = "";
    private static String coverPath = "";
    private static Bitmap cover;

    @Override
    public void onUpdate(Context context, AppWidgetManager manager, int[] ids) {
        show(context, true);
    }

    @Override
    public void onAppWidgetOptionsChanged(Context context, AppWidgetManager manager, int id, Bundle options) {
        show(context, true); // resized: the backdrop is drawn for the widget's size
    }

    @Override
    public void onEnabled(Context context) {
        show(context, true);
    }

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent != null && ACTION.equals(intent.getAction())) {
            int button = intent.getIntExtra(EXTRA, -1);
            if (MediaBridge.currentState() == null) {
                launch(context); // nothing is running that could obey the button
            } else if (button >= 0) {
                MediaBridge.sendAction(button, 0);
            }
            return;
        }
        super.onReceive(context, intent);
    }

    private static void launch(Context context) {
        Intent i = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        if (i != null) {
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            context.startActivity(i);
        }
    }

    /** A resource of the app by name (the generated R class lives in a package this code does not know). */
    private static int res(Context context, String type, String name) {
        return context.getResources().getIdentifier(name, type, context.getPackageName());
    }

    private static PendingIntent button(Context context, int code, int action) {
        Intent i = new Intent(context, KaikuWidget.class).setAction(ACTION).putExtra(EXTRA, action);
        return PendingIntent.getBroadcast(context, code, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    /** Called by MediaBridge whenever what is playing changes; does nothing when there is no widget or nothing new. */
    static void refresh(Context context) {
        show(context, false);
    }

    private static synchronized void show(Context context, boolean force) {
        try {
            MediaBridge.State s = MediaBridge.currentState();
            String lyric = s == null ? "" : MediaBridge.currentLyric();
            String key = s == null ? "" : s.title + "\n" + s.artist + "\n" + s.cover + "\n" + s.playing;
            if (!force && key.equals(shownKey)) {
                // (this is asked for at every change of the position: cheap to refuse)
                if (!lyric.equals(shownLyric) && s != null)
                    changeLyric(context, lyric);
                return;
            }
            AppWidgetManager manager = AppWidgetManager.getInstance(context);
            ComponentName me = new ComponentName(context, KaikuWidget.class);
            int[] ids = manager.getAppWidgetIds(me);
            if (ids == null || ids.length == 0)
                return;
            shownKey = key;
            shownLyric = lyric;
            frontIsA = true;
            float density = context.getResources().getDisplayMetrics().density;
            Bitmap small = s == null ? null : coverFor(s.cover);
            Intent open = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
            PendingIntent openPending = open == null ? null
                    : PendingIntent.getActivity(context, 4, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

            for (int id : ids) {
                RemoteViews v = new RemoteViews(context.getPackageName(), res(context, "layout", "kaiku_widget"));
                if (s == null) {
                    v.setTextViewText(res(context, "id", "widget_title"), "Nothing playing");
                    v.setTextViewText(res(context, "id", "widget_artist"), "Tap to open Kaiku");
                    v.setViewVisibility(res(context, "id", "widget_lyrics"), View.GONE);
                    v.setImageViewResource(res(context, "id", "widget_cover"), res(context, "mipmap", "ic_launcher"));
                    v.setImageViewBitmap(res(context, "id", "widget_backdrop"), null);
                    v.setImageViewResource(res(context, "id", "widget_play"), res(context, "drawable", "ic_play"));
                } else {
                    v.setTextViewText(res(context, "id", "widget_title"), s.title.isEmpty() ? "Kaiku" : s.title);
                    v.setTextViewText(res(context, "id", "widget_artist"), s.artist);
                    v.setTextViewText(res(context, "id", "widget_lyrics_a"), lyric);
                    v.setDisplayedChild(res(context, "id", "widget_lyrics"), 0);
                    v.setViewVisibility(res(context, "id", "widget_lyrics"), lyric.isEmpty() ? View.GONE : View.VISIBLE);
                    if (small != null) {
                        v.setImageViewBitmap(res(context, "id", "widget_cover"), roundedSquare(small, 320, 44));
                        Bundle o = manager.getAppWidgetOptions(id);
                        int wdp = Math.max(o.getInt(AppWidgetManager.OPTION_APPWIDGET_MIN_WIDTH, 250), o.getInt(AppWidgetManager.OPTION_APPWIDGET_MAX_WIDTH, 250));
                        int hdp = Math.max(o.getInt(AppWidgetManager.OPTION_APPWIDGET_MIN_HEIGHT, 110), o.getInt(AppWidgetManager.OPTION_APPWIDGET_MAX_HEIGHT, 110));
                        v.setImageViewBitmap(res(context, "id", "widget_backdrop"), backdrop(small, wdp, hdp, density));
                    } else {
                        v.setImageViewResource(res(context, "id", "widget_cover"), res(context, "mipmap", "ic_launcher"));
                        v.setImageViewBitmap(res(context, "id", "widget_backdrop"), null);
                    }
                    v.setImageViewResource(res(context, "id", "widget_play"), res(context, "drawable", s.playing ? "ic_pause" : "ic_play"));
                }
                v.setOnClickPendingIntent(res(context, "id", "widget_prev"), button(context, 1, MediaBridge.PREVIOUS));
                v.setOnClickPendingIntent(res(context, "id", "widget_play"), button(context, 2, MediaBridge.TOGGLE));
                v.setOnClickPendingIntent(res(context, "id", "widget_next"), button(context, 3, MediaBridge.NEXT));
                if (openPending != null)
                    v.setOnClickPendingIntent(res(context, "id", "widget_root"), openPending); // anywhere but the buttons
                manager.updateAppWidget(id, v);
            }
        } catch (RuntimeException e) {
            Log.w("Kaiku", "widget: " + e);
        }
    }

    private static String shownLyric = "";
    private static boolean frontIsA = true;

    /**
     * Only the line changed: change just that, in a partial update. The new line goes into the text that is not
     * shown and the flipper fades over to it, which a whole new update (it builds the widget anew) cannot do.
     */
    private static void changeLyric(Context context, String lyric) {
        try {
            AppWidgetManager manager = AppWidgetManager.getInstance(context);
            int[] ids = manager.getAppWidgetIds(new ComponentName(context, KaikuWidget.class));
            if (ids == null || ids.length == 0)
                return;
            RemoteViews v = new RemoteViews(context.getPackageName(), res(context, "layout", "kaiku_widget"));
            int flipper = res(context, "id", "widget_lyrics");
            int a = res(context, "id", "widget_lyrics_a"), b = res(context, "id", "widget_lyrics_b");
            if (lyric.isEmpty()) {
                v.setViewVisibility(flipper, View.GONE);
            } else if (shownLyric.isEmpty()) {
                v.setTextViewText(frontIsA ? a : b, lyric); // from nothing: no fade, just there
                v.setViewVisibility(flipper, View.VISIBLE);
            } else {
                // (an explicit child, not showNext: some launchers ignore showNext in a partial update, and then
                // the new line was written to the hidden text and never shown)
                v.setTextViewText(frontIsA ? b : a, lyric);
                v.setDisplayedChild(flipper, frontIsA ? 1 : 0);
                frontIsA = !frontIsA;
            }
            shownLyric = lyric;
            manager.partiallyUpdateAppWidget(ids, v);
        } catch (RuntimeException e) {
            Log.w("Kaiku", "widget: lyric " + e);
            shownKey = ""; // the next change builds it all again
        }
    }

    private static Bitmap blurredFor;
    private static Bitmap blurredSmall;

    /**
     * The widget's background: the cover blurred and darkened, as wide and high as the widget (so nothing is
     * stretched) and with the widget's rounded corners, which a widget cannot clip by itself.
     */
    private static Bitmap backdrop(Bitmap cover, int wdp, int hdp, float density) {
        int w = Math.round(wdp * density), h = Math.round(hdp * density);
        float scale = Math.min(1f, 640f / Math.max(w, h)); // a widget's picture travels through a size-limited call
        w = Math.max(32, Math.round(w * scale));
        h = Math.max(32, Math.round(h * scale));
        if (blurredFor != cover) {
            // 40 pixels, blurred, then drawn large and smooth: soft like the full-screen player's backdrop
            Bitmap tiny = Bitmap.createScaledBitmap(cover, 40, 40, true);
            blurredSmall = boxBlur(tiny, 3, 3);
            blurredFor = cover;
        }
        Bitmap out = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(out);
        float radius = 22f * density * scale;
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        BitmapShader shader = new BitmapShader(blurredSmall, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        float fill = Math.max((float) w / blurredSmall.getWidth(), (float) h / blurredSmall.getHeight()); // centre-crop
        Matrix m = new Matrix();
        m.postScale(fill, fill);
        m.postTranslate((w - blurredSmall.getWidth() * fill) / 2f, (h - blurredSmall.getHeight() * fill) / 2f);
        shader.setLocalMatrix(m);
        p.setShader(shader);
        c.drawRoundRect(new RectF(0, 0, w, h), radius, radius, p);
        Paint scrim = new Paint(Paint.ANTI_ALIAS_FLAG);
        scrim.setColor(Color.argb(120, 10, 10, 18)); // dark enough for the text, light enough to keep the colours
        c.drawRoundRect(new RectF(0, 0, w, h), radius, radius, scrim);
        return out;
    }

    private static Bitmap boxBlur(Bitmap src, int radius, int passes) {
        int w = src.getWidth(), h = src.getHeight();
        int[] a = new int[w * h], b = new int[w * h];
        src.getPixels(a, 0, w, 0, 0, w, h);
        for (int pass = 0; pass < passes; pass++) {
            for (int y = 0; y < h; y++)          // across
                for (int x = 0; x < w; x++)
                    b[y * w + x] = average(a, w, h, x, y, radius, true);
            for (int y = 0; y < h; y++)          // down
                for (int x = 0; x < w; x++)
                    a[y * w + x] = average(b, w, h, x, y, radius, false);
        }
        Bitmap out = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        out.setPixels(a, 0, w, 0, 0, w, h);
        return out;
    }

    private static int average(int[] px, int w, int h, int x, int y, int r, boolean horizontal) {
        int sr = 0, sg = 0, sb = 0, n = 0;
        for (int d = -r; d <= r; d++) {
            int xx = horizontal ? Math.min(w - 1, Math.max(0, x + d)) : x;
            int yy = horizontal ? y : Math.min(h - 1, Math.max(0, y + d));
            int c = px[yy * w + xx];
            sr += (c >> 16) & 255; sg += (c >> 8) & 255; sb += c & 255; n++;
        }
        return 0xFF000000 | ((sr / n) << 16) | ((sg / n) << 8) | (sb / n);
    }

    /** The cover with rounded corners (a widget cannot round a picture itself). */
    private static Bitmap roundedSquare(Bitmap cover, int size, int radius) {
        Bitmap out = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        BitmapShader shader = new BitmapShader(cover, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        Matrix m = new Matrix();
        m.postScale((float) size / cover.getWidth(), (float) size / cover.getHeight());
        shader.setLocalMatrix(m);
        p.setShader(shader);
        new Canvas(out).drawRoundRect(new RectF(0, 0, size, size), radius, radius, p);
        return out;
    }

    /** The cover as a small square (a widget's picture travels through a size-limited call). */
    private static Bitmap coverFor(String path) {
        if (path == null || path.isEmpty())
            return null;
        if (path.equals(coverPath))
            return cover;
        coverPath = path;
        cover = null;
        try {
            BitmapFactory.Options bounds = new BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            BitmapFactory.decodeFile(path, bounds);
            if (bounds.outWidth <= 0)
                return null;
            int sample = 1;
            while (bounds.outWidth / (sample * 2) >= 320 && bounds.outHeight / (sample * 2) >= 320)
                sample *= 2;
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inSampleSize = sample;
            Bitmap bmp = BitmapFactory.decodeFile(path, o);
            if (bmp == null)
                return null;
            int side = Math.min(bmp.getWidth(), bmp.getHeight()); // wide covers: the middle square
            Bitmap square = Bitmap.createBitmap(bmp, (bmp.getWidth() - side) / 2, (bmp.getHeight() - side) / 2, side, side);
            cover = side > 320 ? Bitmap.createScaledBitmap(square, 320, 320, true) : square;
        } catch (RuntimeException | OutOfMemoryError e) {
            Log.w("Kaiku", "widget: cover " + path + ": " + e);
        }
        return cover;
    }
}
