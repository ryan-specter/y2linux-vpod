package org.vpod.classic;

import org.w3c.dom.Document;
import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.w3c.dom.NodeList;

import javax.xml.parsers.DocumentBuilderFactory;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * vPod Play's game shelf model. It reads what is already on the vPod drive:
 * each game folder under Reprise/Games has a Manifest.plist, usually an
 * iTunesMetaData record (publisher and release date) and iTunesArtwork.
 * The shelf shows what those files carry; nothing is downloaded to describe a
 * game. Launching uses the same play-launcher request file as macOS and Web:
 * Reprise/Data/Extensions/play-launcher/request holds one game folder id.
 */
final class VpodPlay {
    static final String LAUNCHER_ID = "play-launcher";
    static final String REQUEST_PATH = "Reprise/Data/Extensions/play-launcher/request";
    static final String STATUS_PATH = "Reprise/Data/Extensions/play-launcher/status";
    static final String USB_DEBUG_DIR = "Reprise/Data/Extensions/usb-debug/.settings";
    private static final int MAX_TEXT = 2 * 1024 * 1024;

    static final class Game {
        final String id;
        final String name;
        final String version;
        final String publisher;
        final String released;
        final String description;
        final String iconPath;

        Game(String id, String name, String version, String publisher,
             String released, String description, String iconPath) {
            this.id = id;
            this.name = name;
            this.version = version;
            this.publisher = publisher;
            this.released = released;
            this.description = description;
            this.iconPath = iconPath;
        }
    }

    private VpodPlay() {}

    /** Installed games under Reprise/Games that carry a readable Manifest.plist. */
    static List<Game> scan(File drive) {
        List<Game> out = new ArrayList<>();
        if (drive == null) return out;
        File games = new File(drive, "Reprise/Games");
        File[] folders = games.listFiles();
        if (folders == null) return out;
        for (File folder : folders) {
            if (!folder.isDirectory()) continue;
            String id = folder.getName();
            if (!safeId(id)) continue;
            File manifest = new File(folder, "Manifest.plist");
            if (!manifest.isFile()) continue;
            Map<String, String> plist = readPlist(manifest);
            String folderName = id;
            String name = first(plist.get("Name"), plist.get("CFBundleDisplayName"),
                    plist.get("CFBundleName"), folderName);
            String version = first(plist.get("Version"), "");
            Map<String, String> meta = new HashMap<>();
            File metadata = new File(folder, "iTunesMetaData");
            if (metadata.isFile()) {
                byte[] data = readLimited(metadata, MAX_TEXT);
                if (data != null) meta = readItunesMetaData(data);
            }
            String title = first(meta.get("\u00A9nam"), name);
            String publisher = first(meta.get("aART"), meta.get("\u00A9ART"),
                    meta.get("artist"), meta.get("developer"), "");
            String released = first(meta.get("\u00A9day"), "");
            if (released.length() > 10) released = released.substring(0, 10);
            String description = first(meta.get("desc"), meta.get("\u00A9cmt"),
                    meta.get("ldes"), meta.get("\u00A9des"), meta.get("description"), "");
            if (description.isEmpty()) {
                description = publisher.isEmpty()
                        ? "Click-wheel game."
                        : "Click-wheel game by " + publisher
                        + (released.isEmpty() ? "." : " (" + released + ").");
            }
            File art = new File(folder, "iTunesArtwork");
            String icon = art.isFile() ? art.getAbsolutePath() : findImage(folder, 0);
            out.add(new Game(id, title, version, publisher, released, description, icon));
        }
        Collections.sort(out, new Comparator<Game>() {
            @Override public int compare(Game a, Game b) {
                return a.name.compareToIgnoreCase(b.name);
            }
        });
        return out;
    }

    static boolean safeId(String id) {
        if (id == null || id.isEmpty() || id.length() >= 96) return false;
        if (id.startsWith(".") || id.contains("/") || id.contains("\\")) return false;
        for (int i = 0; i < id.length(); i++) {
            char c = id.charAt(i);
            if (c < 32 || c == 127) return false;
        }
        return true;
    }

    /** Seed exact 6-byte usb-debug settings so Play boots with USB debug on. */
    static void seedUsbDebug(File drive) throws IOException {
        if (drive == null) return;
        File dir = new File(drive, USB_DEBUG_DIR);
        if (!dir.isDirectory() && !dir.mkdirs()) {
            throw new IOException("Cannot create usb-debug settings folder.");
        }
        byte[] on = new byte[] { 0x01, 0x04, 0x01, 0x00, 0x00, 0x00 };
        byte[] off = new byte[] { 0x01, 0x04, 0x00, 0x00, 0x00, 0x00 };
        try (FileOutputStream out = new FileOutputStream(new File(dir, "0003"))) {
            out.write(on);
        }
        try (FileOutputStream out = new FileOutputStream(new File(dir, "0002"))) {
            out.write(off);
        }
    }

