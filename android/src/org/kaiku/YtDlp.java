package org.kaiku;

import android.content.Context;
import android.util.Log;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;

/**
 * Runs yt-dlp through the youtubedl-android library (io.github.junkfood02.youtubedl-android: "library" and
 * "ffmpeg"), which carries Python, yt-dlp and ffmpeg inside the APK.
 *
 * The library is reached by reflection, so Kaiku also builds (and the Downloads page says what is missing)
 * when its .aar files were not put into android/libs. Every call here may take a while: they run on worker
 * threads and report back through the three native methods (src/YtDlpAndroid.cpp).
 */
public final class YtDlp {
    private static final String TAG = "Kaiku";
    private static final String PKG = "com.yausername.youtubedl_android.";
    private static final String YTDL = PKG + "YoutubeDL";
    private static final String REQUEST = PKG + "YoutubeDLRequest";
    private static final String FFMPEG = "com.yausername.ffmpeg.FFmpeg";

    private static native void onLine(long id, String line);
    private static native void onDone(long id, int code, String error);
    private static native void onUpdated(boolean ok, String message);

    private static boolean initialised;
    private static String problem = "";

    private YtDlp() {}

    // --- what is there ------------------------------------------------------------------

    public static synchronized boolean present() {
        try {
            Class.forName(YTDL);
            Class.forName(REQUEST);
            return true;
        } catch (Throwable t) {
            problem = "the youtubedl-android library is not in this build (" + short_(t) + ")";
            return false;
        }
    }

    public static boolean ffmpegPresent() {
        try {
            Class.forName(FFMPEG);
            return true;
        } catch (Throwable t) {
            return false;
        }
    }

    /**
     * ffmpeg as a program: { its file, the folders with its libraries joined by ':' }, or null. The library unpacks
     * them somewhere in the app's own storage; where exactly is its business, so they are looked for. Takes seconds the
     * first time.
     */
    public static String[] ffmpegCommand(Context context) {
        if (!present() || !ffmpegPresent() || !init(context)) return null;
        java.io.File exe = new java.io.File(context.getApplicationInfo().nativeLibraryDir, "libffmpeg.so");
        if (!exe.exists()) {
            Log.w(TAG, "ytdlp: no libffmpeg.so to run");
            return null;
        }
        java.util.List<String> dirs = new java.util.ArrayList<>();
        findLibraries(context.getNoBackupFilesDir(), 0, dirs);
        findLibraries(context.getFilesDir(), 0, dirs);
        dirs.add(context.getApplicationInfo().nativeLibraryDir);
        StringBuilder path = new StringBuilder();
        for (String d : dirs) {
            if (path.length() > 0) path.append(':');
            path.append(d);
        }
        Log.i(TAG, "ytdlp: ffmpeg with " + path);
        return new String[] {exe.getAbsolutePath(), path.toString()};
    }

    // folders called usr/lib
    private static void findLibraries(java.io.File dir, int depth, java.util.List<String> out) {
        java.io.File[] entries = dir == null || depth > 6 ? null : dir.listFiles();
        if (entries == null) return;
        for (java.io.File f : entries) {
            if (!f.isDirectory()) continue;
            if (f.getName().equals("lib") && dir.getName().equals("usr")) out.add(f.getAbsolutePath());
            else findLibraries(f, depth + 1, out);
        }
    }

    public static synchronized String problem() {
        present(); // fills in `problem` when the library is missing
        return problem;
    }

    private static String short_(Throwable t) {
        Throwable c = t;
        while (c.getCause() != null && c.getCause() != c) c = c.getCause();
        String m = c.getMessage();
        return c.getClass().getSimpleName() + (m == null ? "" : ": " + m);
    }

    private static Throwable unwrap(Throwable t) {
        while (t instanceof InvocationTargetException && t.getCause() != null) t = t.getCause();
        return t;
    }

