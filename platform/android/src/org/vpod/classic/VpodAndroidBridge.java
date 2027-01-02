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
    /** vPod's own RepriseOS extensions (built in this repo, updated from it). */
    private static final String OWN_CATALOG =
            GAMES_REPO + "/repriseOS-extensions/packages/catalog-v1.json";
    private static final String OWN_BASE =
            GAMES_REPO + "/repriseOS-extensions/packages/";
    /** The Classic 2.0.5 firmware id that reprise-assemble --catalog accepts. */
    private static final String FIRMWARE_ID = "660eb6ff";
    /** Not offered on a non-Y2 host: Y2 hardware, Y2 services and downloads,
     * USB/dock accessories, and the battery row the host passthrough fills. */
    private static final List<String> HIDDEN =
            Arrays.asList("wifi", "bluetooth", "y2-radio", "y2-tvout", "usb-sync-charge",
                    "youtube-music", "power-off", "reprise-update", "ext-diag",
                    "extension-manager", "usb-debug", "iap-auth-bypass", "battery-percentage");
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

        /** staged (a change waits for a restart), update (a newer catalog
         * version is out), installed, or "-" when the drive lacks it.
         * Filled by computeStates on the catalog fetch thread. */
        public String state = "-";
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

    /** True when a catalog id is not meaningful on this non-Y2 host. */
    public static boolean isHiddenExtension(String id) {
        return id != null && HIDDEN.contains(id);
    }

    /** vPod's own extensions from repriseOS-extensions/packages/catalog-v1.json. */
    private static List<CatalogItem> fetchOwnExtensions(File drive) throws Exception {
        List<CatalogItem> out = new ArrayList<>();
        JSONObject root = new JSONObject(fetchText(OWN_CATALOG));
        JSONArray arr = root.optJSONArray("extensions");
        for (int i = 0; arr != null && i < arr.length(); i++) {
            JSONObject obj = arr.getJSONObject(i);
            String id = obj.optString("id", "");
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
                if (!url.startsWith("https://")) url = OWN_BASE + url;
                out.add(new CatalogItem(KIND_EXTENSION, id, obj.optString("name", id),
                        rel.optString("version", ""), obj.optString("author", "vPod"),
                        obj.optString("description", ""), url, "",
                        sha, pkg.optLong("size"), requiresFor(rel), present(drive, id)));
                break;
            }
        }
        return out;
    }

    /** Put an item in the list, letting a vPod-owned package replace a catalog copy. */
    private static void putExtension(List<CatalogItem> out, CatalogItem item) {
        for (int i = 0; i < out.size(); i++) {
            CatalogItem old = out.get(i);
            if (old.kind.equals(item.kind) && old.id.equals(item.id)) {
                out.set(i, item);
                return;
            }
        }
        out.add(item);
    }

    /** Extensions from the RepriseOS catalog and vPod's own package folder. */
    private static List<CatalogItem> fetchExtensions(File drive) throws Exception {
        List<CatalogItem> out = new ArrayList<>();
        Exception first = null;
        try {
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
        } catch (Exception e) {
            first = e;
        }
        try {
            for (CatalogItem item : fetchOwnExtensions(drive)) putExtension(out, item);
        } catch (Exception e) {
            if (first == null && out.isEmpty()) first = e;
        }
        if (out.isEmpty() && first != null) throw first;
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
        return fetchCatalog(drive, false);
    }

    /**
     * Fetch the catalog. {@code homebrewGamesOnly} is the store vPod Play
     * list (docs/BUNDLING.md): RepriseOS homebrew games only, no click-wheel
     * archive rows and no extensions; click-wheel games come from a file.
     */
    public static List<CatalogItem> fetchCatalog(File drive, boolean homebrewGamesOnly) throws Exception {
        List<CatalogItem> out = new ArrayList<>();
        Exception first = null;
        if (!homebrewGamesOnly) {
            try {
                out.addAll(fetchExtensions(drive));
            } catch (Exception e) {
                first = e;
            }
        }
        for (CatalogItem it : fetchHomebrew(drive)) {
            if (!homebrewGamesOnly || KIND_GAME.equals(it.kind)) out.add(it);
        }
        if (!homebrewGamesOnly) out.addAll(fetchClickwheel(drive));
        if (out.isEmpty() && first != null) throw first;
        if (out.isEmpty()) throw new IOException("The catalog is empty. Check the network connection.");
        computeStates(drive, out);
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
        install(item, all, drive, new HashSet<String>(), null);
    }

    /** Install with live progress (docs/INSTALL-PROGRESS.md); the listener
     * may be null to install silently. */
    public static void install(CatalogItem item, List<CatalogItem> all, File drive,
                               ProgressListener listener) throws Exception {
        install(item, all, drive, new HashSet<String>(), listener);
    }

    private static void install(CatalogItem item, List<CatalogItem> all, File drive,
                                Set<String> seen) throws Exception {
        install(item, all, drive, seen, null);
    }

    private static void install(CatalogItem item, List<CatalogItem> all, File drive,
                                Set<String> seen, ProgressListener listener) throws Exception {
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
            install(dep, all, drive, seen, listener);
        }
        File pending = DriveSetup.pending(drive);
        if (!pending.isDirectory() && !pending.mkdirs()) throw new IOException("Cannot create " + pending);
        if (KIND_EXTENSION.equals(item.kind)) {
            File dst = new File(pending, item.id + ".rvx");
            download(item, dst, false, item.url, listener);
        } else {
            File dst = new File(pending, item.id + "." + item.kind + ".zip");
            boolean ok = false;
            Exception last = null;
            List<String> urls = new ArrayList<>();
            urls.add(item.url);
            if (item.mediaUrl != null && !item.mediaUrl.isEmpty()) urls.add(item.mediaUrl);
            for (String url : urls) {
                try {
                    download(item, dst, true, url, listener);
                    ok = true;
                    break;
                } catch (Exception e) {
                    last = e;
                }
            }
            if (!ok) throw last != null ? last : new IOException("Download failed for " + item.name);
        }
    }

    /** Live install progress (docs/INSTALL-PROGRESS.md): the same fields the
     * desktop hosts read from the progress file. */
    public interface ProgressListener {
        void onProgress(String phase, int percent, long bytesDone,
                        long bytesTotal, int etaSeconds);
    }

    /** Download to dst through a .part file and verify size and checksum.
     * With a listener, every read reports the shared record's fields
     * (docs/INSTALL-PROGRESS.md); the DOWNLOADING slice is byte-proportional
     * inside 5..55, as on the desktop tools. */
    private static void download(CatalogItem item, File dst, boolean zip, String url,
                                 ProgressListener listener) throws IOException {
        VpodInstallProgress.Tracker tracker = listener == null ? null
                : new VpodInstallProgress.Tracker((phase, percent, bytesDone, bytesTotal, eta) ->
                        listener.onProgress(phase, percent, bytesDone, bytesTotal, eta));
        File part = new File(dst.getParentFile(), dst.getName() + ".part");
        part.delete();
        HttpURLConnection conn = open(url);
        try {
            if (tracker != null) {
                long total = conn.getContentLength();
                tracker.begin(total);
            }
            try (InputStream in = conn.getInputStream();
                 FileOutputStream out = new FileOutputStream(part)) {
                byte[] buf = new byte[32768];
                int n;
                long total = 0;
                while ((n = in.read(buf)) != -1) {
                    out.write(buf, 0, n);
                    total += n;
                    if (tracker != null) tracker.chunk(n);
                    // A Git LFS pointer is tiny; only zips can be pointers.
                    if (!zip && item.size > 0 && total > item.size + 1024) {
                        throw new IOException("Package is larger than the catalog says");
                    }
                }
            }
        } finally {
            conn.disconnect();
        }
        if (tracker != null) tracker.mark("VERIFYING", 55);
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
            if (tracker != null) tracker.mark("STAGED", 75);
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

    /**
     * Fill each item's state the way the other hosts' catalog tool does
     * (vpod-install-ctl's update rule): staged while a change waits for a
     * restart, update when the drive holds an older copy than the catalog —
     * for an extension the installed .rvx bytes hash differently, for a game
     * or app the installed Manifest.plist Version differs — otherwise
     * installed, or "-" when the drive does not have the item.
     */
    public static void computeStates(File drive, List<CatalogItem> items) {
        for (CatalogItem it : items) {
            if (pendingChange(drive, it)) {
                it.state = "staged";
            } else if (!it.installed) {
                it.state = "-";
            } else if (KIND_EXTENSION.equals(it.kind)) {
                it.state = extensionDiffers(drive, it) ? "update" : "installed";
            } else {
                it.state = versionDiffers(drive, it) ? "update" : "installed";
            }
        }
    }

    /** True when the catalog's extension bytes differ from the installed .rvx. */
    private static boolean extensionDiffers(File drive, CatalogItem it) {
        if (it.sha256 == null || it.sha256.isEmpty()) return false;
        File rvx = new File(drive, "Reprise/Extensions/" + it.id + ".rvx");
        if (!rvx.isFile()) return false;
        try {
            return !it.sha256.equalsIgnoreCase(DriveSetup.sha256(rvx));
        } catch (Exception e) {
            return false;
        }
    }

    /** True when the catalog's game/app Version differs from the installed one. */
    private static boolean versionDiffers(File drive, CatalogItem it) {
        if (it.version == null || it.version.isEmpty()) return false;
        String group = KIND_APP.equals(it.kind) ? "Apps" : "Games";
        File manifest = new File(drive, "Reprise/" + group + "/" + it.id + "/Manifest.plist");
        if (!manifest.isFile()) return false;
        try (FileInputStream in = new FileInputStream(manifest)) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) != -1) bytes.write(buf, 0, n);
            String have = dictString(plistDict(bytes.toByteArray()), "Version");
            return have != null && !have.trim().isEmpty() && !have.trim().equals(it.version.trim());
        } catch (Exception e) {
            return false;
        }
    }

    // ---- Games > Install from File… (local unencrypted zip or .ipg) ----

    /** A local zip or .ipg game bundle checked before it is staged. */
    public static final class LocalBundle {
        public final String kind, id, name, version;
        LocalBundle(String kind, String id, String name, String version) {
            this.kind = kind; this.id = id; this.name = name; this.version = version;
        }
    }

    private static final long MAX_ZIP = 128L << 20;
    private static final long MAX_EXPANDED = 256L << 20;
    private static final int MAX_ENTRIES = 4096;

    private static boolean safeMember(String raw) {
        for (String part : raw.replace('\\', '/').split("/", -1)) {
            if (part.isEmpty() || part.equals(".") || part.equals("..")) return false;
            if (part.endsWith(" ") || part.endsWith(".")) return false;
            for (int i = 0; i < part.length(); i++) {
                char c = part.charAt(i);
                if (c < 32 || c == 127 || "\\:*?\"<>|".indexOf(c) >= 0) return false;
            }
            String stem = part.split("\\.", 2)[0].toUpperCase(Locale.ROOT);
            if (stem.equals("CON") || stem.equals("NUL") || stem.equals("PRN") || stem.equals("AUX"))
                return false;
            if (stem.length() == 4 && (stem.startsWith("COM") || stem.startsWith("LPT"))
                    && Character.isDigit(stem.charAt(3))) return false;
        }
        return true;
    }

    private static org.w3c.dom.Element plistDict(byte[] bytes) throws IOException {
        try {
            javax.xml.parsers.DocumentBuilderFactory f = javax.xml.parsers.DocumentBuilderFactory.newInstance();
            f.setFeature("http://xml.org/sax/features/external-general-entities", false);
            f.setFeature("http://xml.org/sax/features/external-parameter-entities", false);
            org.w3c.dom.Document doc = f.newDocumentBuilder().parse(new java.io.ByteArrayInputStream(bytes));
            for (org.w3c.dom.Node n = doc.getDocumentElement().getFirstChild(); n != null; n = n.getNextSibling()) {
                if (n.getNodeType() == org.w3c.dom.Node.ELEMENT_NODE
                        && ((org.w3c.dom.Element) n).getTagName().equals("dict"))
                    return (org.w3c.dom.Element) n;
            }
        } catch (Exception e) {
            throw new IOException("That game's Manifest.plist cannot be read.");
        }
        throw new IOException("That game's Manifest.plist cannot be read.");
    }

    private static List<org.w3c.dom.Element> elementChildren(org.w3c.dom.Node parent) {
        List<org.w3c.dom.Element> out = new ArrayList<>();
        for (org.w3c.dom.Node n = parent.getFirstChild(); n != null; n = n.getNextSibling())
            if (n.getNodeType() == org.w3c.dom.Node.ELEMENT_NODE) out.add((org.w3c.dom.Element) n);
        return out;
    }

    private static org.w3c.dom.Element dictValueElement(org.w3c.dom.Element dict, String key) {
        List<org.w3c.dom.Element> kids = elementChildren(dict);
        for (int i = 0; i + 1 < kids.size(); i++) {
            if (kids.get(i).getTagName().equals("key") && kids.get(i).getTextContent().equals(key))
                return kids.get(i + 1);
        }
        return null;
    }

    private static String dictString(org.w3c.dom.Element dict, String key) {
        org.w3c.dom.Element v = dictValueElement(dict, key);
        return v == null ? null : v.getTextContent().trim();
    }

    private static String manifestName(org.w3c.dom.Element dict) {
        for (String key : new String[]{"Name", "name", "CFBundleDisplayName", "CFBundleName"}) {
            String v = dictString(dict, key);
            if (v != null && !v.isEmpty()) return v;
        }
        return "";
    }

    private static String safeIdFrom(String text) {
        String s = text.replaceAll("[^A-Za-z0-9._-]", "_");
        if (s.isEmpty() || s.equals(".") || s.equals("..") || s.length() > 48) return "";
        return s;
    }

    private static String tagOf(org.w3c.dom.Element e) {
        return e == null ? "" : e.getTagName();
    }

    private static byte[] readEntry(java.util.zip.ZipFile zf, java.util.zip.ZipEntry e) throws IOException {
        try (InputStream in = zf.getInputStream(e);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[32768];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            return out.toByteArray();
        }
    }

    private static final String ENCRYPTED =
            "That game is encrypted. Only unencrypted zip and .ipg bundles can be installed from a file.";

    /**
     * Check a local zip or .ipg game bundle the way the RepriseOS homebrew
     * installer accepts a package: a homebrew package (Reprise/Games|Apps/<id>
     * with GUID, Version and the exact Files list) or an unencrypted
     * click-wheel bundle (platform 3 executable, no DRM, no .sinf).
     */
    public static LocalBundle inspectLocalGame(File file) throws IOException {
        if (file == null || !file.isFile()) throw new IOException("File not found.");
        if (file.length() > MAX_ZIP) throw new IOException("That file is larger than 128 MB.");
        File unwrapDir = new File(file.getParentFile() != null ? file.getParentFile() : new File("."),
                ".vpod-unwrap-" + System.nanoTime());
        File payloadFile = DriveSetup.unwrapNestedZipIfNeeded(file, unwrapDir);
        boolean unwrapped = !payloadFile.equals(file);
        try (java.util.zip.ZipFile zf = new java.util.zip.ZipFile(payloadFile)) {
            int count = 0;
            long expanded = 0;
            java.util.Map<String, Long> files = new java.util.LinkedHashMap<>();
            java.util.Set<String> seen = new java.util.HashSet<>();
            java.util.Enumeration<? extends java.util.zip.ZipEntry> en = zf.entries();
            while (en.hasMoreElements()) {
                java.util.zip.ZipEntry e = en.nextElement();
                String raw = e.getName().replace('\\', '/');
                if (raw.endsWith("/")) raw = raw.substring(0, raw.length() - 1);
                if (raw.isEmpty()) continue;
                count++;
                if (count > MAX_ENTRIES) throw new IOException("That file has too many files inside it.");
                if (!safeMember(raw)) throw new IOException("That file has an unsafe path inside it.");
                expanded += Math.max(e.getSize(), 0);
                if (expanded > MAX_EXPANDED) throw new IOException("That file unpacks to more than 256 MB.");
                String low = raw.toLowerCase(Locale.ROOT);
                if (!seen.add(low)) throw new IOException("That file holds two files with the same name.");
                String base = raw.contains("/") ? raw.substring(raw.lastIndexOf('/') + 1) : raw;
                if (base.toLowerCase(Locale.ROOT).endsWith(".sinf")
                        || base.toLowerCase(Locale.ROOT).equals("manifest.plist.p7b"))
                    throw new IOException(ENCRYPTED);
                if (!e.isDirectory()) files.put(raw, e.getSize());
            }
            java.util.Set<String> roots = new java.util.HashSet<>();
            boolean packageShape = true;
            for (String f : files.keySet()) {
                String[] parts = f.split("/", -1);
                if (parts.length < 3 || !parts[0].equals("Reprise")
                        || !(parts[1].equals("Games") || parts[1].equals("Apps"))) {
                    packageShape = false;
                    break;
                }
                roots.add(parts[1] + "/" + parts[2]);
            }
            if (packageShape && roots.size() == 1) {
                String root = roots.iterator().next();
                int slash = root.indexOf('/');
                String group = root.substring(0, slash), id = root.substring(slash + 1);
                if (!safeId(id)) throw new IOException("That package's name is not a valid game id.");
                String manifestRel = "Reprise/" + group + "/" + id + "/Manifest.plist";
                java.util.zip.ZipEntry me = zf.getEntry(manifestRel);
                if (me == null) throw new IOException("That package has no Manifest.plist.");
                org.w3c.dom.Element dict = plistDict(readEntry(zf, me));
                if ("true".equals(tagOf(dictValueElement(dict, "DRM")))) throw new IOException(ENCRYPTED);
                String guid = dictString(dict, "GUID");
                String version = dictString(dict, "Version");
                org.w3c.dom.Element listed = dictValueElement(dict, "Files");
                if (guid == null || !guid.equals(id) || version == null || version.isEmpty()
                        || listed == null || !listed.getTagName().equals("array"))
                    throw new IOException("That package does not match its Manifest.plist.");
                String prefix = "Reprise/" + group + "/" + id + "/";
                java.util.Map<String, Long> actual = new java.util.HashMap<>();
                for (java.util.Map.Entry<String, Long> fe : files.entrySet()) {
                    if (fe.getKey().equals(manifestRel)) continue;
                    actual.put(fe.getKey().substring(prefix.length()).toLowerCase(Locale.ROOT), fe.getValue());
                }
                java.util.Map<String, Long> want = new java.util.HashMap<>();
                for (org.w3c.dom.Element fe : elementChildren(listed)) {
                    if (!fe.getTagName().equals("dict"))
                        throw new IOException("That package does not match its Manifest.plist.");
                    String p = dictString(fe, "Path");
                    String size = dictString(fe, "Size");
                    if (p == null || p.isEmpty() || !safeMember(p))
                        throw new IOException("That package does not match its Manifest.plist.");
                    long n = 0;
                    try { n = Long.parseLong(size == null ? "0" : size.trim()); } catch (Exception ignored) { }
                    want.put(p.toLowerCase(Locale.ROOT), n);
                }
                if (!actual.equals(want)) throw new IOException("That package does not match its Manifest.plist.");
                String kind = group.equals("Games") ? KIND_GAME : KIND_APP;
                String name = manifestName(dict);
                return new LocalBundle(kind, id, name.isEmpty() ? id : name, version);
            }
            String manifestRel = null;
            for (String f : files.keySet()) {
                String base = f.contains("/") ? f.substring(f.lastIndexOf('/') + 1) : f;
                if (base.equalsIgnoreCase("Manifest.plist")
                        && (manifestRel == null || f.length() < manifestRel.length()))
                    manifestRel = f;
            }
            if (manifestRel == null)
                throw new IOException("No Manifest.plist found. That file is not a game bundle.");
            String bundle = manifestRel.contains("/")
                    ? manifestRel.substring(0, manifestRel.lastIndexOf('/')) : "";
            if (bundle.contains("/")) throw new IOException("That file is not a game bundle.");
            if (!bundle.isEmpty()) {
                for (String f : files.keySet())
                    if (!f.startsWith(bundle + "/")) throw new IOException("That file is not a game bundle.");
            }
            org.w3c.dom.Element dict = plistDict(readEntry(zf, zf.getEntry(manifestRel)));
            if ("true".equals(tagOf(dictValueElement(dict, "DRM")))) throw new IOException(ENCRYPTED);
            org.w3c.dom.Element classic = null;
            org.w3c.dom.Element platforms = dictValueElement(dict, "Platforms");
            if (platforms != null && platforms.getTagName().equals("array")) {
                for (org.w3c.dom.Element p : elementChildren(platforms)) {
                    if (p.getTagName().equals("dict") && "3".equals(dictString(p, "PlatformID"))) {
                        classic = p;
                        break;
                    }
                }
            } else if ("3".equals(dictString(dict, "PlatformID"))) {
                classic = dict;
            }
            String exe = classic == null ? null : dictString(classic, "ExecutablePath");
            if (exe == null || exe.isEmpty()) exe = dictString(dict, "ExecutablePath");
            if (classic == null || exe == null || exe.isEmpty())
                throw new IOException("That game bundle has no iPod classic executable.");
            String exeRel = bundle.isEmpty() ? exe : bundle + "/" + exe;
            if (!files.containsKey(exeRel)) throw new IOException("That game bundle is missing its executable.");
            String guid = dictString(dict, "GUID");
            String id = guid == null ? "" : safeIdFrom(guid);
            if (id.isEmpty()) {
                String stem = file.getName();
                int dot = stem.lastIndexOf('.');
                if (dot > 0) stem = stem.substring(0, dot);
                id = safeIdFrom(stem);
                if (id.isEmpty()) id = "game";
            }
            String name = manifestName(dict);
            String version = dictString(dict, "Version");
            return new LocalBundle(KIND_CLICKWHEEL, id, name.isEmpty() ? file.getName() : name,
                    version == null || version.isEmpty() ? "1.0" : version);
        } catch (java.util.zip.ZipException e) {
            throw new IOException("That file is not a zip or .ipg game bundle.");
        } finally {
            if (unwrapped) {
                payloadFile.delete();
                unwrapDir.delete();
            }
        }
    }

    /** Stage a checked local zip or .ipg game bundle for the next start. */
    public static LocalBundle installLocalGame(File drive, File file) throws IOException {
        LocalBundle bundle = inspectLocalGame(file);
        File pending = DriveSetup.pending(drive);
        if (!pending.isDirectory() && !pending.mkdirs()) throw new IOException("Cannot create " + pending);
        File unwrapDir = new File(pending, ".unwrap-" + System.nanoTime());
        File source = DriveSetup.unwrapNestedZipIfNeeded(file, unwrapDir);
        boolean unwrapped = !source.equals(file);
        File dst = new File(pending, bundle.id + "." + bundle.kind + ".zip");
        File part = new File(pending, dst.getName() + ".part");
        try (InputStream in = new FileInputStream(source); FileOutputStream out = new FileOutputStream(part)) {
            byte[] buf = new byte[32768];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
        } catch (IOException e) {
            part.delete();
            throw new IOException("Could not read that file.");
        } finally {
            if (unwrapped) {
                source.delete();
                unwrapDir.delete();
            }
        }
        if (dst.exists()) dst.delete();
        if (!part.renameTo(dst)) { part.delete(); throw new IOException("Cannot write " + dst); }
        return bundle;
    }
}
