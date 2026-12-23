package com.generalsx.zerohour.online;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Environment;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

final class GameFolder {
    static final String PREFS = "generals_online_setup";
    static final String KEY_GAME = "game_folder";
    static final String KEY_BASE = "base_folder";
    static final String GAME_MARKER = "gamedata_path.txt";
    static final String BASE_MARKER = "generals_base_path.txt";

    private GameFolder() {
    }

    static File externalRoot(Context context) {
        return context.getExternalFilesDir(null);
    }

    static File defaultGameDir(Context context) {
        File root = externalRoot(context);
        return root == null ? null : new File(root, "GameData");
    }

    static boolean hasZeroHour(File dir) {
        return dir != null && dir.isDirectory() && new File(dir, "INIZH.big").isFile();
    }

    static boolean hasBase(File dir) {
        return dir != null && dir.isDirectory() && new File(dir, "INI.big").isFile();
    }

    static File findBase(File gameDir) {
        if (gameDir == null || !gameDir.isDirectory()) {
            return null;
        }
        if (hasBase(gameDir)) {
            return gameDir;
        }
        File nested = new File(gameDir, "ZH_Generals");
        if (hasBase(nested)) {
            return nested;
        }
        File[] children = gameDir.listFiles(File::isDirectory);
        if (children != null) {
            for (File child : children) {
                if (!child.getName().startsWith(".") && hasBase(child)) {
                    return child;
                }
            }
        }
        return null;
    }

    static String preferredGamePath(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String saved = prefs.getString(KEY_GAME, null);
        if (saved != null && hasZeroHour(new File(saved))) {
            return saved;
        }
        File fallback = defaultGameDir(context);
        if (hasZeroHour(fallback)) {
            return fallback.getAbsolutePath();
        }
        File root = externalRoot(context);
        if (hasZeroHour(root)) {
            return root.getAbsolutePath();
        }
        return saved;
    }

    static String preferredBasePath(Context context, File gameDir) {
        File found = findBase(gameDir);
        if (found != null) {
            return found.getAbsolutePath();
        }
        SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String saved = prefs.getString(KEY_BASE, null);
        if (saved != null && hasBase(new File(saved))) {
            return saved;
        }
        return null;
    }

    static boolean isReady(Context context) {
        String game = preferredGamePath(context);
        if (game == null || !hasZeroHour(new File(game))) {
            return false;
        }
        return preferredBasePath(context, new File(game)) != null;
    }

    static void saveGamePath(Context context, String path) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit().putString(KEY_GAME, path).apply();
    }

    static void saveBasePath(Context context, String path) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit().putString(KEY_BASE, path).apply();
    }

    static boolean writeMarkers(Context context) {
        String gamePath = preferredGamePath(context);
        if (gamePath == null || !hasZeroHour(new File(gamePath))) {
            return false;
        }
        String basePath = preferredBasePath(context, new File(gamePath));
        if (basePath == null) {
            return false;
        }
        saveGamePath(context, gamePath);
        saveBasePath(context, basePath);
        if (!writeMarker(context, GAME_MARKER, gamePath)) {
            return false;
        }
        if (basePath.equals(gamePath)) {
            new File(context.getFilesDir(), BASE_MARKER).delete();
        } else {
            return writeMarker(context, BASE_MARKER, basePath);
        }
        return true;
    }

    private static boolean writeMarker(Context context, String name, String path) {
        File marker = new File(context.getFilesDir(), name);
        try (FileOutputStream out = new FileOutputStream(marker, false)) {
            out.write((path + "\n").getBytes(StandardCharsets.UTF_8));
            return true;
        } catch (IOException e) {
            return false;
        }
    }

    static boolean hasStorageAccess(Context context) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return context.checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE)
                == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }
}
