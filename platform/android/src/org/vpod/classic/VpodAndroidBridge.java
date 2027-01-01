package org.vpod.classic;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * Native Android HTTPS bridge for the full RepriseOS Get More catalog:
 * extensions, homebrew games and apps, and Click-wheel games from the
 * vPod repository. Uses Android's built-in HttpURLConnection (TLS) with zero
 * root or curl dependency. Downloads wait in DriveSetup.pending() until the
 * next start, where DriveSetup.applyCatalog() installs or removes them.
 */
public final class VpodAndroidBridge {
    public static final String KIND_EXTENSION = "extension";
    public static final String KIND_CLICKWHEEL = "clickwheel";
    public static final String KIND_GAME = "game";
    public static final String KIND_APP = "app";

    private static final String CATALOG_BASE =
            "https://raw.githubusercontent.com/RepriseOS/extensions/catalog/";
    private static final String CATALOG_URL = CATALOG_BASE + "catalog-v2.json";
    private static final String HOMEBREW_CATALOG =
            "https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json";
    private static final String GAMES_REPO =
            "https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main";
    private static final String GAMES_MEDIA =
            "https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main";
    private static final String CLICKWHEEL_CATALOG =
            GAMES_REPO + "/firmware/poc/games/catalog-clickwheel.tsv";
    /** The Classic 2.0.5 firmware id that reprise-assemble --catalog accepts. */
    private static final String FIRMWARE_ID = "660eb6ff";
    /** Not offered: useless without USB and a dock. */
    private static final List<String> HIDDEN =
            Arrays.asList("usb-debug", "iap-auth-bypass");
    private static final int MAX_FETCH = 4 * 1024 * 1024;

    /** One installable catalog item. */
    public static final class CatalogItem {
        public final String kind;
        public final String id;
        public final String name;
        public final String version;
        public final String author;
        public final String description;
        public final String url;
        public final String mediaUrl;
        public final String sha256;
        public final long size;
        public final List<String> requires;
        public final boolean installed;

        CatalogItem(String kind, String id, String name, String version, String author,
                    String description, String url, String mediaUrl, String sha256,
                    long size, List<String> requires, boolean installed) {
            this.kind = kind;
            this.id = id;
            this.name = name;
            this.version = version;
            this.author = author;
            this.description = description;
            this.url = url;
            this.mediaUrl = mediaUrl;
            this.sha256 = sha256;
            this.size = size;
            this.requires = requires;
            this.installed = installed;
        }
    }

    private VpodAndroidBridge() {}

    /** Open an HTTPS GET; the caller disconnects. Throws on any non-2xx answer. */
    private static HttpURLConnection open(String url) throws IOException {
        HttpURLConnection conn = (HttpURLConnection) new URL(url).openConnection();
        conn.setConnectTimeout(10000);
        conn.setReadTimeout(20000);
        conn.setRequestProperty("User-Agent", "vPod-Android/1.0");
        int code = conn.getResponseCode();
        if (code < 200 || code >= 300) {
            conn.disconnect();
            throw new IOException("HTTP " + code);
        }
        return conn;
    }

