package com.generalsx.zerohour.online;

import android.content.Context;
import android.os.Environment;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

final class CommunityData {
    interface Progress {
        void onStatus(String status);
    }

    private static final String MANIFEST_URL = "https://cdn.playgenerals.online/manifest.json";
    private static final String PATCH_RELATIVE = "GeneralsOnlineGameData/500_900_CommunityPatch_CoreINI.big";
    private static final String[] WANTED_PREFIXES = {
            "GeneralsOnlineGameData/",
            "Maps/",
    };
    private static final String LEGACY_DATA_RELATIVE = "Generals/Command and Conquer Generals Zero Hour Data";

    private CommunityData() {
    }

    static File baseDataDir(Context context) {
        return new File(new File(context.getFilesDir(), ".local/share"),
                "Command and Conquer Generals Zero Hour Data");
    }

    static File patchFile(Context context) {
        return new File(baseDataDir(context), PATCH_RELATIVE);
    }

    static File settingsFile(Context context) {
        return new File(new File(context.getFilesDir(), ".local/share/genonline"),
                "settings.client.json");
    }

    static String prepare(Context context, Progress progress) {
        progress.onStatus("Preparing baseline data...");
        if (!BaselinePack.install(context)) {
            return "The Generals Online baseline data pack could not be installed.";
        }
        File patch = patchFile(context);
        if (!isValidBig(patch)) {
            if (!copyLegacyPatch(context, progress)) {
                String error = installFromManifest(context, progress);
                if (error != null) {
                    return error;
                }
            }
        }
        if (!isValidBig(patch)) {
            return "The Generals Online community data is missing.";
        }
        File maps = new File(baseDataDir(context), "Maps");
        if (!maps.isDirectory()) {
            copyLegacyMaps(context, progress);
        }
        return configureExisting(context);
    }

    static String configureExisting(Context context) {
        File baseline = BaselinePack.installedFile(context);
        if (baseline == null || !baseline.isFile() || baseline.length() == 0) {
            return "The Generals Online baseline data pack is missing.";
        }
        File patch = patchFile(context);
        if (!isValidBig(patch)) {
            return "The Generals Online community data is missing. Open the launcher and tap Play to install it.";
        }
        try {
            writeSettings(context, baseline, patch);
            return null;
        } catch (Exception e) {
            DiagnosticLog.log("settings.client.json write failed " + e);
            return "Could not write online data settings: " + e;
        }
    }

    private static void writeSettings(Context context, File baseline, File patch) throws IOException, JSONException {
        File settings = settingsFile(context);
        JSONObject root = new JSONObject();
        if (settings.isFile() && settings.length() > 0) {
            String text = new String(Files.readAllBytes(settings.toPath()), StandardCharsets.UTF_8);
            try {
                root = new JSONObject(text);
            } catch (JSONException e) {
                DiagnosticLog.log("settings.client.json is not valid JSON, rebuilding");
                File backup = new File(settings.getParentFile(), "settings.client.json.bak");
                Files.copy(settings.toPath(), backup.toPath(), StandardCopyOption.REPLACE_EXISTING);
                root = new JSONObject();
            }
        }
        if (!root.has("schema_version")) {
            root.put("schema_version", 1);
        }
        JSONObject data = root.optJSONObject("data");
        if (data == null) {
            data = new JSONObject();
            root.put("data", data);
        }
        JSONArray include = new JSONArray();
        include.put(baseline.getAbsolutePath());
        include.put(patch.getAbsolutePath());
        data.put("include", include);
        File folder = settings.getParentFile();
        if (folder != null && !folder.isDirectory() && !folder.mkdirs()) {
            throw new IOException("could not create " + folder);
        }
        File temp = new File(folder, "settings.client.json.tmp");
        Files.write(temp.toPath(), root.toString(2).getBytes(StandardCharsets.UTF_8));
        Files.move(temp.toPath(), settings.toPath(), StandardCopyOption.REPLACE_EXISTING);
        DiagnosticLog.log("settings.client.json data.include=" + include);
    }

