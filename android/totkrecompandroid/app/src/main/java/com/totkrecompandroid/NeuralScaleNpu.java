package com.totkrecompandroid;

import android.content.Context;
import android.os.Environment;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

// Ported from our Eden fork's NeuralScaleNpu.kt (itself from our Winlator Odin fork); GPL-3.0-or-later, see NOTICE.md. The scripts
// are adapted from gamenative-drm (GPL-3.0), the kernel module from Nexagon-sm8750 (GPL-2.0).

/**
 * Switches the Hexagon NPU (CDSP) on for Video > Upscaler "NPU 2x (Odin)". AYN ships the CDSP disabled in the
 * devicetree; assets/neuralscale_npu/npu-enable.sh loads a small kernel module through PServer that enables it (only on
 * the exact kernel and chip it was built for, and only with the pinned sha256 inside the script), and npu-disable.sh
 * stops it and unloads the module again when the app ends. Anything going wrong means the renderer keeps Snapdragon
 * GSR 1. A reboot undoes all of it.
 *
 * QNN runtime files (Qualcomm's, never bundled): libQnn*.so from /sdcard/WinlatorOdin/qnn/ and its adsp/ subfolder are
 * copied to app storage (dlopen needs internal storage).
 *
 * The model: the bundled one, or a newer quicksrnet_small_2x.wpack put in /sdcard/TOTKDroid/npu_sr/ (copied in at
 * each start, in place of the bundled one, which would otherwise overwrite it).
 *
 * Only asked for (request) when the upscaler is NPU 2x; nothing else here runs but stopLeftover's marker check.
 */
public final class NeuralScaleNpu {
    private static final String TAG = "NeuralScaleNpu";
    private static final String ASSETS_DIR = "neuralscale_npu";
    private static final String ENABLE_SCRIPT = "npu-enable.sh";
    private static final String DISABLE_SCRIPT = "npu-disable.sh";
    private static final String WPACK_ASSET = "npu_sr/quicksrnet_small_2x.wpack";
    private static final String WPACK_NAME = "quicksrnet_small_2x.wpack";
    // Exists from just before the enable script runs until a disable reported "off": a crash in between leaves it, and
    // the next app start switches the NPU off
    private static final String SESSION_MARKER = "npu_session";

    private static final File QNN_IMPORT_DIR = new File(Environment.getExternalStorageDirectory(), "WinlatorOdin/qnn");
    private static final File WPACK_IMPORT = new File(Environment.getExternalStorageDirectory(), "TOTKDroid/npu_sr/" + WPACK_NAME);
    private static final String WPACK_CUSTOM_NAME = "custom.wpack";
    private static final String[] QNN_REQUIRED = {"libQnnHtp.so", "libQnnSystem.so", "libQnnHtpPrepare.so", "libQnnHtpV79Stub.so"};
    private static final String QNN_SKEL = "libQnnHtpV79Skel.so";

    // One at a time: a leftover disable at app start must finish before the next enable
    private static final ExecutorService EXECUTOR = Executors.newSingleThreadExecutor(r -> {
        Thread thread = new Thread(r, TAG);
        thread.setDaemon(true);
        return thread;
    });

    private static volatile boolean on;
    private static final AtomicBoolean requested = new AtomicBoolean();

    private NeuralScaleNpu() {}

    private static File npuRoot(Context context) {
        return new File(context.getFilesDir(), "npu_sr");
    }

    /** Once per process, on its own daemon thread: start(), then hands the paths to the native side. Returns at once. */
    public static void request(Context context) {
        if (!requested.compareAndSet(false, true)) return;
        Context appContext = context.getApplicationContext();
        Log.i(TAG, "NPU 2x asked for, switching the NPU on");
        Thread thread = new Thread(() -> {
            try {
                String[] paths = start(appContext);
                if (paths != null) TOTKRecompAndroidActivity.nativeNpuPaths(paths[0], paths[1]);
            }
            catch (Throwable e) {
                Log.e(TAG, "NPU request failed, the renderer keeps GSR 1", e);
            }
        }, TAG + "-start");
        thread.setDaemon(true);
        thread.start();
    }

