package org.kaiku;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.util.Log;

import java.io.File;
import java.util.ArrayList;

/** The system's share sheet for songs (called from C++, Platform::shareFiles). */
public final class Share {
    private Share() {}

    /** A new picture in the Pictures folder: the gallery shows it once it is told. */
    public static void announce(Context context, String path) {
        MediaScannerConnection.scanFile(context.getApplicationContext(), new String[] {path}, new String[] {"image/png"}, null);
    }

    public static void send(final Activity activity, final String[] paths) {
        activity.runOnUiThread(new Runnable() {
            @Override public void run() {
                try {
                    ArrayList<Uri> uris = new ArrayList<>();
                    for (String p : paths) {
                        File f = new File(p);
                        if (f.isFile()) uris.add(ShareProvider.uriFor(f));
                    }
                    if (uris.isEmpty()) return;
                    Intent send = new Intent(uris.size() == 1 ? Intent.ACTION_SEND : Intent.ACTION_SEND_MULTIPLE);
                    send.setType(paths[0].endsWith(".png") ? "image/png" : "audio/*");
                    if (uris.size() == 1) send.putExtra(Intent.EXTRA_STREAM, uris.get(0));
                    else send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
                    ClipData clip = ClipData.newRawUri("", uris.get(0));
                    for (int i = 1; i < uris.size(); i++) clip.addItem(new ClipData.Item(uris.get(i)));
                    send.setClipData(clip); // what makes the read grant cover every song, not just the first
                    send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    activity.startActivity(Intent.createChooser(send, null));
                } catch (Exception e) {
                    Log.w("Kaiku", "share failed: " + e);
                }
            }
        });
    }
}
