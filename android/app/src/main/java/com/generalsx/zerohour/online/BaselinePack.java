package com.generalsx.zerohour.online;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

final class BaselinePack {
    private static final String ASSET_FOLDER = "data";
    private static final String PREFIX = "genonline_zerohour@";
    private static final String SUFFIX = ".gpk";
    private static final String MARKER = ".baseline_pack";

    private BaselinePack() {
    }

    static boolean install(Context context) {
        AssetManager assets = context.getAssets();
        File targetDir = new File(context.getFilesDir(), ASSET_FOLDER);
        String[] names;
        try {
            names = assets.list(ASSET_FOLDER);
        } catch (IOException e) {
            DiagnosticLog.log("baseline pack list failed " + e);
            return false;
        }
        if (names == null || names.length == 0) {
            DiagnosticLog.log("baseline pack missing from assets");
            return false;
        }

        String stamp = readMarker(targetDir);
        String expected = packageStamp(context);
        boolean installed = false;
        for (String name : names) {
            if (!name.startsWith(PREFIX) || !name.endsWith(SUFFIX)) {
                continue;
            }
            File target = new File(targetDir, name);
            if (target.isFile() && target.length() > 0 && stamp.equals(name + ":" + expected)) {
                DiagnosticLog.log("baseline pack present name=" + name + " size=" + target.length());
                installed = true;
                continue;
            }
            if (copyAsset(assets, ASSET_FOLDER + "/" + name, target)) {
                DiagnosticLog.log("baseline pack installed name=" + name + " size=" + target.length());
                writeMarker(targetDir, name + ":" + expected);
                installed = true;
            }
        }
        if (!installed) {
            DiagnosticLog.log("baseline pack not installed");
        }
        return installed;
    }

    static File installedFile(Context context) {
        File folder = new File(context.getFilesDir(), ASSET_FOLDER);
        String stamp = readMarker(folder);
        int separator = stamp.indexOf(':');
        String name = separator > 0 ? stamp.substring(0, separator) : stamp;
        if (!name.isEmpty()) {
            File packed = new File(folder, name);
            if (packed.isFile() && packed.length() > 0) {
                return packed;
            }
        }
        File[] files = folder.listFiles();
        if (files == null) {
            return null;
        }
        File newest = null;
        for (File file : files) {
            if (!file.isFile() || !file.getName().startsWith(PREFIX) || !file.getName().endsWith(SUFFIX)) {
                continue;
            }
            if (newest == null || file.lastModified() > newest.lastModified()) {
                newest = file;
            }
        }
        return newest;
    }

    private static boolean copyAsset(AssetManager assets, String asset, File target) {
        File folder = target.getParentFile();
        if (folder == null || (!folder.isDirectory() && !folder.mkdirs())) {
            DiagnosticLog.log("baseline pack folder failed path=" + target);
            return false;
        }
        File temp = new File(folder, target.getName() + ".tmp");
        try (InputStream in = assets.open(asset);
             OutputStream out = new FileOutputStream(temp)) {
            byte[] buffer = new byte[65536];
            int read;
            while ((read = in.read(buffer)) != -1) {
                out.write(buffer, 0, read);
            }
        } catch (IOException e) {
            DiagnosticLog.log("baseline pack copy failed name=" + target.getName() + " " + e);
            temp.delete();
            return false;
        }
        if (target.exists() && !target.delete()) {
            DiagnosticLog.log("baseline pack replace failed name=" + target.getName());
            temp.delete();
            return false;
        }
        if (!temp.renameTo(target)) {
            DiagnosticLog.log("baseline pack rename failed name=" + target.getName());
            temp.delete();
            return false;
        }
        return true;
    }

    private static String packageStamp(Context context) {
        try {
            PackageInfo info = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            return info.lastUpdateTime + ":" + info.versionCode;
        } catch (Exception e) {
            return "0";
        }
    }

    private static String readMarker(File folder) {
        File marker = new File(folder, MARKER);
        if (!marker.isFile()) {
            return "";
        }
        try {
            return new String(Files.readAllBytes(marker.toPath()), StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            return "";
        }
    }

    private static void writeMarker(File folder, String value) {
        File marker = new File(folder, MARKER);
        try {
            Files.write(marker.toPath(), value.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            DiagnosticLog.log("baseline pack marker failed " + e);
        }
    }
}
