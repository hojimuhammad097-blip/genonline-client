package com.generalsx.zerohour.online;

import android.os.Environment;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

final class DiagnosticLog {
    private static final String FILE_NAME = "generals-online-diagnostic.log";
    private static final Object LOCK = new Object();
    private static boolean handlerInstalled;

    private DiagnosticLog() {
    }

    static void log(String message) {
        Log.i("GenOnlineDiag", message);
        File dir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
        File file = new File(dir, FILE_NAME);
        String line = System.currentTimeMillis() + " J " + message + "\n";
        synchronized (LOCK) {
            try (FileOutputStream out = new FileOutputStream(file, true)) {
                out.write(line.getBytes(StandardCharsets.UTF_8));
            } catch (Exception ignored) {
            }
        }
    }

    static void installUncaughtHandler() {
        synchronized (LOCK) {
            if (handlerInstalled) {
                return;
            }
            handlerInstalled = true;
        }
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            log("CRASH thread=" + thread.getName() + " " + Log.getStackTraceString(error));
            if (previous != null) {
                previous.uncaughtException(thread, error);
            } else {
                android.os.Process.killProcess(android.os.Process.myPid());
            }
        });
    }
}
