package org.kaiku;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

/**
 * "Open with Kaiku": copies the song another app handed over (a content:// link) into Kaiku's cache, where the tag
 * reader and the player can open it as a plain file. Called from C++ (ExternalOpen). Everything is logged
 * under the tag "Kaiku", so `adb logcat -s Kaiku` shows what happened.
 */
public final class OpenWith {
    private OpenWith() {}

    private static final String[] AUDIO = {"mp3", "m4a", "opus", "ogg", "oga", "flac", "wav", "aac", "wma", "ape", "wv", "aiff", "aif", "mka", "mp4"};

    private static boolean isAudio(String ext) {
        for (String a : AUDIO) if (a.equals(ext)) return true;
        return false;
    }

    private static String extensionOf(String name) {
        int dot = name.lastIndexOf('.');
        return dot < 0 ? "" : name.substring(dot + 1).toLowerCase(Locale.ROOT);
    }

    private static String extensionForMime(String mime) {
        if (mime == null) return "";
        mime = mime.toLowerCase(Locale.ROOT);
        if (mime.contains("mpeg") || mime.contains("mp3")) return "mp3";
        if (mime.contains("mp4") || mime.contains("m4a") || mime.contains("aac")) return "m4a";
        if (mime.contains("opus")) return "opus";
        if (mime.contains("ogg")) return "ogg";
        if (mime.contains("flac")) return "flac";
        if (mime.contains("wav")) return "wav";
        if (mime.contains("x-ms-wma")) return "wma";
        return "";
    }

    /** The path of the copy, or "" when it could not be made. `kindUnknown` songs get the extension "bin": C++ looks at the sound. */
    public static String copy(Context context, String link, String dir) {
        try {
            Uri uri = Uri.parse(link);
            ContentResolver cr = context.getContentResolver();
            String name = null;
            Cursor c = null;
            try {
                c = cr.query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null);
                if (c != null && c.moveToFirst()) name = c.getString(0);
            } catch (Exception e) {
                Log.i("Kaiku", "open with: no name from " + link + ": " + e);
            } finally {
                if (c != null) c.close();
            }
            String mime = null;
            try { mime = cr.getType(uri); } catch (Exception e) { /* none */ }
            if (name == null || name.isEmpty()) {
                name = uri.getLastPathSegment();
                if (name == null) name = "song";
                int slash = Math.max(name.lastIndexOf('/'), name.lastIndexOf(':'));
                if (slash >= 0) name = name.substring(slash + 1);
            }
            name = name.replace('/', '_');
            String ext = extensionOf(name);
            String base = name;
            if (isAudio(ext)) {
                base = name.substring(0, name.length() - ext.length() - 1);
            } else {
                ext = extensionForMime(mime);
                if (ext.isEmpty()) ext = "bin";
            }
            if (base.isEmpty()) base = "song";
            if (base.length() > 120) base = base.substring(0, 120);

            File folder = new File(dir, Integer.toHexString(link.hashCode()));
            folder.mkdirs();
            File out = new File(folder, base + "." + ext);
            InputStream in = cr.openInputStream(uri);
            if (in == null) {
                Log.w("Kaiku", "open with: cannot open " + link);
                return "";
            }
            long total = 0;
            try {
                OutputStream o = new FileOutputStream(out);
                try {
                    byte[] buf = new byte[1 << 16];
                    int n;
                    while ((n = in.read(buf)) > 0) { o.write(buf, 0, n); total += n; }
                } finally { o.close(); }
            } finally { in.close(); }
            Log.i("Kaiku", "open with: " + link + " (" + mime + ") -> " + out + ", " + total + " bytes");
            return total > 0 ? out.getAbsolutePath() : "";
        } catch (Exception e) {
            Log.w("Kaiku", "open with: copying " + link + " failed: " + e);
            return "";
        }
    }
}