    // The library's object: Java style `YoutubeDL.getInstance()` or Kotlin's `INSTANCE`.
    private static Object instance(Class<?> c) throws Exception {
        try {
            return c.getMethod("getInstance").invoke(null);
        } catch (NoSuchMethodException e) {
            return c.getField("INSTANCE").get(null);
        }
    }

    // Unpacks Python, yt-dlp and ffmpeg on the first call (a few seconds, once per app version).
    private static synchronized boolean init(Context context) {
        if (initialised) return true;
        try {
            Class<?> ytdl = Class.forName(YTDL);
            ytdl.getMethod("init", Context.class).invoke(instance(ytdl), context.getApplicationContext());
        } catch (Throwable t) {
            problem = "yt-dlp could not start: " + short_(unwrap(t));
            Log.e(TAG, "ytdlp: init failed", unwrap(t));
            return false;
        }
        try {
            Class<?> ff = Class.forName(FFMPEG);
            ff.getMethod("init", Context.class).invoke(instance(ff), context.getApplicationContext());
        } catch (Throwable t) {
            // downloads still work without ffmpeg when the format needs no conversion
            Log.w(TAG, "ytdlp: ffmpeg did not start", unwrap(t));
        }
        initialised = true;
        problem = "";
        Log.i(TAG, "ytdlp: initialised");
        return true;
    }

    // --- running ------------------------------------------------------------------------

    private static String processId(long id) {
        return "kaiku-" + id;
    }

    private static Object unit() {
        try {
            return Class.forName("kotlin.Unit").getField("INSTANCE").get(null);
        } catch (Throwable t) {
            return null;
        }
    }

