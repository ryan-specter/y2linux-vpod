package org.vpod.classic;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.Charset;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Properties;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import javax.xml.parsers.DocumentBuilderFactory;
import javax.xml.transform.OutputKeys;
import javax.xml.transform.Transformer;
import javax.xml.transform.TransformerFactory;
import javax.xml.transform.dom.DOMSource;
import javax.xml.transform.stream.StreamResult;

import org.w3c.dom.Document;
import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.w3c.dom.NodeList;

/**
 * Prepares the files the guest boots from, the way the Y2 launcher does
 * (iridium-reprise-sync, iridium-profile). Plain Java so test-drive-setup.sh
 * can run it on a computer. Call only while no guest is running: the guest
 * owns the folder drive and writes its own view of it back.
 */
final class DriveSetup {
    private static final Charset UTF8 = Charset.forName("UTF-8");

    /** Opens one bundled file by its path inside the APK's assets. */
    interface Source {
        InputStream open(String name) throws IOException;
    }

    private DriveSetup() {}

    /** Lower-case hex SHA-256 of a file. */
    static String sha256(File file) throws IOException {
        try (InputStream in = new FileInputStream(file)) {
            return sha256(in);
        }
    }

    /** Lower-case hex SHA-256 of everything left in a stream. */
    static String sha256(InputStream in) throws IOException {
        MessageDigest hash;
        try {
            hash = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
        byte[] buf = new byte[32768];
        int n;
        while ((n = in.read(buf)) != -1) hash.update(buf, 0, n);
        StringBuilder value = new StringBuilder(64);
        for (byte b : hash.digest()) value.append(String.format(java.util.Locale.ROOT, "%02x", b & 0xff));
        return value.toString();
    }

    /** Copy a stream to out through a temporary file, so a failed copy leaves the old file. */
    static void copy(InputStream in, File out) throws IOException {
        try {
            File dir = out.getParentFile();
            if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("Cannot create " + dir);
            File tmp = new File(dir, out.getName() + ".new");
            try {
                try (OutputStream os = new FileOutputStream(tmp)) {
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = in.read(buf)) != -1) os.write(buf, 0, n);
                }
                if (!tmp.renameTo(out)) throw new IOException("Cannot write " + out);
            } finally {
                tmp.delete();
            }
        } finally {
            in.close();
        }
    }

    /** Make out equal to the bundled file; an unchanged file is not rewritten. */
    static void refresh(Source src, String name, File out) throws IOException {
        String want;
        try (InputStream in = src.open(name)) {
            want = sha256(in);
        }
        if (!out.isFile() || !want.equals(sha256(out))) copy(src.open(name), out);
    }

    /** Folder on the drive, hidden from the guest, for downloads applied at the next start. */
    static File pending(File drive) {
        return new File(stateDir(drive), "pending");
    }

    /** True when drive is the chosen folder itself, with metadata in .vpod-store. */
    static boolean isRootStore(File drive) {
        return drive != null && storeOwnedQuiet(storeDir(drive));
    }

    /** vPod's own state folder: .vpod-store for a root store, .vpod otherwise. */
    static File stateDir(File drive) {
        return isRootStore(drive) ? storeDir(drive) : new File(drive, ".vpod");
    }

    /** True when drive is a chosen vPod store (new root layout or legacy nested). */
    static boolean isStoreDrive(File drive) {
        if (isRootStore(drive)) return true;
        File p = drive == null ? null : drive.getParentFile();
        return p != null && ".vpod-store".equals(p.getName());
    }

    private static boolean storeOwnedQuiet(File store) {
        try {
            return store.isDirectory() && storeOwned(store);
        } catch (IOException e) {
            return false;
        }
    }

    // The storage contract (docs/STORAGE-UNIFIED.md): a place the user picked
    // holds vPod's own files in one folder it made, and nothing else there is
    // ever changed, moved or removed.

    static final String STORE_MAGIC = "vpod-store 1";

    static File storeDir(File location) {
        return new File(location, ".vpod-store");
    }

    static File storeDrive(File location) {
        return new File(storeDir(location), "drive");
    }

    private static File legacyDrive(File location) {
        File d = storeDrive(location);
        return d.isDirectory() ? d : null;
    }

    /** True when the folder carries vPod's marker: only vPod made it. */
    static boolean storeOwned(File store) throws IOException {
        File mark = new File(store, "vpod-owned");
        if (!mark.isFile()) return false;
        try (java.io.InputStream in = new FileInputStream(mark)) {
            byte[] want = (STORE_MAGIC + "\n").getBytes(UTF8);
            byte[] got = new byte[want.length];
            int n = 0;
            while (n < got.length) {
                int r = in.read(got, n, got.length - n);
                if (r < 0) return false;
                n += r;
            }
            return java.util.Arrays.equals(got, want);
        }
    }

    /** True when path stands in the tree as a symlink, junction or the like:
     * its own canonical path differs from its parent's canonical path plus
     * its name, which also catches a link whose target is missing. */
    static boolean isLink(File f) throws IOException {
        File parent = f.getParentFile();
        if (parent == null) return false;
        String want = new File(parent.getCanonicalFile(), f.getName()).getPath();
        return !f.getCanonicalPath().equals(want);
    }

    /**
     * Claim the store inside a place the user picked and return the path of
     * its drive folder. Creates only .vpod-store and what is in it; a
     * .vpod-store that vPod did not make, or a link standing in its place, is
     * refused with an IOException the UI shows as a sentence.
     */
    /** How a claim on this place would go right now: OK when claimStore
     * would take it, MISSING when the place is not there at all (card out,
     * folder deleted), FOREIGN when it holds a .vpod-store vPod did not
     * make, OTHER for every other refusal. Creates nothing. */
    enum ClaimFail { OK, MISSING, FOREIGN, OTHER }

    static ClaimFail claimOutcome(File location) {
        if (location == null || !location.exists()) return ClaimFail.MISSING;
        try {
            if (isLink(location) || !location.isDirectory()) return ClaimFail.OTHER;
            File store = storeDir(location);
            if (store.exists() && (isLink(store) || !store.isDirectory() || !storeOwned(store)))
                return ClaimFail.FOREIGN;
            return ClaimFail.OK;
        } catch (IOException e) {
            return ClaimFail.OTHER;
        }
    }

    static File claimStore(File location) throws IOException {
        if (location == null || !location.isDirectory())
            throw new IOException("That is not a folder: choose another place");
        if (isLink(location)) throw new IOException("Refusing a linked folder: choose another place");
        File store = storeDir(location);
        if (store.exists()) {
            if (isLink(store) || !store.isDirectory())
                throw new IOException(".vpod-store is not a folder vPod can use; choose another place");
            if (!storeOwned(store))
                throw new IOException(".vpod-store was not made by vPod; choose another place");
        } else {
            if (!store.mkdir()) throw new IOException("Cannot create " + store);
            File mark = new File(store, "vpod-owned");
            try {
                copy(new java.io.ByteArrayInputStream((STORE_MAGIC + "\n").getBytes(UTF8)), mark);
            } catch (IOException e) {
                store.delete();
                throw new IOException("Cannot mark the store in " + location);
            }
        }
        // Old installs keep their nested drive; new stores use the chosen
        // folder itself as the drive and keep metadata in .vpod-store.
        File legacy = legacyDrive(location);
        if (legacy != null) doubleCheck(legacy);
        return legacy != null ? legacy : location;
    }

    private static void doubleCheck(File drive) throws IOException {
        if (isLink(drive)) throw new IOException("Refusing a linked drive path");
        if (drive.exists() && !drive.isDirectory())
            throw new IOException("The drive folder is a file; choose another place");
    }

    /**
     * True when the drive holds real content — a library database with tracks
     * or anything at all in its media folders — rather than the empty folders
     * vPod seeds. Drives the keep-or-fresh question during onboarding.
     */
    static boolean driveHasContent(File drive) {
        File db = new File(drive, "iPod_Control/iTunes/iTunesDB");
        if (db.isFile() && db.length() > 0) return true;
        File music = new File(drive, "Music");
        File[] files = music.listFiles();
        if (files != null) {
            for (File f : files) if (f.isFile() && f.length() > 0) return true;
        }
        for (String dir : new String[]{"Recordings", "Photos"}) {
            File[] more = new File(drive, dir).listFiles();
            if (more != null) {
                for (File f : more) if (f.isFile() && f.length() > 0) return true;
            }
        }
        return false;
    }

    /**
     * Start fresh: remove the drive's files and leave it ready to seed again.
     * A root store's selected folder is the drive, so everything except the
     * .vpod-store marker is erased (including files added there); a legacy
     * nested .vpod-store/drive store empties only that nested folder and keeps
     * files beside it. Links anywhere inside are refused untouched.
     * Returns the number of items removed. Only call while no guest is
     * running: the guest owns the drive.
     */
    /** Back up .rockbox, .podbox, and .rockpod inside
     * <drive>/.vpod-store/backups/<UTC stamp>/ with backup.json.
     * Returns the created directory, or null if no fork folder existed. */
    static File backupRockboxForks(File drive) throws IOException {
        if (drive == null || !drive.isDirectory()) return null;
        String[] candidates = { ".rockbox", ".podbox", ".rockpod" };
        List<String> forks = new ArrayList<>();
        for (String name : candidates) {
            File f = new File(drive, name);
            if (f.isDirectory() && !isLink(f)) forks.add(name);
        }
        if (forks.isEmpty()) return null;
        java.text.SimpleDateFormat fmt =
                new java.text.SimpleDateFormat("yyyyMMdd'T'HHmmss'Z'", java.util.Locale.ROOT);
        fmt.setTimeZone(java.util.TimeZone.getTimeZone("UTC"));
        String stamp = fmt.format(new java.util.Date());
        File root = new File(storeDir(drive), "backups");
        File dest = new File(root, stamp);
        int suffix = 1;
        while (dest.exists()) {
            dest = new File(root, stamp + "-" + suffix);
            suffix++;
        }
        if (!dest.mkdirs()) throw new IOException("Cannot create " + dest);
        int totalFiles = 0;
        StringBuilder forkArr = new StringBuilder("[");
        for (int i = 0; i < forks.size(); i++) {
            String fork = forks.get(i);
            if (i > 0) forkArr.append(",");
            forkArr.append("\"").append(fork).append("\"");
            File target = new File(dest, fork);
            copyTree(new File(drive, fork), target);
            totalFiles += countFilesOnly(target);
        }
        forkArr.append("]");
        String json = "{\"files\":" + totalFiles + ",\"fork\":" + forkArr
                + ",\"timestamp\":\"" + stamp + "\"}\n";
        copy(new ByteArrayInputStream(json.getBytes(UTF8)), new File(dest, "backup.json"));
        return dest;
    }

    private static int countFilesOnly(File f) {
        if (f.isFile()) return 1;
        File[] children = f.listFiles();
        if (children == null) return 0;
        int n = 0;
        for (File c : children) n += countFilesOnly(c);
        return n;
    }

    static int startFresh(File drive, boolean appOwned) throws IOException {
        if (isLink(drive)) throw new IOException("Refusing a linked drive");
        boolean hadBackup = backupRockboxForks(drive) != null;
        File backups = new File(storeDir(drive), "backups");
        if (isRootStore(drive)) {
            // The chosen folder is the drive: empty its contents except the
            // store marker and fork backups, then remove vPod metadata.
            File[] files = drive.listFiles();
            if (files == null) throw new IOException("Cannot read " + drive);
            File store = storeDir(drive);
            File[] meta = store.listFiles();
            for (File f : files) if (!f.equals(store)) assertNoLinks(f);
            if (meta != null) for (File f : meta) {
                String nm = f.getName();
                if (!nm.equals("vpod-owned") && !nm.equals("backups")) assertNoLinks(f);
            }
            int n = 0;
            for (File f : files) {
                if (f.equals(store)) continue;
                n += f.isDirectory() ? countTree(f) : 1;
                deleteTree(f);
            }
            if (meta != null) for (File f : meta) {
                String nm = f.getName();
                if (nm.equals("vpod-owned") || nm.equals("backups")) continue;
                n += f.isDirectory() ? countTree(f) : 1;
                deleteTree(f);
            }
            return n;
        }
        File[] files = drive.listFiles();
        if (files == null) throw new IOException("Cannot read " + drive);
        File store = storeDir(drive);
        for (File f : files) {
            if (hadBackup && f.equals(store)) continue;
            assertNoLinks(f);
        }
        int n = 0;
        for (File f : files) {
            if (f.equals(store) && (hadBackup || backups.isDirectory())) {
                File[] meta = store.listFiles();
                if (meta != null) for (File m : meta) {
                    if (m.getName().equals("backups")) continue;
                    n += m.isDirectory() ? countTree(m) : 1;
                    deleteTree(m);
                }
                continue;
            }
            n += f.isDirectory() ? countTree(f) : 1;
            deleteTree(f);
        }
        if (!appOwned) {
            File manifest = new File(drive.getParentFile(), "library.manifest");
            if (manifest.isFile()) n++;
            deleteTree(manifest);
        }
        return n;
    }

    /** Files and folders under f, itself included. */
    private static int countTree(File f) {
        int n = 1;
        File[] files = f.listFiles();
        if (files != null) for (File c : files) n += c.isDirectory() ? countTree(c) : 1;
        return n;
    }

    /** Refuse any symlink anywhere below f before deleting a fresh target. */
    private static void assertNoLinks(File f) throws IOException {
        if (isLink(f)) throw new IOException("Refusing a link inside the drive: " + f.getName());
        File[] files = f.listFiles();
        if (files != null) for (File c : files) assertNoLinks(c);
    }

    /** Remove a file or a whole folder; folders come down leaf-first and a
     * link is unlinked itself, never followed outside the drive. */
    private static void deleteTree(File f) throws IOException {
        if (isLink(f)) {
            if (!f.delete() && (f.exists() || isLink(f))) throw new IOException("Cannot remove " + f);
            return;
        }
        File[] files = f.listFiles();
        if (files != null) for (File c : files) deleteTree(c);
        if (!f.delete() && f.exists()) throw new IOException("Cannot remove " + f);
    }

    /**
     * Move imported music from the staging folder into the drive's Music
     * folder. A file that already exists there is kept and its import dropped.
     */
    static void applyImports(File drive) throws IOException {
        moveTree(new File(pending(drive), "Music"), new File(drive, "Music"));
    }

    /**
     * Stage a calendar (.ics) file for the next start. The bytes are validated
     * and written through a temporary file into the hidden pending folder.
     */
    static void queueCalendar(File drive, String name, byte[] data) throws IOException {
        VpodIcs.validate(data);
        String safe = VpodIcs.safeName(name);
        File dir = new File(pending(drive), "Calendars");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("Cannot create " + dir);
        copy(new ByteArrayInputStream(data), new File(dir, safe));
    }

    /**
     * Move staged calendar files into <drive>/Calendars. A file of the same
     * name is replaced (a later sync updates vPod.ics; an import replaces its
     * own file). Only called while no guest is running.
     */
    static void applyCalendars(File drive) throws IOException {
        File from = new File(pending(drive), "Calendars");
        File[] files = from.listFiles();
        if (files == null) return;
        File to = new File(drive, "Calendars");
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("Cannot create " + to);
        Arrays.sort(files);
        IOException first = null;
        for (File f : files) {
            if (!f.isFile()) continue;
            String name = f.getName();
            if (name.startsWith(".") || !name.toLowerCase(java.util.Locale.ROOT).endsWith(".ics")) {
                f.delete();
                continue;
            }
            try {
                if (!VpodIcs.isSafeName(name)) throw new IOException("Unsafe calendar file name: " + name);
                File out = new File(to, name);
                if (out.exists() && !out.delete()) throw new IOException("Cannot replace " + out);
                if (!f.renameTo(out)) {
                    try (InputStream in = new FileInputStream(f)) {
                        copy(in, out);
                    }
                    if (!f.delete()) throw new IOException("Cannot remove " + f);
                }
            } catch (IOException e) {
                if (first == null) first = e;
            }
        }
        File[] left = from.listFiles();
        if (left == null || left.length == 0) from.delete();
        if (first != null) throw first;
    }

    /**
     * The name an imported media file gets on the drive: the ending in lower
     * case, because the Classic opens a track indexed as ".MP3" and stays at 0:00.
     */
    static String mediaName(String name) {
        int dot = name.lastIndexOf('.');
        return dot < 0 ? name : name.substring(0, dot) + name.substring(dot).toLowerCase(java.util.Locale.ROOT);
    }

    /** Merge the tree from into to, never replacing an existing file. */
    private static void moveTree(File from, File to) throws IOException {
        File[] files = from.listFiles();
        if (files == null) return;
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("Cannot create " + to);
        for (File f : files) {
            File out = new File(to, f.getName());
            if (f.isDirectory()) moveTree(f, out);
            else if (out.exists()) f.delete();
            else if (!f.renameTo(out)) throw new IOException("Cannot move " + f);
        }
        from.delete();
    }

    /** True when the file holds at least one non-zero byte, the Y2's test for valid Preferences. */
    private static boolean prefsValid(File f) throws IOException {
        if (!f.isFile()) return false;
        try (InputStream in = new FileInputStream(f)) {
            int b;
            while ((b = in.read()) != -1) if (b != 0) return true;
        }
        return false;
    }

    /**
     * Give the drive valid Preferences when it has none. A missing seed (store
     * build) leaves the drive alone and the guest asks for the language.
     */
    static void seedPreferences(Source src, File drive) throws IOException {
        File prefs = new File(drive, "iPod_Control/Device/Preferences");
        if (prefsValid(prefs)) return;
        InputStream in;
        try {
            in = src.open("Preferences.seed");
        } catch (IOException e) {
            return;
        }
        copy(in, prefs);
    }

    // ---- Get More catalog installs (games, click-wheel games, apps) ----

    /** Manifest keys the Classic OS can read. Unknown keys (Digest2, GameMode,
     * Supersede) make its reader lose its place, so they are dropped, as the
     * Y2 installer and macOS vpod-install-ctl do. */
    private static final Set<String> GAME_MANIFEST_KEYS = new HashSet<>(Arrays.asList(
            "BuildID", "BuildIdentifier", "DRM", "DRMLevel", "Digest", "ExecutablePath",
            "Files", "GUID", "HeapSize", "LaunchingArtwork", "LocalizedNames", "Name",
            "Path", "PlatformID", "PlatformVersion", "Platforms", "Size", "UserDataPath",
            "Verify", "Version"));

    /** Remove a file or a whole folder without reporting an error. */
    private static void rm(File f) {
        try {
            if (f.exists()) deleteTree(f);
        } catch (IOException ignored) { }
    }

    /** Extract a zip, refusing absolute paths, drive letters and .. escapes. */
    private static void unzip(File zip, File dir) throws IOException {
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("Cannot create " + dir);
        String base = dir.getCanonicalPath();
        try (ZipInputStream zin = new ZipInputStream(new FileInputStream(zip))) {
            ZipEntry e;
            while ((e = zin.getNextEntry()) != null) {
                String name = e.getName().replace('\\', '/');
                if (name.startsWith("/") || name.contains("..") || name.matches("^[A-Za-z]:.*"))
                    throw new IOException("Unsafe path in package: " + e.getName());
                File out = new File(dir, name);
                String can = out.getCanonicalPath();
                if (!can.equals(base) && !can.startsWith(base + File.separator))
                    throw new IOException("Unsafe path in package: " + e.getName());
                if (e.isDirectory()) {
                    if (!out.isDirectory() && !out.mkdirs()) throw new IOException("Cannot create " + out);
                    continue;
                }
                File parent = out.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs())
                    throw new IOException("Cannot create " + parent);
                try (OutputStream os = new FileOutputStream(out)) {
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = zin.read(buf)) != -1) os.write(buf, 0, n);
                }
            }
        }
    }

    private static void collectManifests(File dir, List<File> out) {
        File[] files = dir.listFiles();
        if (files == null) return;
        for (File f : files) {
            if (f.isDirectory()) collectManifests(f, out);
            else if (f.getName().equals("Manifest.plist")) out.add(f);
        }
    }

    /** Copy a folder tree into a new place. */
    private static void copyTree(File from, File to) throws IOException {
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("Cannot create " + to);
        File[] files = from.listFiles();
        if (files == null) return;
        for (File f : files) {
            File out = new File(to, f.getName());
            if (f.isDirectory()) copyTree(f, out);
            else copy(new FileInputStream(f), out);
        }
    }

    /** First element child of a node, or null. */
    private static Element elementChild(Node parent) {
        for (Node n = parent.getFirstChild(); n != null; n = n.getNextSibling()) {
            if (n.getNodeType() == Node.ELEMENT_NODE) return (Element) n;
        }
        return null;
    }

    private static List<Element> elementChildren(Node parent) {
        List<Element> out = new ArrayList<>();
        for (Node n = parent.getFirstChild(); n != null; n = n.getNextSibling()) {
            if (n.getNodeType() == Node.ELEMENT_NODE) out.add((Element) n);
        }
        return out;
    }

    /** Keep only readable plist keys, recurse into values, clear DRM and Verify. */
    private static void keepManifestValue(Element value) {
        String tag = value.getTagName();
        if (tag.equals("dict")) {
            keepManifestDict(value);
        } else if (tag.equals("array")) {
            for (Element child : elementChildren(value)) keepManifestValue(child);
        }
    }

    private static void keepManifestDict(Element dict) {
        List<Element> kids = elementChildren(dict);
        for (int i = 0; i < kids.size(); i++) {
            Element keyEl = kids.get(i);
            if (!keyEl.getTagName().equals("key")) continue;
            if (i + 1 >= kids.size()) break;
            Element val = kids.get(i + 1);
            String key = keyEl.getTextContent();
            if (!GAME_MANIFEST_KEYS.contains(key)) {
                dict.removeChild(keyEl);
                dict.removeChild(val);
                i++;
                continue;
            }
            if ((key.equals("DRM") || key.equals("Verify")) && val.getTagName().equals("true")) {
                Element f = dict.getOwnerDocument().createElement("false");
                dict.replaceChild(f, val);
            } else {
                keepManifestValue(val);
            }
            i++;
        }
    }

    private static String dictValue(Element dict, String key) {
        List<Element> kids = elementChildren(dict);
        for (int i = 0; i + 1 < kids.size(); i++) {
            Element k = kids.get(i);
            if (k.getTagName().equals("key") && k.getTextContent().equals(key)) {
                return kids.get(i + 1).getTextContent();
            }
        }
        return null;
    }

    /** Make Manifest.plist one the Classic OS can read and require platform 3. */
    private static void plainGameManifest(File manifest) throws IOException {
        try {
            DocumentBuilderFactory f = DocumentBuilderFactory.newInstance();
            f.setFeature("http://xml.org/sax/features/external-general-entities", false);
            f.setFeature("http://xml.org/sax/features/external-parameter-entities", false);
            Document doc = f.newDocumentBuilder().parse(manifest);
            Element dict = elementChild(doc.getDocumentElement());
            if (dict == null || !dict.getTagName().equals("dict"))
                throw new IOException("Manifest.plist is not a dictionary");
            keepManifestDict(dict);
            boolean classic = "3".equals(dictValue(dict, "PlatformID"));
            List<Element> kids = elementChildren(dict);
            for (int i = 0; !classic && i + 1 < kids.size(); i++) {
                if (kids.get(i).getTagName().equals("key")
                        && kids.get(i).getTextContent().equals("Platforms")) {
                    Element arr = kids.get(i + 1);
                    if (arr.getTagName().equals("array")) {
                        for (Element p : elementChildren(arr)) {
                            if (p.getTagName().equals("dict")
                                    && "3".equals(dictValue(p, "PlatformID"))) {
                                classic = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!classic) throw new IOException("no iPod classic (platform 3) executable");
            Transformer t = TransformerFactory.newInstance().newTransformer();
            t.setOutputProperty(OutputKeys.ENCODING, "UTF-8");
            t.setOutputProperty(OutputKeys.INDENT, "yes");
            t.setOutputProperty(OutputKeys.DOCTYPE_PUBLIC, "-//Apple//DTD PLIST 1.0//EN");
            t.setOutputProperty(OutputKeys.DOCTYPE_SYSTEM, "http://www.apple.com/DTDs/PropertyList-1.0.dtd");
            t.transform(new DOMSource(doc), new StreamResult(manifest));
        } catch (IOException e) {
            throw e;
        } catch (Exception e) {
            throw new IOException("Cannot read Manifest.plist: " + e.getMessage(), e);
        }
    }

    /** Delete DRM signatures and Finder droppings from a game folder. */
    private static void stripClickwheelFiles(File dir) {
        File[] files = dir.listFiles();
        if (files == null) return;
        for (File f : files) {
            if (f.isDirectory()) {
                stripClickwheelFiles(f);
                continue;
            }
            String name = f.getName();
            if (name.endsWith(".sinf") || name.equals("Manifest.plist.p7b")
                    || name.startsWith("._") || name.equals(".DS_Store")) {
                f.delete();
            }
        }
    }

    private static final long MAX_NESTED_ZIP = 128L << 20;

    /** If zip has no Manifest.plist and contains exactly one non-__MACOSX
     * nested .zip entry within the size cap, extract it to workDir and return
     * that inner zip; otherwise return zip unchanged. */
    static File unwrapNestedZipIfNeeded(File zip, File workDir) throws IOException {
        if (zip == null || !zip.isFile() || zip.length() > MAX_NESTED_ZIP) return zip;
        boolean hasManifest = false;
        java.util.zip.ZipEntry nestedEntry = null;
        int nestedCount = 0;
        try (java.util.zip.ZipFile zf = new java.util.zip.ZipFile(zip)) {
            java.util.Enumeration<? extends java.util.zip.ZipEntry> en = zf.entries();
            while (en.hasMoreElements()) {
                java.util.zip.ZipEntry e = en.nextElement();
                if (e.isDirectory()) continue;
                String rel = e.getName().replace('\\', '/');
                if (rel.startsWith("/") || rel.contains("..") || rel.matches("^[A-Za-z]:.*")) continue;
                String[] parts = rel.split("/");
                boolean macMeta = false;
                for (String p : parts) if ("__MACOSX".equals(p)) { macMeta = true; break; }
                if (macMeta) continue;
                String base = parts[parts.length - 1].toLowerCase(java.util.Locale.ROOT);
                if ("manifest.plist".equals(base)) { hasManifest = true; break; }
                if (base.endsWith(".zip") && e.getSize() <= MAX_NESTED_ZIP) {
                    nestedEntry = e;
                    nestedCount++;
                }
            }
            if (!hasManifest && nestedCount == 1 && nestedEntry != null) {
                if (!workDir.isDirectory() && !workDir.mkdirs()) {
                    throw new IOException("Cannot create " + workDir);
                }
                File inner = new File(workDir, ".nested.zip");
                long copied = 0;
                try (InputStream in = zf.getInputStream(nestedEntry);
                     OutputStream out = new FileOutputStream(inner)) {
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = in.read(buf)) != -1) {
                        copied += n;
                        if (copied > MAX_NESTED_ZIP) {
                            inner.delete();
                            throw new IOException("Nested game zip is larger than 128 MB.");
                        }
                        out.write(buf, 0, n);
                    }
                }
                return inner;
            }
        } catch (java.util.zip.ZipException ignored) {
            return zip;
        }
        return zip;
    }

    /** Install a Click-wheel game zip into Reprise/Games/<id>. */
    private static void installClickwheel(File drive, String id, File zip) throws IOException {
        File work = new File(pending(drive), ".extract-" + id);
        rm(work);
        try {
            File payload = unwrapNestedZipIfNeeded(zip, work);
            unzip(payload, work);
            List<File> manifests = new ArrayList<>();
            collectManifests(work, manifests);
            if (manifests.isEmpty())
                throw new IOException(id + ": no Manifest.plist in click-wheel game zip");
            File bundle = manifests.get(0).getParentFile();
            if (!bundle.equals(work) && !work.equals(bundle.getParentFile()))
                throw new IOException(id + ": unexpected game folder shape");
            plainGameManifest(new File(bundle, "Manifest.plist"));
            stripClickwheelFiles(bundle);
            File target = new File(drive, "Reprise/Games/" + id);
            rm(target);
            copyTree(bundle, target);
        } finally {
            rm(work);
        }
    }

    /** Install a RepriseOS homebrew game or app zip into Reprise/Games or Apps. */
    private static void installHomebrew(File drive, String kind, String id, File zip) throws IOException {
        String group = kind.equals("app") ? "Apps" : "Games";
        File work = new File(pending(drive), ".extract-" + id);
        rm(work);
        try {
            File payload = unwrapNestedZipIfNeeded(zip, work);
            unzip(payload, work);
            List<File> manifests = new ArrayList<>();
            collectManifests(work, manifests);
            boolean done = false;
            File packed = new File(work, "Reprise/" + group);
            File[] dirs = packed.listFiles();
            if (dirs != null) {
                for (File d : dirs) {
                    if (!d.isDirectory()) continue;
                    File target = new File(drive, "Reprise/" + group + "/" + d.getName());
                    rm(target);
                    copyTree(d, target);
                    done = true;
                }
            }
            if (!done) {
                for (File mf : manifests) {
                    File parent = mf.getParentFile();
                    if (parent == null) continue;
                    String name = parent.equals(work) ? id : parent.getName();
                    if (name.isEmpty() || name.equals(".") || name.equals("..")) name = id;
                    File target = new File(drive, "Reprise/" + group + "/" + name);
                    rm(target);
                    copyTree(parent, target);
                    done = true;
                }
            }
            if (!done) throw new IOException("No RepriseOS homebrew game/app folder found in zip");
        } finally {
            rm(work);
        }
    }

    /** Apple-owned click-wheel titles never stay on a store build's drive. */
    private static final Set<String> APPLE_OWNED_GAMES = new HashSet<>(Arrays.asList(
            "vortex", "vortex demo", "ipod quiz", "iquiz", "klondike", "reversi",
            "chinese checkers", "texas hold'em", "texas holdem"));

    /** Store builds present the Doom package as Freedoom (it ships Freedoom). */
    private static void renameDoomManifest(File manifest) throws IOException {
        byte[] raw = java.nio.file.Files.readAllBytes(manifest.toPath());
        String text = new String(raw, UTF8);
        if (!text.contains("<string>Doom</string>")) return;
        copy(new java.io.ByteArrayInputStream(
                text.replace("<string>Doom</string>", "<string>Freedoom</string>").getBytes(UTF8)), manifest);
    }

    private static void purgeAppleGames(File drive) throws IOException {
        for (String group : new String[]{"Games", "Apps"}) {
            File dir = new File(drive, "Reprise/" + group);
            File[] folders = dir.listFiles();
            if (folders == null) continue;
            for (File f : folders) {
                if (!f.isDirectory()) continue;
                String name = f.getName().toLowerCase(java.util.Locale.ROOT);
                if (!APPLE_OWNED_GAMES.contains(name)) continue;
                rm(f);
            }
        }
    }

    /**
     * Install the preinstalled RepriseOS homebrew games (docs/BUNDLING.md) on
     * the drive once: assets/games-reprise holds the set, a store build ships
     * Freedoom in place of Doom and purges Apple-owned titles. A game already
     * on the drive is left alone, so a newer copy the owner installed stays.
     */
    static void preinstallGames(Source src, String[] zips, File drive, boolean store) throws IOException {
        if (zips == null) return;
        for (String zipName : zips) {
            if (!zipName.endsWith(".zip")) continue;
            File work = new File(pending(drive), ".preinstall");
            rm(work);
            File tmpZip = new File(pending(drive), ".preinstall.zip");
            try {
                try (InputStream in = src.open("games-reprise/" + zipName)) {
                    copy(in, tmpZip);
                }
                unzip(tmpZip, work);
                tmpZip.delete();
                File packed = new File(work, "Reprise");
                File[] groups = packed.listFiles();
                if (groups == null) continue;
                for (File g : groups) {
                    if (!g.isDirectory()) continue;
                    File[] dirs = g.listFiles();
                    if (dirs == null) continue;
                    for (File d : dirs) {
                        if (!d.isDirectory()) continue;
                        File target = new File(drive, "Reprise/" + g.getName() + "/" + d.getName());
                        if (new File(target, "Manifest.plist").isFile()) {
                            if (store) renameDoomManifest(new File(target, "Manifest.plist"));
                            continue;
                        }
                        copyTree(d, target);
                    }
                }
            } finally {
                rm(work);
                tmpZip.delete();
            }
        }
        if (store) purgeAppleGames(drive);
    }

    /**
     * Apply Get More downloads that waited in .vpod/pending while the guest ran:
     * click-wheel and homebrew zips (<id>.<kind>.zip) and removals
     * (<id>.<kind>.remove). Extension .rvx files are applied by prepareReprise.
     * Only call while no guest is running.
     */
    static void applyCatalog(File drive) throws IOException {
        File pending = pending(drive);
        File[] waiting = pending.listFiles();
        if (waiting == null) return;
        Arrays.sort(waiting);
        try { backupRockboxForks(drive); } catch (IOException ignored) { }
        IOException first = null;
        for (File f : waiting) {
            if (!f.isFile()) continue;
            String name = f.getName();
            if (name.equals("reprise.version")) {
                File marker = new File(drive, "Reprise/reprise-version");
                if (marker.getParentFile() != null) marker.getParentFile().mkdirs();
                copy(new FileInputStream(f), marker);
                f.delete();
                continue;
            }
            boolean remove = name.endsWith(".remove");
            boolean zip = !remove && name.endsWith(".zip");
            if (!remove && !zip) continue;
            String stem = name.substring(0, name.length() - (remove ? 7 : 4));
            int dot = stem.lastIndexOf('.');
            if (dot <= 0) continue;
            String id = stem.substring(0, dot);
            String kind = stem.substring(dot + 1);
            boolean known = kind.equals("extension") || kind.equals("clickwheel")
                    || kind.equals("game") || kind.equals("app");
            if (!known || !id.matches("[A-Za-z0-9_-]{1,63}")) {
                f.delete();
                continue;
            }
            try {
                if (remove) {
                    if (kind.equals("extension")) {
                        File src = new File(drive, "Reprise/Extensions/" + id + ".rvx");
                        File removed = new File(drive, "Reprise/Extensions.removed");
                        if (src.isFile()) {
                            if (!removed.isDirectory() && !removed.mkdirs())
                                throw new IOException("Cannot create " + removed);
                            File old = new File(removed, src.getName());
                            if (old.exists() && !sha256(old).equals(sha256(src))) {
                                old.renameTo(new File(removed, src.getName() + "." + System.nanoTime()));
                            }
                            if (!src.renameTo(old)) {
                                copy(new FileInputStream(src), old);
                                if (!src.delete()) throw new IOException("Cannot remove " + src);
                            }
                        }
                    } else {
                        String group = kind.equals("app") ? "Apps" : "Games";
                        rm(new File(drive, "Reprise/" + group + "/" + id));
                    }
                    f.delete();
                } else {
                    if (kind.equals("clickwheel")) installClickwheel(drive, id, f);
                    else if (kind.equals("game") || kind.equals("app")) installHomebrew(drive, kind, id, f);
                    else { f.delete(); continue; }
                    f.delete();
                }
            } catch (IOException e) {
                if (first == null) first = e;
            }
        }
        if (first != null) throw first;
    }

    /**
     * Install the RepriseOS files the core needs before it loads extensions.
     * body is the image about to boot. bundled names the .rvx files under
     * assets/extensions. A bundled extension is written when it is missing or
     * when the bundle changed since the last start, so a newer copy the owner
     * downloaded survives. Extensions in Reprise/Extensions.removed stay
     * removed. Files the bundle does not know are never touched.
     */
    static void prepareReprise(Source src, String[] bundled, File body, File drive) throws IOException {
        // The core loads no extension unless the running body is also here.
        File onDrive = new File(drive, "Reprise/Firmware/reprise.bin");
        if (!onDrive.isFile() || !sha256(body).equals(sha256(onDrive))) {
            copy(new FileInputStream(body), onDrive);
        }
        File exts = new File(drive, "Reprise/Extensions");
        File removed = new File(drive, "Reprise/Extensions.removed");
        if (!exts.isDirectory() && !exts.mkdirs()) throw new IOException("Cannot create " + exts);

        File stateFile = new File(stateDir(drive), "seeded.properties");
        Properties state = new Properties();
        if (stateFile.isFile()) {
            try (InputStream in = new FileInputStream(stateFile)) {
                state.load(in);
            }
        }

        if (bundled.length > 0 && state.getProperty("retired") == null) {
            for (String name : readAll(src.open("retired-extensions.txt")).split("\n")) {
                File f = new File(exts, name);
                if (name.isEmpty() || !f.isFile()) continue;
                removed.mkdirs();
                if (!f.renameTo(new File(removed, name))) throw new IOException("Cannot move " + f);
            }
            state.setProperty("retired", "1");
        }

        for (String name : bundled) {
            if (new File(removed, name).exists()) continue;
            File out = new File(exts, name);
            String want;
            try (InputStream in = src.open("extensions/" + name)) {
                want = sha256(in);
            }
            if (out.length() == 0 || !want.equals(state.getProperty(name))) {
                refresh(src, "extensions/" + name, out);
                state.setProperty(name, want);
            }
        }

        File[] waiting = pending(drive).listFiles();
        if (waiting != null) {
            for (File f : waiting) {
                if (!f.getName().endsWith(".rvx")) continue;
                if (!f.renameTo(new File(exts, f.getName()))) throw new IOException("Cannot install " + f);
                new File(removed, f.getName()).delete();
            }
        }

        ByteArrayOutputStream text = new ByteArrayOutputStream();
        state.store(text, null);
        copy(new java.io.ByteArrayInputStream(text.toByteArray()), stateFile);
    }

    /** Read a small text stream and close it. */
    private static String readAll(InputStream in) throws IOException {
        try {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            return new String(out.toByteArray(), UTF8);
        } finally {
            in.close();
        }
    }
}
