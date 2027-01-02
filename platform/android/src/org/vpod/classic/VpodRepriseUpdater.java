package org.vpod.classic;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Android side of the RepriseOS self-updater.
 *
 * It follows the same release contract as tools/fetch-reprise and the Y2
 * updater: the latest RepriseOS release carries repriseos-classic.zip with a
 * signed manifest.json and content-addressed <sha256>.blob files, plus
 * SHA256SUMS. The release does not ship the OS body directly; its OS recipe is
 * assembled on the device from the release blobs and the iPod Classic 2.0.5
 * OS image with the shared reprise-assemble helper (libvpodassemble.so).
 * Extension updates are staged in .vpod/pending for the next start. The
 * RepriseOS release marker is staged the same way.
 *
 * Store builds never call this class; MainActivity hides the online update
 * entry when storeFlavour is set.
 */
final class VpodRepriseUpdater {
    static final String API = "https://api.github.com/repos/RepriseOS/repriseos/releases/latest";
    static final String RELEASE_PAGE = "https://github.com/RepriseOS/repriseos/releases/latest";
    private static final String ASSET = "repriseos-classic.zip";
    private static final String SUMS = "SHA256SUMS";
    private static final int MAX_TEXT = 2 * 1024 * 1024;
    private static final int MAX_ZIP = 32 * 1024 * 1024;
    private static final int MAX_ENTRY = 16 * 1024 * 1024;

    static final class Result {
        String tag = "";
        String version = "";
        String message = "";
        boolean bodyUpdated;
        boolean markerUpdated;
        int extensions;
    }

    private VpodRepriseUpdater() {}

    static Result update(File drive, File bodyDir, File currentBody, File osos,
                         File assemble, File cacheDir) throws Exception {
        return update(drive, bodyDir, currentBody, osos, assemble, cacheDir, null);
    }