    /** `args` is what a desktop run would get: options (some with a value), then "--" and the link. */
    public static void run(final Context context, final long id, final String[] args) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                runNow(context, id, args);
            }
        }, "kaiku-ytdlp-" + id).start();
    }

    private static void runNow(Context context, long id, String[] args) {
        try {
            if (!present() || !init(context)) {
                onDone(id, 1, problem);
                return;
            }
            String url = args.length > 0 ? args[args.length - 1] : "";
            Class<?> ytdl = Class.forName(YTDL);
            Class<?> requestClass = Class.forName(REQUEST);
            Object request = requestClass.getConstructor(String.class).newInstance(url);
            Method addFlag = requestClass.getMethod("addOption", String.class);
            Method addOption = requestClass.getMethod("addOption", String.class, String.class);
            for (int i = 0; i < args.length - 1; i++) {
                String a = args[i];
                if (a.equals("--") || !a.startsWith("-")) continue;
                boolean hasValue = i + 1 < args.length - 1 && !args[i + 1].equals("--")
                        && !args[i + 1].startsWith("-");
                if (hasValue) {
                    addOption.invoke(request, a, args[i + 1]);
                    i++;
                } else {
                    addFlag.invoke(request, a);
                }
            }

            // execute(request, processId, callback), or the shorter forms of older versions
            Method execute = null;
            for (Method m : ytdl.getMethods()) {
                if (!m.getName().equals("execute")) continue;
                Class<?>[] p = m.getParameterTypes();
                if (p.length == 0 || p[0] != requestClass || p.length > 3) continue;
                if (p.length == 3 && p[1] != String.class) continue;
                if (execute == null || p.length > execute.getParameterTypes().length) execute = m;
            }
            if (execute == null) {
                onDone(id, 1, "this version of the youtubedl-android library has no execute()");
                return;
            }
            Class<?>[] pt = execute.getParameterTypes();
            final long jobId = id;
            Object[] call = new Object[pt.length];
            call[0] = request;
            if (pt.length == 3) call[1] = processId(id);
            if (pt.length >= 2) {
                Class<?> callbackType = pt[pt.length - 1];
                if (callbackType.isInterface()) {
                    call[pt.length - 1] = Proxy.newProxyInstance(callbackType.getClassLoader(),
                            new Class<?>[] {callbackType}, new InvocationHandler() {
                                @Override
                                public Object invoke(Object proxy, Method m, Object[] a) {
                                    if (m.getDeclaringClass() == Object.class) {
                                        if (m.getName().equals("equals")) return proxy == a[0];
                                        if (m.getName().equals("hashCode")) return System.identityHashCode(proxy);
                                        return "KaikuProgress";
                                    }
                                    if (a != null) {
                                        for (Object o : a) {
                                            if (o instanceof String) onLine(jobId, (String) o);
                                        }
                                    }
                                    return m.getReturnType() == void.class ? null : unit();
                                }
                            });
                }
            }
            Object response = execute.invoke(instance(ytdl), call);
            // the whole output once more: it has the "Destination:" lines whatever the progress callback reports
            try {
                Object out = response.getClass().getMethod("getOut").invoke(response);
                if (out instanceof String) onLine(id, (String) out);
            } catch (Throwable ignored) {
            }
            onDone(id, 0, "");
        } catch (Throwable t0) {
            Throwable t = unwrap(t0);
            Log.w(TAG, "ytdlp: download failed", t);
            String message = t.getMessage() == null ? t.toString() : t.getMessage();
            // yt-dlp's own words ("ERROR: ...") are in the message of the library's exception
            String error = "";
            for (String line : message.split("[\\r\\n]+")) {
                if (line.startsWith("ERROR:")) error = line;
            }
            if (error.isEmpty()) error = message.trim();
            onDone(id, 1, error);
        }
    }

    public static void cancel(long id) {
        try {
            Class<?> ytdl = Class.forName(YTDL);
            ytdl.getMethod("destroyProcessById", String.class).invoke(instance(ytdl), processId(id));
        } catch (Throwable t) {
            Log.w(TAG, "ytdlp: could not stop the download", unwrap(t));
        }
    }

    // --- updating -----------------------------------------------------------------------

    /** Fetches the newest yt-dlp release and uses it from now on (sites change, old copies stop working). */
    public static void update(final Context context) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    if (!present() || !init(context)) {
                        onUpdated(false, problem);
                        return;
                    }
                    Class<?> ytdl = Class.forName(YTDL);
                    Method update = null;
                    for (Method m : ytdl.getMethods()) {
                        if (m.getName().equals("updateYoutubeDL") && m.getParameterTypes().length >= 1
                                && (update == null || m.getParameterTypes().length > update.getParameterTypes().length))
                            update = m;
                    }
                    if (update == null) {
                        onUpdated(false, "this version of the library cannot update yt-dlp");
                        return;
                    }
                    Class<?>[] pt = update.getParameterTypes();
                    Object[] call = new Object[pt.length];
                    call[0] = context.getApplicationContext();
                    if (pt.length >= 2) call[1] = stableChannel(pt[1]);
                    Object status = update.invoke(instance(ytdl), call);
                    String text = String.valueOf(status);
                    boolean already = text.contains("ALREADY") || text.toLowerCase().contains("already");
                    onUpdated(true, already ? "yt-dlp is already the newest release" : "yt-dlp updated");
                } catch (Throwable t0) {
                    Throwable t = unwrap(t0);
                    Log.w(TAG, "ytdlp: update failed", t);
                    onUpdated(false, short_(t));
                }
            }
        }, "kaiku-ytdlp-update").start();
    }

    private static Object stableChannel(Class<?> type) throws Exception {
        if (type.isEnum()) {
            for (Object c : type.getEnumConstants()) if (c.toString().equals("STABLE")) return c;
            return type.getEnumConstants()[0];
        }
        try {
            return type.getField("STABLE").get(null);
        } catch (Throwable ignored) {
        }
        for (Class<?> inner : type.getClasses()) {
            if (inner.getSimpleName().equals("STABLE")) return inner.getField("INSTANCE").get(null);
        }
        Class<?> inner = Class.forName(type.getName() + "$STABLE");
        return inner.getField("INSTANCE").get(null);
    }
}