    /**
     * Imports the QNN files and the model into app storage and switches the NPU on. Blocks up to about 20 seconds.
     * Never throws; returns {qnnDir, wpackPath}, or null on any failure (GSR 1 is kept).
     */
    private static String[] start(Context context) {
        try {
            if (!PServer.isAvailable()) {
                Log.w(TAG, "No PServer (not an AYN device), NPU 2x keeps GSR 1");
                return null;
            }
            File root = npuRoot(context);
            File qnnDir = new File(root, "qnn");
            if (!importQnn(qnnDir)) {
                Log.w(TAG, "No QNN files; put Qualcomm's libQnn*.so in " + QNN_IMPORT_DIR.getPath() + " (" + QNN_SKEL
                        + " in its adsp folder). NPU 2x keeps GSR 1");
                return null;
            }
            File wpack = new File(root, WPACK_NAME);
            File custom = new File(root, WPACK_CUSTOM_NAME);
            if (WPACK_IMPORT.isFile() && copyFile(WPACK_IMPORT, custom)) {
                wpack = custom;
                Log.i(TAG, "Model: " + WPACK_IMPORT.getPath() + " (" + custom.length() + " bytes)");
            }
            else copyAsset(context, WPACK_ASSET, wpack);
            // Mark 3 and Mark 4 (Settings > Video > NPU model): next to it, the renderer picks one by name
            for (String mark : new String[]{"mark3.wpack", "mark4.wpack"}) copyAsset(context, "npu_sr/" + mark, new File(root, mark));
            File scriptDir = new File(root, "scripts");
            String[] names = context.getAssets().list(ASSETS_DIR);
            if (names != null) for (String name : names) copyAsset(context, ASSETS_DIR + "/" + name, new File(scriptDir, name));
            if (!switchOn(context, new File(scriptDir, ENABLE_SCRIPT))) return null;
            return new String[]{qnnDir.getAbsolutePath(), wpack.getAbsolutePath()};
        }
        catch (Throwable e) {
            Log.e(TAG, "NPU start failed, NPU 2x keeps GSR 1", e);
            return null;
        }
    }

    /** At app end: switches the NPU off if this or an earlier session switched it on. Never throws. */
    public static void stop(Context context) {
        try {
            Context appContext = context.getApplicationContext();
            File marker = new File(appContext.getFilesDir(), SESSION_MARKER);
            on = false;
            if (!marker.isFile()) return;
            EXECUTOR.submit(() -> disable(appContext, marker)).get(15, TimeUnit.SECONDS);
        }
        catch (Throwable e) {
            Log.w(TAG, "NPU switch-off did not finish in time, the next app start retries", e);
        }
    }

    /**
     * At app end, from the UI thread: stop() on a thread of its own, so a slow script (or an enable still running ahead
     * of it) can't freeze the UI. If the process dies first, the marker stays and the next start switches off.
     */
    public static void stopInBackground(Context context) {
        Context appContext = context.getApplicationContext();
        new Thread(() -> stop(appContext), TAG + "-stop").start();
    }

    /** At app start: only checks for the marker (no PServer call without it), then switches off in the background. */
    public static void stopLeftover(Context context) {
        try {
            Context appContext = context.getApplicationContext();
            File marker = new File(appContext.getFilesDir(), SESSION_MARKER);
            if (!marker.isFile() || on) return;
            EXECUTOR.execute(() -> {
                Log.i(TAG, "An earlier session left the NPU on, switching it off");
                disable(appContext, marker);
            });
        }
        catch (Throwable e) {
            Log.w(TAG, "stopLeftover failed", e);
        }
    }

    private static boolean switchOn(Context context, File script) {
        if (on) return true;
        try {
            File marker = new File(context.getFilesDir(), SESSION_MARKER);
            if (!marker.isFile() && !marker.createNewFile()) {
                Log.w(TAG, "Could not write " + marker.getPath());
                return false;
            }
            String result = EXECUTOR.submit(() -> runScript(script)).get(20, TimeUnit.SECONDS);
            Log.i(TAG, result);
            if (result.startsWith("NPU skip ")) {
                marker.delete(); // the script changed nothing (wrong kernel or chip)
                return false;
            }
            if (!result.startsWith("NPU ok ")) {
                // A fail can come after insmod or start. Nothing uses the NPU yet, so switching off is safe.
                stop(context);
                return false;
            }
            on = true;
            return true;
        }
        catch (Throwable e) {
            Log.e(TAG, "NPU switch-on failed", e);
            stop(context);
            return false;
        }
    }