    private static String fetchText(String url) throws IOException {
        HttpURLConnection conn = open(url);
        ByteArrayOutputStream raw = new ByteArrayOutputStream();
        try (InputStream in = conn.getInputStream()) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) != -1) {
                raw.write(buf, 0, n);
                if (raw.size() > MAX_FETCH) throw new IOException("Catalog too large");
            }
        } finally {
            conn.disconnect();
        }
        return new String(raw.toByteArray(), StandardCharsets.UTF_8);
    }

    private static boolean safeId(String id) {
        return id.matches("[A-Za-z0-9_-]{1,63}");
    }

    private static boolean safeUrl(String url) {
        return url.matches("[A-Za-z0-9/._:%?=&+-]+") && !url.contains("..");
    }

    /** True when the extension is on the drive or waits for the next start. */
    private static boolean present(File drive, String id) {
        return new File(drive, "Reprise/Extensions/" + id + ".rvx").isFile()
                || new File(DriveSetup.pending(drive), id + ".rvx").isFile();
    }

    /** True when a game or app folder is on the drive or waiting to install. */
    private static boolean gamePresent(File drive, String kind, String id) {
        String group = KIND_APP.equals(kind) ? "Apps" : "Games";
        return new File(drive, "Reprise/" + group + "/" + id).isDirectory()
                || new File(DriveSetup.pending(drive), id + "." + kind + ".zip").isFile();
    }

    private static List<String> requiresFor(JSONObject obj) {
        List<String> needs = new ArrayList<>();
        JSONArray req = obj.optJSONArray("requires");
        for (int q = 0; req != null && q < req.length(); q++) {
            String r = req.optString(q, "");
            if (safeId(r)) needs.add(r);
        }
        return needs;
    }

    /** Extensions from the RepriseOS catalog (existing vPod rule). */
    private static List<CatalogItem> fetchExtensions(File drive) throws Exception {
        List<CatalogItem> out = new ArrayList<>();
        JSONObject root = new JSONObject(fetchText(CATALOG_URL));
        JSONArray arr = root.optJSONArray("extensions");
        for (int i = 0; arr != null && i < arr.length(); i++) {
            JSONObject obj = arr.getJSONObject(i);
            String id = obj.optString("id", "");
            // The id becomes a file name on the drive.
            if (!safeId(id) || HIDDEN.contains(id)) continue;
            JSONArray rels = obj.optJSONArray("releases");
            for (int r = 0; rels != null && r < rels.length(); r++) {
                JSONObject rel = rels.getJSONObject(r);
                JSONObject pkg = rel.optJSONObject("package");
                if (pkg == null || rel.optBoolean("prerelease")
                        || !FIRMWARE_ID.equals(rel.optString("firmware_id"))) continue;
                String url = pkg.optString("url", "");
                String sha = pkg.optString("sha256", "");
                if (!safeUrl(url) || !sha.matches("[0-9a-f]{64}")) continue;
                out.add(new CatalogItem(KIND_EXTENSION, id, obj.optString("name", id),
                        rel.optString("version", ""), obj.optString("author", "Community"),
                        obj.optString("description", ""), CATALOG_BASE + url, "",
                        sha, pkg.optLong("size"), requiresFor(rel), present(drive, id)));
                break;
            }
        }
        return out;
    }

    /** RepriseOS homebrew games and apps. */
    private static List<CatalogItem> fetchHomebrew(File drive) {
        List<CatalogItem> out = new ArrayList<>();
        try {
            JSONObject root = new JSONObject(fetchText(HOMEBREW_CATALOG));
            JSONArray entries = root.optJSONArray("entries");
            for (int i = 0; entries != null && i < entries.length(); i++) {
                JSONObject obj = entries.getJSONObject(i);
                String id = obj.optString("id", "");
                String kind = obj.optString("kind", KIND_GAME).toLowerCase(Locale.ROOT);
                if (!safeId(id)) continue;
                if (kind.equals("homebrew-game")) kind = KIND_GAME;
                if (!kind.equals(KIND_GAME) && !kind.equals(KIND_APP)) continue;
                JSONObject pkg = obj.optJSONObject("package");
                if (pkg == null) continue;
                String url = pkg.optString("url", "");
                if (!url.startsWith("https://") || url.contains("..")) continue;
                String sha = pkg.optString("sha256", "");
                List<String> needs = requiresFor(obj);
                if (!needs.contains("homebrew")) needs.add("homebrew");
                out.add(new CatalogItem(kind, id, obj.optString("name", id),
                        obj.optString("version", "1.0"), obj.optString("author", "Community"),
                        obj.optString("description", ""), url, "", sha,
                        pkg.optLong("size", obj.optLong("size", 0)), needs,
                        gamePresent(drive, kind, id)));
            }
        } catch (Exception ignored) {
            // Offline homebrew list is not fatal: extensions and games still show.
        }
        return out;
    }

    private static String encodePath(String name) {
        try {
            return URLEncoder.encode(name, "UTF-8").replace("+", "%20");
        } catch (Exception e) {
            return name.replace(" ", "%20");
        }
    }

    /** Click-wheel games from the vPod repository catalog TSV. */
    private static List<CatalogItem> fetchClickwheel(File drive) {
        List<CatalogItem> out = new ArrayList<>();
        try {
            String text = fetchText(CLICKWHEEL_CATALOG);
            for (String line : text.split("\n")) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#")) continue;
                String[] parts = line.split("\t", -1);
                if (parts.length < 9 || !"clickwheel".equals(parts[0])) continue;
                String id = parts[1].trim();
                String name = parts[2].trim();
                String version = parts[3].trim();
                String file = parts[4].trim();
                String sha = parts[5].trim();
                long size;
                try {
                    size = Long.parseLong(parts[6].trim());
                } catch (Exception e) {
                    size = 0;
                }
                String publisher = parts[7].trim();
                String released = parts[8].trim();
                if (!safeId(id) || file.isEmpty() || !sha.matches("[0-9a-fA-F]{64}")) continue;
                String rel = "games/clickwheel-games/" + encodePath(file);
                String when = released.isEmpty() ? "" : ", released " + released;
                out.add(new CatalogItem(KIND_CLICKWHEEL, id, name.isEmpty() ? id : name,
                        version.isEmpty() ? "1.0" : version,
                        publisher.isEmpty() ? "iTunes Store" : publisher,
                        "A click-wheel game from the iTunes Store" + when
                                + ". You play it with the wheel and the buttons.",
                        GAMES_REPO + "/" + rel, GAMES_MEDIA + "/" + rel,
                        sha.toLowerCase(Locale.ROOT), size,
                        Arrays.asList("homebrew"), gamePresent(drive, KIND_CLICKWHEEL, id)));
            }
        } catch (Exception ignored) {
            // Offline click-wheel list is not fatal.
        }
        return out;
    }

    /**
     * Fetch the full catalog: extensions, homebrew games and apps, and
     * Click-wheel games. Each kind is merged with its own source; one failed
     * source does not hide the others. Throws only when all sources fail.
     */
    public static List<CatalogItem> fetchCatalog(File drive) throws Exception {
        List<CatalogItem> out = new ArrayList<>();
        Exception first = null;
        try {
            out.addAll(fetchExtensions(drive));
        } catch (Exception e) {
            first = e;
        }
        out.addAll(fetchHomebrew(drive));
        out.addAll(fetchClickwheel(drive));
        if (out.isEmpty() && first != null) throw first;
        if (out.isEmpty()) throw new IOException("The catalog is empty. Check the network connection.");
        return out;
    }

    /** Backward-compatible name used by older callers: extensions only. */
    public static List<CatalogItem> fetchExtensionCatalog(File drive) throws Exception {
        return fetchCatalog(drive);
    }

    private static CatalogItem find(List<CatalogItem> all, String kind, String id) {
        for (CatalogItem c : all) if (c.kind.equals(kind) && c.id.equals(id)) return c;
        return null;
    }

    /**
     * Download one item, after any extension it requires that the drive
     * lacks. Extensions wait as .rvx, games and click-wheel games as .zip in
     * DriveSetup.pending(). Only files whose size and SHA-256 match the
     * catalog are kept.
     */
    public static void install(CatalogItem item, List<CatalogItem> all, File drive) throws Exception {
        install(item, all, drive, new HashSet<String>());
    }

    private static void install(CatalogItem item, List<CatalogItem> all, File drive,
                                Set<String> seen) throws Exception {
        if (!safeId(item.id)) throw new IOException("Invalid item id: " + item.id);
        if (!seen.add(item.kind + ":" + item.id)) return;
        for (String need : item.requires) {
            if (!safeId(need)) continue;
            boolean have = KIND_EXTENSION.equals(need) ? present(drive, need)
                    : gamePresent(drive, KIND_GAME, need) || gamePresent(drive, KIND_APP, need);
            if (have) continue;
            CatalogItem dep = find(all, KIND_EXTENSION, need);
            if (dep == null) dep = find(all, KIND_GAME, need);
            if (dep == null) dep = find(all, KIND_APP, need);
            if (dep == null) {
                if ("homebrew".equals(need)) {
                    // Homebrew extension is not in this catalog: the game
                    // still installs, but needs Homebrew from Extensions.
                    continue;
                }
                throw new IOException(item.name + " needs " + need);
            }
            install(dep, all, drive, seen);
        }
        File pending = DriveSetup.pending(drive);
        if (!pending.isDirectory() && !pending.mkdirs()) throw new IOException("Cannot create " + pending);
        if (KIND_EXTENSION.equals(item.kind)) {
            File dst = new File(pending, item.id + ".rvx");
            download(item, dst, false, item.url);
        } else {
            File dst = new File(pending, item.id + "." + item.kind + ".zip");
            boolean ok = false;
            Exception last = null;
            List<String> urls = new ArrayList<>();
            urls.add(item.url);
            if (item.mediaUrl != null && !item.mediaUrl.isEmpty()) urls.add(item.mediaUrl);
            for (String url : urls) {
                try {
                    download(item, dst, true, url);
                    ok = true;
                    break;
                } catch (Exception e) {
                    last = e;
                }
            }
            if (!ok) throw last != null ? last : new IOException("Download failed for " + item.name);
        }
    }

    /** Download to dst through a .part file and verify size and checksum. */
    private static void download(CatalogItem item, File dst, boolean zip, String url) throws IOException {
        File part = new File(dst.getParentFile(), dst.getName() + ".part");
        part.delete();
        HttpURLConnection conn = open(url);
        try {
            try (InputStream in = conn.getInputStream();
                 FileOutputStream out = new FileOutputStream(part)) {
                byte[] buf = new byte[32768];
                int n;
                long total = 0;
                while ((n = in.read(buf)) != -1) {
                    out.write(buf, 0, n);
                    total += n;
                    // A Git LFS pointer is tiny; only zips can be pointers.
                    if (!zip && item.size > 0 && total > item.size + 1024) {
                        throw new IOException("Package is larger than the catalog says");
                    }
                }
            }
        } finally {
            conn.disconnect();
        }
        try {
            if (zip) {
                byte[] head = new byte[64];
                int got;
                try (InputStream in = new java.io.FileInputStream(part)) {
                    got = in.read(head);
                }
                String start = new String(head, 0, Math.max(got, 0), StandardCharsets.US_ASCII);
                if (start.startsWith("version https://git-lfs.github.com/spec/v1")) {
                    throw new IOException("Git LFS pointer, not the package");
                }
            }
            if (part.length() == 0 || (item.size > 0 && part.length() != item.size)) {
                throw new IOException("Size mismatch for " + item.name);
            }
            if (item.sha256 != null && !item.sha256.isEmpty()
                    && !item.sha256.equals(DriveSetup.sha256(part))) {
                throw new IOException("Checksum mismatch for " + item.name);
            }
            if (dst.exists()) dst.delete();
            if (!part.renameTo(dst)) throw new IOException("Cannot write " + dst);
        } finally {
            part.delete();
        }
    }

    /** Stage the removal of an installed item for the next start. */
    public static void remove(CatalogItem item, File drive) throws IOException {
        if (!safeId(item.id)) throw new IOException("Invalid item id: " + item.id);
        File pending = DriveSetup.pending(drive);
        if (!pending.isDirectory() && !pending.mkdirs()) throw new IOException("Cannot create " + pending);
        // A pending install of the same item is cancelled instead.
        File staged = new File(pending, KIND_EXTENSION.equals(item.kind)
                ? item.id + ".rvx" : item.id + "." + item.kind + ".zip");
        staged.delete();
        File marker = new File(pending, item.id + "." + item.kind + ".remove");
        FileOutputStream out = new FileOutputStream(marker);
        try {
            out.write(item.kind.getBytes(StandardCharsets.UTF_8));
        } finally {
            out.close();
        }
    }

    /** True when an install or removal of this item waits for a restart. */
    public static boolean pendingChange(File drive, CatalogItem item) {
        File pending = DriveSetup.pending(drive);
        if (KIND_EXTENSION.equals(item.kind)) {
            return new File(pending, item.id + ".rvx").isFile()
                    || new File(pending, item.id + ".extension.remove").isFile();
        }
        return new File(pending, item.id + "." + item.kind + ".zip").isFile()
                || new File(pending, item.id + "." + item.kind + ".remove").isFile();
    }
}