    /** Stage the launch request the play-launcher extension consumes at boot. */
    static void stageRequest(File drive, String id) throws IOException {
        if (drive == null) throw new IOException("The vPod drive is not ready.");
        if (!safeId(id)) throw new IOException("That game id is not valid.");
        File file = new File(drive, REQUEST_PATH);
        File dir = file.getParentFile();
        if (dir == null || (!dir.isDirectory() && !dir.mkdirs()))
            throw new IOException("Cannot create the play-launcher folder.");
        byte[] bytes = (id + "\n").getBytes(StandardCharsets.UTF_8);
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(bytes);
        }
        new File(drive, STATUS_PATH).delete();
        seedUsbDebug(drive);
    }

    static void clearRequest(File drive) {
        if (drive == null) return;
        new File(drive, REQUEST_PATH).delete();
        new File(drive, STATUS_PATH).delete();
    }

    private static String first(String... values) {
        for (String v : values) {
            if (v != null && !v.trim().isEmpty()) return v.trim();
        }
        return "";
    }

    private static String findImage(File dir, int depth) {
        if (dir == null || depth > 2) return null;
        File[] files = dir.listFiles();
        if (files == null) return null;
        java.util.Arrays.sort(files, new Comparator<File>() {
            @Override public int compare(File a, File b) { return a.getName().compareTo(b.getName()); }
        });
        for (File f : files) {
            if (!f.isFile()) continue;
            String n = f.getName().toLowerCase(Locale.ROOT);
            if (n.endsWith(".png") || n.endsWith(".jpg") || n.endsWith(".jpeg")) {
                return f.getAbsolutePath();
            }
        }
        for (File f : files) {
            if (f.isDirectory()) {
                String found = findImage(f, depth + 1);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static Map<String, String> readPlist(File file) {
        Map<String, String> out = new HashMap<>();
        byte[] data = readLimited(file, MAX_TEXT);
        if (data == null) return out;
        try {
            DocumentBuilderFactory f = DocumentBuilderFactory.newInstance();
            f.setFeature("http://xml.org/sax/features/external-general-entities", false);
            f.setFeature("http://xml.org/sax/features/external-parameter-entities", false);
            Document doc = f.newDocumentBuilder().parse(new ByteArrayInputStream(data));
            Element dict = null;
            NodeList all = doc.getElementsByTagName("dict");
            if (all.getLength() > 0 && all.item(0) instanceof Element)
                dict = (Element) all.item(0);
            if (dict == null) return out;
            List<Element> kids = children(dict);
            for (int i = 0; i + 1 < kids.size(); i++) {
                Element key = kids.get(i);
                if (!"key".equals(key.getTagName())) continue;
                Element val = kids.get(i + 1);
                String tag = val.getTagName();
                if (tag.equals("string") || tag.equals("integer") || tag.equals("real")) {
                    out.put(key.getTextContent(), val.getTextContent());
                }
                i++;
            }
        } catch (Exception ignored) { }
        return out;
    }

    private static List<Element> children(Node parent) {
        List<Element> out = new ArrayList<>();
        for (Node n = parent.getFirstChild(); n != null; n = n.getNextSibling()) {
            if (n.getNodeType() == Node.ELEMENT_NODE) out.add((Element) n);
        }
        return out;
    }

    /** The UTF-8 text fields of an iTunesMetaData MP4: meta > ilst > key > data. */
    static Map<String, String> readItunesMetaData(byte[] data) {
        Map<String, String> out = new HashMap<>();
        if (data == null) return out;
        ByteBuffer buf = ByteBuffer.wrap(data).order(ByteOrder.BIG_ENDIAN);
        for (int[] meta : atoms(buf, 0, data.length)) {
            if (!"meta".equals(fourcc(buf, meta[0])))
                continue;
            for (int[] ilst : atoms(buf, meta[1] + 4, meta[2])) {
                if (!"ilst".equals(fourcc(buf, ilst[0])))
                    continue;
                for (int[] key : atoms(buf, ilst[1], ilst[2])) {
                    String name = fourcc(buf, key[0]);
                    for (int[] d : atoms(buf, key[1], key[2])) {
                        if (!"data".equals(fourcc(buf, d[0]))) continue;
                        // A data atom body starts with type (1 = UTF-8) and language.
                        if (d[1] + 8 > d[2]) continue;
                        if (buf.get(d[1] + 1) != 0 || buf.get(d[1] + 2) != 0 || buf.get(d[1] + 3) != 1)
                            continue;
                        byte[] text = new byte[d[2] - (d[1] + 8)];
                        buf.position(d[1] + 8);
                        buf.get(text);
                        out.put(name, new String(text, StandardCharsets.UTF_8));
                    }
                }
            }
        }
        return out;
    }

    private static List<int[]> atoms(ByteBuffer buf, int start, int end) {
        List<int[]> out = new ArrayList<>();
        int limit = Math.min(end, buf.limit());
        int pos = start;
        while (pos + 8 <= limit) {
            long size = buf.getInt(pos) & 0xffffffffL;
            int body = pos + 8;
            int stop;
            if (size == 0) {
                stop = limit;
            } else {
                if (size < 8 || pos + size > limit) break;
                stop = pos + (int) size;
            }
            out.add(new int[] { pos, body, stop });
            pos = stop;
            if (size == 0) break;
        }
        return out;
    }

    private static String fourcc(ByteBuffer buf, int pos) {
        byte[] b = new byte[4];
        buf.position(pos + 4);
        buf.get(b);
        return new String(b, StandardCharsets.ISO_8859_1);
    }

    /** Remove saved data for a game without touching its bundle or Manifest.plist. */
    static int deleteSaves(File drive, String gameId) {
        if (drive == null || !safeId(gameId)) return 0;
        File[] dirs = new File[] {
                new File(drive, "Reprise/Data/Games/" + gameId),
                new File(drive, "Reprise/Games/" + gameId + "/Saves"),
                new File(drive, "Reprise/Games/" + gameId + "/saves")
        };
        int removed = 0;
        for (File dir : dirs) {
            if (!dir.isDirectory()) continue;
            File[] children = dir.listFiles();
            if (children == null) continue;
            for (File child : children) {
                removed += deleteTree(child);
            }
        }
        return removed;
    }

    private static int deleteTree(File f) {
        if (f == null || !f.exists()) return 0;
        int n = 0;
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) n += deleteTree(k);
        }
        return f.delete() ? n + 1 : n;
    }

    /** Fill missing developer/released/description from games/clickwheel-games/metadata.json. */
    static List<Game> enrichFromMetadataJson(List<Game> games, File metaJson) {
        if (games == null || games.isEmpty() || metaJson == null || !metaJson.isFile()) return games;
        byte[] raw = readLimited(metaJson, MAX_TEXT);
        if (raw == null) return games;
        String text = new String(raw, StandardCharsets.UTF_8);
        List<Game> out = new ArrayList<>(games.size());
        for (Game g : games) {
            String block = findJsonObject(text, g.id);
            if (block == null) { out.add(g); continue; }
            String pub = g.publisher;
            if (pub.isEmpty()) pub = first(jsonString(block, "developer"), jsonString(block, "publisher"), "");
            String rel = g.released;
            if (rel.isEmpty()) {
                rel = jsonString(block, "released");
                if (rel.length() > 10) rel = rel.substring(0, 10);
            }
            String desc = g.description;
            if (desc.startsWith("Click-wheel game")) {
                String d = jsonString(block, "description");
                if (!d.isEmpty()) desc = d;
            }
            out.add(new Game(g.id, g.name, g.version, pub, rel, desc, g.iconPath));
        }
        return out;
    }

    private static String findJsonObject(String json, String id) {
        String key = "\"" + id + "\"";
        int idx = json.indexOf(key);
        while (idx >= 0) {
            int start = json.lastIndexOf('{', idx);
            int end = json.indexOf('}', idx);
            if (start >= 0 && end > start) return json.substring(start, end + 1);
            idx = json.indexOf(key, idx + key.length());
        }
        return null;
    }

    private static String jsonString(String obj, String field) {
        String key = "\"" + field + "\"";
        int idx = obj.indexOf(key);
        if (idx < 0) return "";
        int colon = obj.indexOf(':', idx + key.length());
        if (colon < 0) return "";
        int q1 = obj.indexOf('"', colon + 1);
        if (q1 < 0) return "";
        StringBuilder sb = new StringBuilder();
        for (int i = q1 + 1; i < obj.length(); i++) {
            char ch = obj.charAt(i);
            if (ch == '\\' && i + 1 < obj.length()) { sb.append(obj.charAt(++i)); continue; }
            if (ch == '"') break;
            sb.append(ch);
        }
        return sb.toString();
    }

    private static byte[] readLimited(File file, int max) {
        FileInputStream in = null;
        try {
            in = new FileInputStream(file);
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) != -1) {
                out.write(buf, 0, n);
                if (out.size() > max) return null;
            }
            return out.toByteArray();
        } catch (IOException e) {
            return null;
        } finally {
            if (in != null) try { in.close(); } catch (IOException ignored) { }
        }
    }
}