    private static boolean isValidBig(File file) {
        if (!file.isFile() || file.length() < 1024 * 1024) {
            return false;
        }
        try (InputStream in = new FileInputStream(file)) {
            byte[] magic = new byte[4];
            if (in.read(magic) != 4) {
                return false;
            }
            return (magic[0] == 'B' && magic[1] == 'I' && magic[2] == 'G' && magic[3] == 'F')
                    || (magic[0] == 'B' && magic[1] == 'I' && magic[2] == 'G' && magic[3] == '4');
        } catch (IOException e) {
            return false;
        }
    }

    private static File legacyDataDir() {
        return new File(Environment.getExternalStorageDirectory(), LEGACY_DATA_RELATIVE);
    }

    private static boolean copyLegacyPatch(Context context, Progress progress) {
        File legacyPatch = new File(legacyDataDir(), PATCH_RELATIVE);
        if (!isValidBig(legacyPatch)) {
            return false;
        }
        progress.onStatus("Copying online data...");
        File target = patchFile(context);
        try {
            File folder = target.getParentFile();
            if (folder != null && !folder.isDirectory() && !folder.mkdirs()) {
                return false;
            }
            File temp = new File(folder, target.getName() + ".tmp");
            copyFile(legacyPatch, temp);
            Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING);
            DiagnosticLog.log("online community data copied from " + legacyPatch);
            return true;
        } catch (Exception e) {
            DiagnosticLog.log("online community data legacy copy failed " + e);
            return false;
        }
    }

    private static void copyLegacyMaps(Context context, Progress progress) {
        File legacyMaps = new File(legacyDataDir(), "Maps");
        if (!legacyMaps.isDirectory()) {
            return;
        }
        progress.onStatus("Copying online maps...");
        File target = new File(baseDataDir(context), "Maps");
        try {
            copyDirectory(legacyMaps, target);
            DiagnosticLog.log("online maps copied from " + legacyMaps);
        } catch (Exception e) {
            DiagnosticLog.log("online maps legacy copy failed " + e);
        }
    }

    private static void copyDirectory(File source, File target) throws IOException {
        if (!source.isDirectory()) {
            return;
        }
        String rootPath = target.getCanonicalPath() + File.separator;
        File[] children = source.listFiles();
        if (children == null) {
            return;
        }
        for (File child : children) {
            File destination = new File(target, child.getName());
            if (!destination.getCanonicalPath().startsWith(rootPath)) {
                throw new IOException("invalid map path: " + child.getName());
            }
            if (child.isDirectory()) {
                copyDirectory(child, destination);
            } else if (child.isFile()) {
                File folder = destination.getParentFile();
                if (folder != null && !folder.isDirectory() && !folder.mkdirs()) {
                    throw new IOException("could not create " + folder);
                }
                copyFile(child, destination);
            }
        }
    }

    private static String installFromManifest(Context context, Progress progress) {
        File temp = new File(context.getCacheDir(), "generalsonline-community-data.zip");
        try {
            progress.onStatus("Checking online data...");
            JSONObject manifest = new JSONObject(fetchText(MANIFEST_URL));
            String version = manifest.optString("version", "");
            String downloadUrl = manifest.optString("download_url", "");
            String expectedSha = manifest.optString("sha256", "").trim();
            if (!downloadUrl.startsWith("https://")) {
                return "The online data manifest has no download URL.";
            }
            progress.onStatus("Downloading online data...");
            String actualSha = download(downloadUrl, temp, progress);
            if (!expectedSha.isEmpty() && !expectedSha.equalsIgnoreCase(actualSha)) {
                DiagnosticLog.log("online data checksum mismatch expected=" + expectedSha + " got=" + actualSha);
                return "The downloaded online data failed its checksum.";
            }
            progress.onStatus("Installing online data...");
            extractPackage(temp, baseDataDir(context));
            DiagnosticLog.log("online data installed version=" + version + " sha256=" + actualSha);
            return null;
        } catch (Exception e) {
            DiagnosticLog.log("online data install failed " + e);
            return "Could not install online data: "
                    + (e.getMessage() != null ? e.getMessage() : e.toString());
        } finally {
            if (temp.exists()) {
                temp.delete();
            }
        }
    }

    private static String fetchText(String urlText) throws IOException {
        HttpURLConnection connection = null;
        try {
            connection = (HttpURLConnection) new URL(urlText).openConnection();
            connection.setConnectTimeout(15000);
            connection.setReadTimeout(20000);
            connection.setRequestProperty("Accept", "application/json");
            connection.setRequestProperty("User-Agent", "GeneralsOnlineAndroid");
            int status = connection.getResponseCode();
            if (status != 200) {
                throw new IOException("HTTP " + status + " from manifest");
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            copy(connection.getInputStream(), out);
            return out.toString("UTF-8");
        } finally {
            if (connection != null) {
                connection.disconnect();
            }
        }
    }

    private static String download(String urlText, File destination, Progress progress)
            throws IOException, java.security.NoSuchAlgorithmException {
        HttpURLConnection connection = null;
        try {
            connection = (HttpURLConnection) new URL(urlText).openConnection();
            connection.setConnectTimeout(15000);
            connection.setReadTimeout(30000);
            connection.setRequestProperty("User-Agent", "GeneralsOnlineAndroid");
            int status = connection.getResponseCode();
            if (status != 200) {
                throw new IOException("HTTP " + status + " downloading online data");
            }
            long total = connection.getContentLengthLong();
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            int lastStep = -1;
            try (InputStream in = new BufferedInputStream(connection.getInputStream());
                 OutputStream out = new FileOutputStream(destination)) {
                byte[] buffer = new byte[64 * 1024];
                long done = 0;
                int read;
                while ((read = in.read(buffer)) > 0) {
                    out.write(buffer, 0, read);
                    digest.update(buffer, 0, read);
                    done += read;
                    if (total > 0) {
                        int percent = (int) (done * 100 / total);
                        int step = percent / 10;
                        if (step != lastStep) {
                            lastStep = step;
                            progress.onStatus("Downloading online data... " + percent + "%");
                        }
                    }
                }
            }
            return toHex(digest.digest());
        } finally {
            if (connection != null) {
                connection.disconnect();
            }
        }
    }

    private static void extractPackage(File archive, File target) throws IOException {
        String rootPath = target.getCanonicalPath() + File.separator;
        if (!target.isDirectory() && !target.mkdirs()) {
            throw new IOException("could not create " + target);
        }
        try (ZipInputStream zip = new ZipInputStream(
                new BufferedInputStream(new FileInputStream(archive)))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                String name = entry.getName().replace('\\', '/');
                if (!isWanted(name)) {
                    continue;
                }
                File outFile = new File(target, name);
                if (!outFile.getCanonicalPath().startsWith(rootPath)) {
                    throw new IOException("online data entry escapes its folder: " + name);
                }
                if (entry.isDirectory()) {
                    outFile.mkdirs();
                    continue;
                }
                File parent = outFile.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
                    throw new IOException("could not create " + parent);
                }
                try (OutputStream out = new FileOutputStream(outFile)) {
                    copy(zip, out);
                }
            }
        }
    }

    private static boolean isWanted(String name) {
        for (String prefix : WANTED_PREFIXES) {
            if (name.regionMatches(true, 0, prefix, 0, prefix.length())) {
                return true;
            }
        }
        return false;
    }

    private static void copyFile(File source, File destination) throws IOException {
        try (InputStream in = new BufferedInputStream(new FileInputStream(source));
             OutputStream out = new FileOutputStream(destination)) {
            copy(in, out);
        }
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] buffer = new byte[64 * 1024];
        int read;
        while ((read = in.read(buffer)) > 0) {
            out.write(buffer, 0, read);
        }
    }

    private static String toHex(byte[] bytes) {
        StringBuilder hex = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) {
            hex.append(String.format(Locale.US, "%02x", value));
        }
        return hex.toString();
    }
}
