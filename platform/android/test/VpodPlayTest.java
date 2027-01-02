package org.vpod.classic;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.List;

/** Host check of the vPod Play shelf metadata and launch request rules. */
public final class VpodPlayTest {
    private static int fails;

    private static void check(boolean ok, String what) {
        if (!ok) {
            System.out.println("FAIL " + what);
            fails++;
        } else {
            System.out.println("ok   " + what);
        }
    }

    private static File put(File file, byte[] data) throws Exception {
        file.getParentFile().mkdirs();
        try (FileOutputStream out = new FileOutputStream(file)) { out.write(data); }
        return file;
    }

    /** Build one MP4 atom with a 4-byte big-endian size. */
    private static byte[] atom(String kind, byte[] body) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        int size = 8 + body.length;
        out.write(new byte[] { (byte) (size >>> 24), (byte) (size >>> 16),
                (byte) (size >>> 8), (byte) size });
        out.write(kind.getBytes(StandardCharsets.ISO_8859_1));
        out.write(body);
        return out.toByteArray();
    }

    private static byte[] dataAtom(String text) throws Exception {
        byte[] value = text.getBytes(StandardCharsets.UTF_8);
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        body.write(new byte[] { 0, 0, 0, 1, 0, 0, 0, 0 });
        body.write(value);
        return atom("data", body.toByteArray());
    }

    private static byte[] keyAtom(String key, String text) throws Exception {
        return atom(key, dataAtom(text));
    }

    public static void main(String[] args) throws Exception {
        File work = new File(args[0]);
        File drive = new File(work, "drive");
        File game = new File(drive, "Reprise/Games/14020");
        put(new File(game, "Manifest.plist"), (
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" +
                "<plist version=\"1.0\"><dict>\n" +
                "<key>Name</key><string>PAC-MAN</string>\n" +
                "<key>Version</key><string>1.1</string>\n" +
                "<key>GUID</key><string>14020</string>\n" +
                "</dict></plist>\n").getBytes(StandardCharsets.UTF_8));
        ByteArrayOutputStream ilstBody = new ByteArrayOutputStream();
        ilstBody.write(keyAtom("\u00A9nam", "PAC-MAN"));
        ilstBody.write(keyAtom("aART", "Namco Networks America Inc."));
        ilstBody.write(keyAtom("\u00A9day", "2006-09-12T07:00:00Z"));
        ilstBody.write(keyAtom("desc", "Maze chase with ghosts and dots."));
        byte[] ilst = atom("ilst", ilstBody.toByteArray());
        ByteArrayOutputStream metaBody = new ByteArrayOutputStream();
        metaBody.write(new byte[] { 0, 0, 0, 0 });
        metaBody.write(ilst);
        put(new File(game, "iTunesMetaData"), atom("meta", metaBody.toByteArray()));
        put(new File(game, "iTunesArtwork"), new byte[] { (byte) 0x89, 'P', 'N', 'G' });

        List<VpodPlay.Game> games = VpodPlay.scan(drive);
        check(games.size() == 1, "one installed game found");
        VpodPlay.Game g = games.get(0);
        check(g.name.equals("PAC-MAN") && g.version.equals("1.1"), "name and version");
        check(g.publisher.equals("Namco Networks America Inc."), "publisher from iTunesMetaData");
        check(g.released.equals("2006-09-12"), "release date");
        check(g.description.equals("Maze chase with ghosts and dots."), "description");
        check(g.iconPath != null && g.iconPath.endsWith("iTunesArtwork"), "artwork path");

        VpodPlay.stageRequest(drive, g.id);
        File req = new File(drive, VpodPlay.REQUEST_PATH);
        check(req.isFile(), "play request staged");
        String text = new String(java.nio.file.Files.readAllBytes(req.toPath()), StandardCharsets.UTF_8);
        check(text.equals("14020\n"), "request holds game id");
        byte[] udOn = java.nio.file.Files.readAllBytes(new File(drive, VpodPlay.USB_DEBUG_DIR + "/0003").toPath());
        byte[] udOff = java.nio.file.Files.readAllBytes(new File(drive, VpodPlay.USB_DEBUG_DIR + "/0002").toPath());
        check(java.util.Arrays.equals(udOn, new byte[] { 0x01, 0x04, 0x01, 0x00, 0x00, 0x00 }),
                "usb-debug 0003 exact 6 bytes");
        check(java.util.Arrays.equals(udOff, new byte[] { 0x01, 0x04, 0x00, 0x00, 0x00, 0x00 }),
                "usb-debug 0002 exact 6 bytes");
        boolean rejected = false;
        try { VpodPlay.stageRequest(drive, "../escape"); } catch (Exception e) { rejected = true; }
        check(rejected, "unsafe game id refused");
        VpodPlay.clearRequest(drive);
        check(!req.exists(), "request cleared");

        // A game without iTunesMetaData still gets a usable card.
        File plain = new File(drive, "Reprise/Games/demo");
        put(new File(plain, "Manifest.plist"), (
                "<plist version=\"1.0\"><dict><key>Name</key><string>Demo</string>" +
                "<key>Version</key><string>2.0</string></dict></plist>").getBytes(StandardCharsets.UTF_8));
        games = VpodPlay.scan(drive);
        check(games.size() == 2, "second game found");
        VpodPlay.Game demo = null;
        for (VpodPlay.Game item : games) if (item.id.equals("demo")) demo = item;
        check(demo != null && demo.name.equals("Demo") && demo.version.equals("2.0")
                && demo.description.equals("Click-wheel game."), "plain game fallback clean");

        File saveDir = new File(drive, "Reprise/Data/Games/14020");
        put(new File(saveDir, "slot1.sav"), new byte[] { 1, 2, 3, 4 });
        int deleted = VpodPlay.deleteSaves(drive, "14020");
        check(deleted == 1 && !new File(saveDir, "slot1.sav").exists(), "deleteSaves removes save file");
        check(new File(game, "Manifest.plist").isFile(), "deleteSaves keeps Manifest.plist");
        check(VpodPlay.deleteSaves(drive, "../escape") == 0, "deleteSaves rejects traversal");

        File metaJson = new File(drive, "metadata.json");
        put(metaJson, "{\"games\":[{\"id\":\"demo\",\"developer\":\"Homebrew Labs\",\"released\":\"2026-05-01T00:00:00Z\",\"description\":\"Enriched demo.\"}]}".getBytes(StandardCharsets.UTF_8));
        List<VpodPlay.Game> enriched = VpodPlay.enrichFromMetadataJson(games, metaJson);
        VpodPlay.Game ed = null;
        for (VpodPlay.Game item : enriched) if (item.id.equals("demo")) ed = item;
        check(ed != null && "Homebrew Labs".equals(ed.publisher) && "2026-05-01".equals(ed.released)
                && "Enriched demo.".equals(ed.description), "enrichFromMetadataJson fills missing fields");

        if (fails > 0) System.exit(1);
        System.out.println("PASS vpod-play");
    }
}