    /** Update with live progress (docs/INSTALL-PROGRESS.md): the bundle
     * download reports byte counts and an ETA through the tracker. */
    static Result update(File drive, File bodyDir, File currentBody, File osos,
                         File assemble, File cacheDir,
                         VpodInstallProgress.Tracker progress) throws Exception {
        Result result = new Result();
        File temp = new File(cacheDir, "reprise-update");
        rm(temp);
        if (!temp.mkdirs()) throw new IOException("Cannot create the update folder");
        try {
            JSONObject release = latestRelease();
            result.tag = release.optString("tag_name", "");
            if (result.tag.isEmpty()) throw new IOException("The RepriseOS release listing is empty.");
            String bundleUrl = assetUrl(release, ASSET);
            String sumsUrl = assetUrl(release, SUMS);
            if (bundleUrl.isEmpty()) {
                bundleUrl = "https://github.com/RepriseOS/repriseos/releases/download/"
                        + result.tag + "/" + ASSET;
            }
            if (sumsUrl.isEmpty()) {
                sumsUrl = "https://github.com/RepriseOS/repriseos/releases/download/"
                        + result.tag + "/" + SUMS;
            }
            if (!allowed(bundleUrl) || !allowed(sumsUrl))
                throw new IOException("The RepriseOS release points to an untrusted host.");

            String sumsText = fetchText(sumsUrl);
            Map<String, String> sums = parseSums(sumsText);
            byte[] zip = fetchBytes(bundleUrl, MAX_ZIP, progress);
            if (progress != null) progress.mark("VERIFYING", 55);
            String wantZip = sums.get(ASSET);
            if (wantZip != null && !wantZip.equalsIgnoreCase(sha256(zip)))
                throw new IOException("The downloaded RepriseOS bundle is corrupt.");

            Map<String, byte[]> entries = unzip(zip);
            byte[] manifestBytes = entries.get("manifest.json");
            if (manifestBytes == null)
                throw new IOException("The RepriseOS release has no manifest.json.");
            JSONObject manifest = new JSONObject(new String(manifestBytes, StandardCharsets.UTF_8));
            result.version = manifest.optString("version", result.tag.replaceFirst("^v", ""));

            // Every blob is content-addressed; verify all of them before use.
            for (Map.Entry<String, byte[]> e : entries.entrySet()) {
                String name = e.getKey();
                if (!name.endsWith(".blob")) continue;
                String digest = name.substring(0, name.length() - 5);
                if (!digest.matches("[0-9a-f]{64}") || !digest.equals(sha256(e.getValue())))
                    throw new IOException(name + " failed its checksum.");
                String listed = sums.get(name);
                if (listed != null && !listed.equalsIgnoreCase(digest))
                    throw new IOException(name + " does not match SHA256SUMS.");
            }

            JSONObject components = manifest.optJSONObject("components");
            if (components == null) components = new JSONObject();

            // 1. Build and install the OS body from the release's OS recipe.
            JSONObject ososComp = components.optJSONObject("osos");
            JSONObject ososFiles = ososComp == null ? null : ososComp.optJSONObject("files");
            String recipe = ososFiles == null ? "" : ososFiles.optString("recipe", "");
            String data = ososFiles == null ? "" : ososFiles.optString("data", "");
            if (!recipe.isEmpty() && !data.isEmpty()) {
                if (osos == null || !osos.isFile()) {
                    result.message = "The OS image needed to build RepriseOS is missing; "
                            + "the bundled body stays in use.";
                } else if (assemble == null || !assemble.isFile()) {
                    result.message = "The RepriseOS body builder is missing; "
                            + "the bundled body stays in use.";
                } else {
                    byte[] recipeBytes = entries.get(recipe + ".blob");
                    byte[] dataBytes = entries.get(data + ".blob");
                    if (recipeBytes == null || dataBytes == null)
                        throw new IOException("The RepriseOS release is missing its OS recipe.");
                    File rFile = new File(temp, "osos.recipe");
                    File dFile = new File(temp, "osos.data");
                    File outFile = new File(temp, "reprise.bin.new");
                    write(rFile, recipeBytes);
                    write(dFile, dataBytes);
                    Process p = new ProcessBuilder(assemble.getAbsolutePath(),
                            rFile.getAbsolutePath(), dFile.getAbsolutePath(),
                            osos.getAbsolutePath(), outFile.getAbsolutePath())
                            .redirectErrorStream(true).start();
                    String log = new String(readAll(p.getInputStream(), 128 * 1024),
                            StandardCharsets.UTF_8);
                    int rc = p.waitFor();
                    if (rc != 0 || !outFile.isFile() || outFile.length() <= 0x800)
                        throw new IOException("Could not build RepriseOS: "
                                + (log.trim().isEmpty() ? "assembler exited " + rc : log.trim()));
                    byte[] body = readFile(outFile, 32 * 1024 * 1024);
                    if (!startsWith(body, "87021.0"))
                        throw new IOException("The built RepriseOS body has no release header.");
                    if (currentBody != null && currentBody.isFile()
                            && sha256(body).equals(fileSha256(currentBody))) {
                        result.bodyUpdated = false;
                    } else {
                        installBody(bodyDir, body);
                        result.bodyUpdated = true;
                    }
                }
            } else {
                result.message = "This release carries no OS recipe; the bundled body stays in use.";
            }

            // 2. Older releases shipped the .rvx set inside the release bundle.
            JSONObject extComp = components.optJSONObject("extensions");
            JSONObject extFiles = extComp == null ? null : extComp.optJSONObject("files");
            if (extFiles != null) {
                for (java.util.Iterator<String> it = extFiles.keys(); it.hasNext(); ) {
                    String key = it.next();
                    String id = key.replace('_', '-');
                    if ("battery-percentage".equals(id) || VpodAndroidBridge.isHiddenExtension(id))
                        continue;
                    String digest = extFiles.optString(key, "");
                    byte[] blob = entries.get(digest + ".blob");
                    if (blob == null) throw new IOException("The release is missing " + id + ".");
                    stageExtension(drive, id, blob);
                    result.extensions++;
                }
            }

            // 3. Stage the release marker for the next start.
            File marker = new File(drive, "Reprise/reprise-version");
            String installed = "";
            if (marker.isFile()) {
                installed = new String(readFile(marker, 256), StandardCharsets.UTF_8).trim();
            }
            if (!result.tag.equals(installed)) {
                File pending = new File(DriveSetup.pending(drive), "reprise.version");
                if (!pending.getParentFile().isDirectory() && !pending.getParentFile().mkdirs())
                    throw new IOException("Cannot stage the RepriseOS version marker.");
                write(pending, (result.tag + "\n").getBytes(StandardCharsets.UTF_8));
                result.markerUpdated = true;
            }
            if (result.message == null || result.message.isEmpty()) result.message = "";
            return result;
        } finally {
            rm(temp);
        }
    }

