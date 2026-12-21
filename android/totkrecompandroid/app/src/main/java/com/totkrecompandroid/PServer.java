package com.totkrecompandroid;

import android.os.DeadObjectException;
import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;

import java.io.IOException;
import java.nio.charset.StandardCharsets;

// Adapted from GameNative (GPL-3.0), app/src/main/java/app/gamenative/powercontrol/drivers/PServerShell.kt@392edaa. Copyright (C) GameNative contributors.

/**
 * AYN devices (Odin 2/3) have a system service "PServerBinder" that runs one shell command as a
 * privileged user. This is only the transport. Callers must build the command from fixed text and
 * integers only, never from strings that came from a file, the user or the network.
 */
public final class PServer {
    private static final String TAG = "PServer";
    private static final String SERVICE = "PServerBinder";
    /** PServer cuts longer commands off, so anything longer must go into a script run with "sh <path>". */
    public static final int MAX_COMMAND_BYTES = 255;

    private PServer() {}

    private static IBinder getBinder() {
        try {
            Class<?> serviceManager = Class.forName("android.os.ServiceManager");
            return (IBinder)serviceManager.getMethod("getService", String.class).invoke(null, SERVICE);
        }
        catch (Throwable e) {
            return null;
        }
    }

    /** True on AYN devices. Only looks the service up, runs no command. */
    public static boolean isAvailable() {
        return getBinder() != null;
    }

    /**
     * Runs the command and returns its output, trimmed ("" when there is none).
     * @throws IOException when the service is missing, the command is too long or the call failed
     */
    public static String run(String command) throws IOException {
        if (command.getBytes(StandardCharsets.UTF_8).length > MAX_COMMAND_BYTES) {
            throw new IOException("Command is longer than " + MAX_COMMAND_BYTES + " bytes");
        }
        return transact(command, true);
    }

    private static String transact(String command, boolean retry) throws IOException {
        IBinder binder = getBinder();
        if (binder == null) throw new IOException("PServerBinder is not available");
        Parcel data = Parcel.obtain();
        Parcel reply = Parcel.obtain();
        try {
            data.writeStringArray(new String[]{command, "1"});
            binder.transact(0, data, reply, 0);
            byte[] bytes = reply.createByteArray();
            String text = bytes != null ? new String(bytes, StandardCharsets.UTF_8).trim() : "";
            return text.equals("null") ? "" : text;
        }
        catch (DeadObjectException e) {
            if (retry) return transact(command, false); // fresh binder
            throw new IOException("PServer died", e);
        }
        catch (Throwable e) {
            Log.w(TAG, "PServer call failed", e);
            throw new IOException("PServer call failed: " + e);
        }
        finally {
            data.recycle();
            reply.recycle();
        }
    }
}
