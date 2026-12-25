package org.kaiku;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

/**
 * Lets the app a song is shared with read that one file ("content://org.kaiku.share/<path>"). Nothing is
 * reachable that was not handed out: the provider is not exported, the receiving app only gets a one-time
 * read grant with the share intent, and only audio files and the pictures Kaiku drew to share are served.
 */
public final class ShareProvider extends ContentProvider {
    public static final String AUTHORITY = "org.kaiku.share";

    static boolean isAudio(String name) {
        String n = name.toLowerCase(Locale.ROOT);
        for (String ext : new String[] {".mp3", ".m4a", ".opus", ".ogg", ".oga", ".flac", ".wav", ".aac", ".wma", ".ape", ".wv", ".aiff", ".aif", ".mka", ".mp4"})
            if (n.endsWith(ext)) return true;
        return false;
    }

    /** In <cache>/share, where Platform::pictureFile() puts them. */
    private boolean isOurPicture(File f) {
        if (!f.getName().endsWith(".png") || getContext() == null) return false;
        try {
            File dir = new File(getContext().getCacheDir(), "share").getCanonicalFile();
            return dir.equals(f.getCanonicalFile().getParentFile());
        } catch (IOException e) {
            return false;
        }
    }

    static Uri uriFor(File file) {
        return new Uri.Builder().scheme("content").authority(AUTHORITY).appendPath(file.getAbsolutePath().substring(1)).build();
    }

    private File fileFor(Uri uri) throws FileNotFoundException {
        String path = uri.getPath(); // "/storage/emulated/0/Music/a.opus"
        if (path == null || path.length() < 2) throw new FileNotFoundException();
        File f = new File(path);
        if (!(isAudio(f.getName()) || isOurPicture(f)) || !f.isFile()) throw new FileNotFoundException(path);
        return f;
    }

    @Override public boolean onCreate() { return true; }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) throw new SecurityException("read only");
        return ParcelFileDescriptor.open(fileFor(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        File f;
        try { f = fileFor(uri); } catch (FileNotFoundException e) { return null; }
        String[] cols = projection != null ? projection : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor c = new MatrixCursor(cols);
        Object[] row = new Object[cols.length];
        for (int i = 0; i < cols.length; i++)
            row[i] = OpenableColumns.DISPLAY_NAME.equals(cols[i]) ? f.getName() : OpenableColumns.SIZE.equals(cols[i]) ? (Object) f.length() : null;
        c.addRow(row);
        return c;
    }

    @Override public String getType(Uri uri) {
        String n = uri.getLastPathSegment() == null ? "" : uri.getLastPathSegment().toLowerCase(Locale.ROOT);
        if (n.endsWith(".mp3")) return "audio/mpeg";
        if (n.endsWith(".m4a") || n.endsWith(".mp4")) return "audio/mp4";
        if (n.endsWith(".opus") || n.endsWith(".ogg") || n.endsWith(".oga")) return "audio/ogg";
        if (n.endsWith(".flac")) return "audio/flac";
        if (n.endsWith(".wav")) return "audio/wav";
        if (n.endsWith(".png")) return "image/png";
        return "audio/*";
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri uri, String selection, String[] selectionArgs) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) { throw new UnsupportedOperationException(); }
}
