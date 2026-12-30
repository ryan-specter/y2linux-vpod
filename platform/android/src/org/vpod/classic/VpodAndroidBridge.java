package org.vpod.classic;

import android.content.Context;
import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * Native Android HTTPS bridge for YouTube Music and RepriseOS Get More Extensions.
 * Uses Android's built-in HttpURLConnection (TLS) with zero root or curl dependency.
 */
public final class VpodAndroidBridge {
    private static final String CATALOG_URL =
            "https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json";
    private static final String CATALOG_BASE =
            "https://raw.githubusercontent.com/RepriseOS/extensions/catalog/";
    private static final String YT_SEARCH_URL =
            "https://music.youtube.com/youtubei/v1/search?prettyPrint=false";

    public static final class CatalogItem {
        public final String id;
        public final String name;
        public final String version;
        public final String url;
        public final boolean installed;

        public CatalogItem(String id, String name, String version, String url, boolean installed) {
            this.id = id;
            this.name = name;
            this.version = version;
            this.url = url;
            this.installed = installed;
        }
    }

    private VpodAndroidBridge() {}

    private static String httpRequest(String urlStr, String method, String body, String contentType) throws Exception {
        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setRequestMethod(method);
        conn.setConnectTimeout(10000);
        conn.setReadTimeout(15000);
        conn.setRequestProperty("User-Agent", "vPod-Android/1.0");
        if (contentType != null) conn.setRequestProperty("Content-Type", contentType);
        if (body != null) {
            conn.setDoOutput(true);
            byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(bytes);
            }
        }
        int code = conn.getResponseCode();
        InputStream is = (code >= 200 && code < 300) ? conn.getInputStream() : conn.getErrorStream();
        if (is == null) throw new Exception("HTTP " + code);
        StringBuilder sb = new StringBuilder();
        try (BufferedReader br = new BufferedReader(new InputStreamReader(is, StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) sb.append(line).append('\n');
        } finally {
            conn.disconnect();
        }
        if (code < 200 || code >= 300) {
            throw new Exception("HTTP " + code + ": " + sb.toString().trim());
        }
        return sb.toString();
    }

    /** Fetch live RepriseOS extensions catalog directly over HTTPS. */
    public static List<CatalogItem> fetchExtensionCatalog(File extInstallDir) throws Exception {
        String raw = httpRequest(CATALOG_URL, "GET", null, null);
        JSONObject root = new JSONObject(raw);
        JSONArray arr = root.optJSONArray("extensions");
        if (arr == null) arr = root.optJSONArray("items");
        List<CatalogItem> out = new ArrayList<>();
        if (arr == null) return out;
        for (int i = 0; i < arr.length(); i++) {
            JSONObject obj = arr.optJSONObject(i);
            if (obj == null) continue;
            String id = obj.optString("id", "");
            if (id.isEmpty() || "battery-percentage".equals(id)) continue;
            String name = obj.optString("name", id);
            String ver = obj.optString("version", "");
            String dl = obj.optString("download_url", obj.optString("url", ""));
            if (!dl.isEmpty() && !dl.startsWith("http")) dl = CATALOG_BASE + dl;
            boolean installed = extInstallDir != null && new File(extInstallDir, id + ".rvx").isFile();
            out.add(new CatalogItem(id, name, ver, dl, installed));
        }
        return out;
    }

    /** Download one .rvx extension directly into <driveFolder>/Reprise/Extensions/. */
    public static File downloadExtension(CatalogItem item, File extInstallDir) throws Exception {
        if (item.url == null || item.url.isEmpty()) throw new Exception("No download URL for " + item.id);
        if (!extInstallDir.exists()) extInstallDir.mkdirs();
        File tmp = new File(extInstallDir, item.id + ".rvx.tmp");
        File dst = new File(extInstallDir, item.id + ".rvx");
        HttpURLConnection conn = (HttpURLConnection) new URL(item.url).openConnection();
        conn.setConnectTimeout(10000);
        conn.setReadTimeout(20000);
        conn.setRequestProperty("User-Agent", "vPod-Android/1.0");
        int code = conn.getResponseCode();
        if (code < 200 || code >= 300) {
            conn.disconnect();
            throw new Exception("HTTP " + code);
        }
        try (InputStream is = conn.getInputStream(); FileOutputStream fos = new FileOutputStream(tmp)) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = is.read(buf)) > 0) fos.write(buf, 0, n);
        } finally {
            conn.disconnect();
        }
        if (dst.exists()) dst.delete();
        if (!tmp.renameTo(dst)) throw new Exception("Could not save " + dst.getName());
        return dst;
    }

    /** Return saved YouTube Music state + quick search check (works without curl/root). */
    public static String youtubeStatusSummary(Context ctx) {
        File auth = new File(ctx.getFilesDir(), "youtube-auth.json");
        if (auth.isFile()) {
            try (FileInputStream fis = new FileInputStream(auth)) {
                byte[] b = new byte[(int) Math.min(auth.length(), 4096)];
                int n = fis.read(b);
                JSONObject j = new JSONObject(new String(b, 0, Math.max(0, n), StandardCharsets.UTF_8));
                String handle = j.optString("handle", j.optString("name", "Signed in"));
                return "YouTube Music: Signed in (" + handle + ")\n\n"
                        + "Downloads save into your vPod folder drive automatically.";
            } catch (Exception ignored) { }
        }
        return "YouTube Music (Android Native Bridge)\n\n"
                + "Status: Ready (not signed in)\n"
                + "Tap 'Search YouTube Music' to test live InnerTube search right now, "
                + "or use RepriseOS Extras > Apps > YouTube Music inside the iPod.";
    }

    /** Live YouTube Music InnerTube search test over Android HTTPS. */
    public static String youtubeSearch(String query) throws Exception {
        String payload = "{\"context\":{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"1.20250101.01.00\"}},"
                + "\"query\":" + JSONObject.quote(query) + "}";
        String raw = httpRequest(YT_SEARCH_URL, "POST", payload, "application/json");
        // Extract first few track/video titles cleanly without pulling heavy parsers.
        StringBuilder out = new StringBuilder("Search results for \"" + query + "\":\n\n");
        int found = 0, idx = 0;
        while (found < 6 && (idx = raw.indexOf("\"videoId\":\"", idx)) >= 0) {
            idx += 11;
            int end = raw.indexOf('"', idx);
            if (end <= idx || end - idx > 16) continue;
            String vid = raw.substring(idx, end);
            if (out.indexOf(vid) >= 0) continue;
            out.append(++found).append(". https://music.youtube.com/watch?v=").append(vid).append('\n');
        }
        if (found == 0) out.append("Connected to YouTube Music (HTTP 200), no tracks parsed for query.");
        return out.toString();
    }
}