    /** Read the installed RepriseOS marker, for display and tests. */
    static String installedTag(File drive) {
        File marker = new File(drive, "Reprise/reprise-version");
        try {
            return marker.isFile()
                    ? new String(readFile(marker, 256), StandardCharsets.UTF_8).trim() : "";
        } catch (IOException e) {
            return "";
        }
    }

    private static void stageExtension(File drive, String id, byte[] blob) throws IOException {
        File pending = DriveSetup.pending(drive);
        if (!pending.isDirectory() && !pending.mkdirs())
            throw new IOException("Cannot create " + pending);
        File out = new File(pending, id + ".rvx");
        File part = new File(pending, id + ".rvx.part");
        write(part, blob);
        if (out.exists()) out.delete();
        if (!part.renameTo(out)) throw new IOException("Cannot stage " + id + ".rvx");
    }

    private static void installBody(File bodyDir, byte[] body) throws IOException {
        if (!bodyDir.isDirectory() && !bodyDir.mkdirs())
            throw new IOException("Cannot create the firmware folder.");
        File out = new File(bodyDir, "reprise.bin");
        File backup = new File(bodyDir, "reprise.bin.bak");
        File part = new File(bodyDir, "reprise.bin.new");
        write(part, body);
        if (!sha256(readFile(part, 32 * 1024 * 1024)).equals(sha256(body))) {
            part.delete();
            throw new IOException("The new RepriseOS body did not survive the write.");
        }
        if (backup.exists()) backup.delete();
        if (out.isFile() && !out.renameTo(backup)) {
            part.delete();
            throw new IOException("Cannot back up the current reprise.bin");
        }
        if (!part.renameTo(out)) {
            if (backup.isFile()) backup.renameTo(out);
            part.delete();
            throw new IOException("Cannot install reprise.bin");
        }
    }

    private static JSONObject latestRelease() throws Exception {
        Exception apiError = null;
        try {
            String text = fetchText(API);
            return new JSONObject(text);
        } catch (Exception e) {
            apiError = e;
        }
        // The public /releases/latest redirect has no API rate limit.
        HttpURLConnection conn = open(RELEASE_PAGE);
        try {
            String finalUrl = conn.getURL().toString();
            int slash = finalUrl.lastIndexOf('/');
            String tag = slash >= 0 ? finalUrl.substring(slash + 1) : "";
            if (tag.startsWith("tag/")) tag = tag.substring(4);
            if (!tag.matches("v[0-9][A-Za-z0-9._-]*"))
                throw new IOException("Could not read the latest RepriseOS release ("
                        + (apiError != null ? apiError.getMessage() : "no tag") + ").");
            JSONArray assets = new JSONArray();
            JSONObject out = new JSONObject();
            out.put("tag_name", tag);
            out.put("assets", assets);
            return out;
        } finally {
            conn.disconnect();
        }
    }

    private static String assetUrl(JSONObject release, String name) {
        JSONArray assets = release.optJSONArray("assets");
        if (assets == null) {
            if (release.optString("tag_name", "").isEmpty()) return "";
            return "https://github.com/RepriseOS/repriseos/releases/download/"
                    + release.optString("tag_name") + "/" + name;
        }
        for (int i = 0; i < assets.length(); i++) {
            JSONObject a = assets.optJSONObject(i);
            if (a != null && name.equals(a.optString("name", "")))
                return a.optString("browser_download_url", "");
        }
        return "";
    }

    private static Map<String, String> parseSums(String text) {
        Map<String, String> out = new HashMap<>();
        for (String line : text.split("\n")) {
            String[] p = line.trim().split("\\s+");
            if (p.length == 2 && p[0].matches("[0-9a-fA-F]{64}")) out.put(p[1], p[0].toLowerCase(Locale.ROOT));
        }
        return out;
    }

