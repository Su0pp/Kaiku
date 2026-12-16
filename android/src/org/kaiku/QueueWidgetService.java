package org.kaiku;

import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.widget.RemoteViews;
import android.widget.RemoteViewsService;

/** The rows of the queue widget's scrolling list: the songs that come next (MediaBridge.currentQueue()). */
public final class QueueWidgetService extends RemoteViewsService {
    @Override
    public RemoteViewsFactory onGetViewFactory(Intent intent) {
        return new Factory(getApplicationContext());
    }

    private static final class Factory implements RemoteViewsFactory {
        private final Context context;
        private String[] rows = new String[0];

        Factory(Context context) {
            this.context = context;
        }

        private int res(String type, String name) {
            return context.getResources().getIdentifier(name, type, context.getPackageName());
        }

        @Override
        public void onCreate() {
        }

        @Override
        public void onDataSetChanged() {
            String queue = MediaBridge.currentState() == null ? "" : MediaBridge.currentQueue();
            rows = queue.isEmpty() ? new String[0] : queue.split("\n");
        }

        @Override
        public void onDestroy() {
            rows = new String[0];
        }

        @Override
        public int getCount() {
            return rows.length;
        }

        @Override
        public RemoteViews getViewAt(int position) {
            RemoteViews v = new RemoteViews(context.getPackageName(), res("layout", "kaiku_queue_item"));
            if (position < 0 || position >= rows.length)
                return v;
            String[] p = rows[position].split("\t", -1); // title, artist, cover file, duration ms
            v.setTextViewText(res("id", "qw_t"), p[0]);
            v.setTextViewText(res("id", "qw_a"), p.length > 1 ? p[1] : "");
            long ms = 0;
            try {
                ms = p.length > 3 ? Long.parseLong(p[3]) : 0;
            } catch (NumberFormatException e) {
                // no length
            }
            v.setTextViewText(res("id", "qw_d"), QueueWidget.length(ms));
            Bitmap c = p.length > 2 ? QueueWidget.thumb(p[2]) : null;
            if (c != null)
                v.setImageViewBitmap(res("id", "qw_thumb"), c);
            else
                v.setImageViewResource(res("id", "qw_thumb"), res("mipmap", "ic_launcher"));
            // tapping the row plays it: the template is on the list (QueueWidget), the row says which one
            Intent fill = new Intent().putExtra(QueueWidget.EXTRA_ROW, position);
            v.setOnClickFillInIntent(res("id", "qw_item"), fill);
            return v;
        }

        @Override
        public RemoteViews getLoadingView() {
            return null;
        }

        @Override
        public int getViewTypeCount() {
            return 1;
        }

        @Override
        public long getItemId(int position) {
            return position;
        }

        @Override
        public boolean hasStableIds() {
            return false;
        }
    }
}