    private static void disable(Context context, File marker) {
        if (!marker.isFile()) return; // already done by an earlier task
        File script = new File(new File(npuRoot(context), "scripts"), DISABLE_SCRIPT);
        if (!script.isFile()) {
            Log.w(TAG, script.getPath() + " is missing, cannot switch the NPU off (a reboot does)");
            return;
        }
        try {
            String result = runScript(script);
            Log.i(TAG, result);
            if (result.startsWith("NPU off ")) marker.delete();
        }
        catch (Exception e) {
            Log.w(TAG, "NPU switch-off failed", e);
        }
    }

    // The command is fixed text plus a path inside the app's own files dir that we built
    private static String runScript(File script) throws IOException {
        String path = script.getAbsolutePath();
        if (path.contains("'")) throw new IOException("Unexpected script path " + path);
        String out = PServer.run("sh '" + path + "'");
        // The scripts print one "NPU ..." line; keep only that
        for (String line : out.split("\n")) if (line.startsWith("NPU ")) return line.trim();
        return "no result (" + out + ")";
    }

    /** Copies libQnn*.so from the import folder when new or changed. True when the app copy is complete. */
    private static boolean importQnn(File qnnDir) {
        if (QNN_IMPORT_DIR.isDirectory()) {
            importFolder(QNN_IMPORT_DIR, qnnDir);
            importFolder(new File(QNN_IMPORT_DIR, "adsp"), new File(qnnDir, "adsp"));
        }
        for (String name : QNN_REQUIRED) if (!new File(qnnDir, name).isFile()) return false;
        return new File(new File(qnnDir, "adsp"), QNN_SKEL).isFile();
    }

    private static void importFolder(File from, File to) {
        File[] files = from.listFiles((dir, name) -> name.startsWith("libQnn") && name.endsWith(".so"));
        if (files == null) return;
        to.mkdirs();
        for (File src : files) {
            File dst = new File(to, src.getName());
            // Times within 2 s count as equal (the SD card and app storage round them differently)
            if (dst.isFile() && dst.length() == src.length() && Math.abs(dst.lastModified() - src.lastModified()) < 2000) continue;
            File tmp = new File(to, src.getName() + ".tmp");
            try (InputStream in = new FileInputStream(src); OutputStream out = new FileOutputStream(tmp)) {
                byte[] buffer = new byte[1 << 20];
                int length;
                while ((length = in.read(buffer)) > 0) out.write(buffer, 0, length);
            }
            catch (Exception e) {
                tmp.delete();
                Log.w(TAG, "Could not import " + src.getPath(), e);
                continue;
            }
            if (tmp.renameTo(dst)) {
                dst.setLastModified(src.lastModified());
                Log.i(TAG, "Imported " + src.getName());
            }
            else tmp.delete();
        }
    }

    private static boolean copyFile(File src, File dst) {
        dst.getParentFile().mkdirs();
        File tmp = new File(dst.getParentFile(), dst.getName() + ".tmp");
        try (InputStream in = new FileInputStream(src); OutputStream out = new FileOutputStream(tmp)) {
            byte[] buffer = new byte[1 << 16];
            int length;
            while ((length = in.read(buffer)) > 0) out.write(buffer, 0, length);
        }
        catch (Exception e) {
            tmp.delete();
            Log.w(TAG, "Could not read " + src.getPath() + ", using the bundled model", e);
            return false;
        }
        if (tmp.renameTo(dst)) return true;
        tmp.delete();
        return false;
    }

    private static void copyAsset(Context context, String asset, File dst) throws IOException {
        dst.getParentFile().mkdirs();
        File tmp = new File(dst.getParentFile(), dst.getName() + ".tmp");
        try (InputStream in = context.getAssets().open(asset); OutputStream out = new FileOutputStream(tmp)) {
            byte[] buffer = new byte[1 << 16];
            int length;
            while ((length = in.read(buffer)) > 0) out.write(buffer, 0, length);
        }
        if (!tmp.renameTo(dst)) {
            tmp.delete();
            throw new IOException("Could not write " + dst.getPath());
        }
    }
}