    private static Map<String, byte[]> unzip(byte[] zip) throws IOException {
        Map<String, byte[]> out = new HashMap<>();
        long total = 0;
        try (ZipInputStream in = new ZipInputStream(new java.io.ByteArrayInputStream(zip))) {
            ZipEntry e;
            while ((e = in.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String name = e.getName();
                if (name.contains("/") || name.contains("\\") || name.contains(".."))
                    throw new IOException("Unsafe release entry: " + name);
                byte[] data = readAll(in, MAX_ENTRY);
                total += data.length;
                if (total > MAX_ZIP) throw new IOException("The RepriseOS release is too large.");
                out.put(name, data);
            }
        }
        return out;
    }

    private static boolean allowed(String url) {
        try {
            String host = new URL(url).getHost();
            return "github.com".equals(host) || "api.github.com".equals(host)
                    || "objects.githubusercontent.com".equals(host)
                    || "release-assets.githubusercontent.com".equals(host);
        } catch (Exception e) {
            return false;
        }
    }

    private static HttpURLConnection open(String url) throws IOException {
        if (!allowed(url)) throw new IOException("Refusing to download from an untrusted host.");
        HttpURLConnection conn = (HttpURLConnection) new URL(url).openConnection();
        conn.setInstanceFollowRedirects(true);
        conn.setConnectTimeout(10000);
        conn.setReadTimeout(30000);
        conn.setRequestProperty("User-Agent", "vPod-Android/1.0");
        int code = conn.getResponseCode();
        if (code < 200 || code >= 300) {
            conn.disconnect();
            throw new IOException("HTTP " + code);
        }
        return conn;
    }

    private static byte[] fetchBytes(String url, int max) throws IOException {
        return fetchBytes(url, max, null);
    }

    /** GET with the shared record's byte counts and ETA when a tracker is
     * given (docs/INSTALL-PROGRESS.md); otherwise a plain bounded read. */
    private static byte[] fetchBytes(String url, int max,
                                     VpodInstallProgress.Tracker tracker) throws IOException {
        HttpURLConnection conn = open(url);
        try (InputStream in = conn.getInputStream()) {
            if (tracker == null) return readAll(in, max);
            long total = conn.getContentLength();
            tracker.begin(total);
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[32768];
            int n;
            while ((n = in.read(buf)) != -1) {
                out.write(buf, 0, n);
                tracker.chunk(n);
                if (out.size() > max) throw new IOException("Download is too large.");
            }
            return out.toByteArray();
        } finally {
            conn.disconnect();
        }
    }

    private static String fetchText(String url) throws IOException {
        return new String(fetchBytes(url, MAX_TEXT), StandardCharsets.UTF_8);
    }

    private static byte[] readAll(InputStream in, int max) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[32768];
        int n;
        while ((n = in.read(buf)) != -1) {
            out.write(buf, 0, n);
            if (out.size() > max) throw new IOException("Download is too large.");
        }
        return out.toByteArray();
    }

    private static byte[] readFile(File file, int max) throws IOException {
        try (InputStream in = new FileInputStream(file)) {
            return readAll(in, max);
        }
    }

    private static void write(File file, byte[] data) throws IOException {
        File parent = file.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs())
            throw new IOException("Cannot create " + parent);
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(data);
            out.getFD().sync();
        }
    }

    private static void rm(File file) {
        if (file == null) return;
        File[] children = file.listFiles();
        if (children != null) for (File c : children) rm(c);
        file.delete();
    }

    private static boolean startsWith(byte[] data, String prefix) {
        byte[] p = prefix.getBytes(StandardCharsets.US_ASCII);
        if (data == null || data.length < p.length) return false;
        for (int i = 0; i < p.length; i++) if (data[i] != p[i]) return false;
        return true;
    }

    private static String fileSha256(File file) throws IOException {
        try (InputStream in = new FileInputStream(file)) {
            MessageDigest hash = MessageDigest.getInstance("SHA-256");
            byte[] buf = new byte[32768];
            int n;
            while ((n = in.read(buf)) != -1) hash.update(buf, 0, n);
            StringBuilder hex = new StringBuilder(64);
            for (byte b : hash.digest()) hex.append(String.format(Locale.ROOT, "%02x", b & 0xff));
            return hex.toString();
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
    }

    private static String sha256(byte[] data) {
        try {
            MessageDigest hash = MessageDigest.getInstance("SHA-256");
            StringBuilder hex = new StringBuilder(64);
            for (byte b : hash.digest(data)) hex.append(String.format(Locale.ROOT, "%02x", b & 0xff));
            return hex.toString();
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
