package org.vpod.classic;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** Host check of DriveSetup; run with test-drive-setup.sh. */
public final class DriveSetupTest {
    private static final Map<String, String> assets = new HashMap<>();
    private static final DriveSetup.Source src = name -> {
        if (!assets.containsKey(name)) throw new IOException("no asset " + name);
        return new ByteArrayInputStream(assets.get(name).getBytes());
    };

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void put(File f, String s) throws IOException {
        DriveSetup.copy(new ByteArrayInputStream(s.getBytes()), f);
    }

    private static String get(File f) throws IOException {
        return new String(Files.readAllBytes(f.toPath()));
    }

    private static void zipFile(File out, Map<String, String> entries) throws IOException {
        File parent = out.getParentFile();
        if (parent != null) parent.mkdirs();
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(out))) {
            for (Map.Entry<String, String> e : entries.entrySet()) {
                z.putNextEntry(new ZipEntry(e.getKey()));
                z.write(e.getValue().getBytes());
                z.closeEntry();
            }
        }
    }

    public static void main(String[] args) throws IOException {
        File t = new File(args[0]);
        File body = new File(t, "reprise.bin"), d = new File(t, "drive");
        File ext = new File(d, "Reprise/Extensions"), gone = new File(d, "Reprise/Extensions.removed");
        String[] set = { "dsp.rvx" };
        put(body, "body1");
        assets.put("extensions/dsp.rvx", "v2");
        assets.put("retired-extensions.txt", "wifi.rvx\n");

        // An older APK's leftovers: stale copy, retired copy, and the owner's own file.
        put(new File(ext, "dsp.rvx"), "v1");
        put(new File(ext, "wifi.rvx"), "w");
        put(new File(ext, "mine.rvx"), "m");
        DriveSetup.prepareReprise(src, set, body, d);
        check(get(new File(d, "Reprise/Firmware/reprise.bin")).equals("body1"), "body on drive");
        check(get(new File(ext, "dsp.rvx")).equals("v2"), "stale copy replaced");
        check(!new File(ext, "wifi.rvx").exists() && new File(gone, "wifi.rvx").exists(), "retired moved");
        check(get(new File(ext, "mine.rvx")).equals("m"), "own file kept");

        // A download applies at the next start and survives later starts.
        put(new File(DriveSetup.pending(d), "dsp.rvx"), "v3");
        put(body, "body2");
        DriveSetup.prepareReprise(src, set, body, d);
        DriveSetup.prepareReprise(src, set, body, d);
        check(get(new File(ext, "dsp.rvx")).equals("v3"), "download kept");
        check(get(new File(d, "Reprise/Firmware/reprise.bin")).equals("body2"), "body follows");

        // A changed bundle wins; a removed extension stays removed.
        assets.put("extensions/dsp.rvx", "v4");
        DriveSetup.prepareReprise(src, set, body, d);
        check(get(new File(ext, "dsp.rvx")).equals("v4"), "new bundle applied");
        check(new File(ext, "dsp.rvx").renameTo(new File(gone, "dsp.rvx")), "remove");
        DriveSetup.prepareReprise(src, set, body, d);
        check(!new File(ext, "dsp.rvx").exists(), "stays removed");

        File prefs = new File(d, "iPod_Control/Device/Preferences");
        DriveSetup.seedPreferences(src, d);
        check(!prefs.exists(), "no seed, no file");
        assets.put("Preferences.seed", "seed");
        put(prefs, "\0\0");
        DriveSetup.seedPreferences(src, d);
        check(get(prefs).equals("seed"), "zero prefs seeded");
        put(prefs, "mine");
        DriveSetup.seedPreferences(src, d);
        check(get(prefs).equals("mine"), "valid prefs kept");

        put(new File(d, "Music/a.mp3"), "old");
        put(new File(DriveSetup.pending(d), "Music/a.mp3"), "new");
        put(new File(DriveSetup.pending(d), "Music/sub/b.mp3"), "b");
        DriveSetup.applyImports(d);
        check(get(new File(d, "Music/a.mp3")).equals("old"), "existing song kept");
        check(get(new File(d, "Music/sub/b.mp3")).equals("b"), "song imported");
        check(!new File(DriveSetup.pending(d), "Music").exists(), "staging emptied");
        check(DriveSetup.mediaName("A.B.MP3").equals("A.B.mp3"), "media ending lowered");

        // The storage contract (docs/STORAGE-UNIFIED.md): a place the user
        // picked keeps its own files; vPod's store is marked, reused, refused
        // when foreign, and startable fresh without touching anything beside it.
        File loc = new File(t, "picked location");
        File keep = new File(loc, "keepme");
        put(new File(keep, "album.wav"), "keep");
        check(!DriveSetup.isLink(keep), "plain folder not a link");
        File store = DriveSetup.claimStore(loc);
        check(store.getPath().equals(loc.getPath()), "selected folder is the drive");
        check(new File(loc, ".vpod-store/vpod-owned").isFile(), "marker written");
        check(!new File(loc, ".vpod-store/drive").exists(), "no nested drive");
        check(DriveSetup.claimStore(loc).getPath().equals(store.getPath()), "claim reused");
        check(!DriveSetup.driveHasContent(store), "bare store has no content");
        put(new File(store, "Music/x.mp3"), "x");
        check(DriveSetup.driveHasContent(store), "media counts as content");

        File foreign = new File(t, "foreign location");
        put(new File(foreign, ".vpod-store/mine.txt"), "m");
        boolean refused = false;
        try { DriveSetup.claimStore(foreign); } catch (IOException e) {
            refused = e.getMessage().contains("not made by vPod");
        }
        check(refused, "foreign store refused");
        check(get(new File(foreign, ".vpod-store/mine.txt")).equals("m"), "foreign store untouched");

        // Claim outcomes (the drive-loss fail-soft classifier): a place that
        // is not there at all, a foreign store, and a healthy place.
        File gonePlace = new File(t, "place that is gone");
        check(DriveSetup.claimOutcome(gonePlace) == DriveSetup.ClaimFail.MISSING, "missing place classified MISSING");
        check(!gonePlace.exists(), "outcome check created nothing");
        check(DriveSetup.claimOutcome(foreign) == DriveSetup.ClaimFail.FOREIGN, "foreign store classified FOREIGN");
        check(DriveSetup.claimOutcome(loc) == DriveSetup.ClaimFail.OK, "owned store classified OK");
        File notDirPlace = new File(t, "a file not a folder");
        put(notDirPlace, "x");
        check(DriveSetup.claimOutcome(notDirPlace) == DriveSetup.ClaimFail.OTHER, "file place classified OTHER");

        int removed = DriveSetup.startFresh(store, false);
        check(removed > 0, "fresh removed the drive files");
        check(!new File(store, "Music/x.mp3").exists(), "drive emptied");
        check(!keep.exists(), "root fresh empties the selected folder");
        check(new File(loc, ".vpod-store/vpod-owned").isFile(), "marker kept");
        check(DriveSetup.stateDir(loc).equals(new File(loc, ".vpod-store")), "state in .vpod-store");

        // A nested symlink inside the selected folder is refused before any
        // deletion and its target outside the drive is never followed.
        put(new File(store, "Music/z.mp3"), "z");
        File outside = new File(t, "outside target");
        put(new File(outside, "keep.txt"), "safe");
        File linkDir = new File(store, "Linked");
        java.nio.file.Files.createSymbolicLink(linkDir.toPath(), outside.toPath());
        boolean linkRefused = false;
        try { DriveSetup.startFresh(store, false); } catch (IOException e) {
            linkRefused = e.getMessage().contains("Refusing a link");
        }
        check(linkRefused, "nested symlink refused by fresh");
        check(get(new File(outside, "keep.txt")).equals("safe"), "symlink target untouched");
        check(new File(store, "Music/z.mp3").exists(), "fresh refused before deleting");
        linkDir.delete();

        put(new File(loc, ".vpod-store/library.manifest"), "m");
        put(new File(store, "Music/y.mp3"), "y");
        DriveSetup.startFresh(store, false);
        check(!new File(loc, ".vpod-store/library.manifest").exists(), "manifest removed");

        // Legacy nested stores stay usable.
        File legacy = new File(t, "legacy location");
        put(new File(legacy, ".vpod-store/vpod-owned"), "vpod-store 1\n");
        File legacyDrive = new File(legacy, ".vpod-store/drive");
        put(new File(legacyDrive, "Music/old.mp3"), "old");
        put(new File(legacy, "Keep/album.wav"), "kept");
        File claimedOld = DriveSetup.claimStore(legacy);
        check(claimedOld.getPath().equals(legacyDrive.getPath()), "legacy drive returned");
        DriveSetup.startFresh(claimedOld, false);
        check(!new File(legacyDrive, "Music/old.mp3").exists(), "legacy drive emptied");
        check(get(new File(legacy, "Keep/album.wav")).equals("kept"), "legacy folder untouched");
        check(new File(legacy, ".vpod-store/vpod-owned").isFile(), "legacy marker kept");

        File app = new File(t, "app drive");
        put(new File(app, "Music/w.mp3"), "w");
        put(new File(app, "Reprise/Firmware/reprise.bin"), "b");
        DriveSetup.startFresh(app, true);
        check(!new File(app, "Music").exists() && !new File(app, "Reprise").exists(), "app drive emptied");
        check(app.isDirectory(), "app drive folder stays");

        // Get More on Android: a click-wheel game zip applies on the next start,
        // with a plain manifest (no Digest2, DRM cleared, platform 3 required)
        // and no .sinf/p7b files. A removal marker removes it again.
        String manifest = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                + "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                + "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                + "<plist version=\"1.0\"><dict>\n"
                + "<key>Name</key><string>Game</string>\n"
                + "<key>Digest2</key><data>AAAA</data>\n"
                + "<key>DRM</key><true/>\n"
                + "<key>Verify</key><true/>\n"
                + "<key>LocalizedNames</key><dict><key>en</key><string>Game</string></dict>\n"
                + "<key>Platforms</key><array><dict><key>PlatformID</key><integer>3</integer></dict></array>\n"
                + "</dict></plist>\n";
        File cw = new File(t, "cw drive");
        File pending = DriveSetup.pending(cw);
        File zip = new File(pending, "22020.clickwheel.zip");
        Map<String, String> entries = new HashMap<>();
        entries.put("Bundle/Manifest.plist", manifest);
        entries.put("Bundle/Manifest.plist.p7b", "sig");
        entries.put("Bundle/Game.sinf", "drm");
        entries.put("Bundle/Game.bin", "code");
        zipFile(zip, entries);
        DriveSetup.applyCatalog(cw);
        File game = new File(cw, "Reprise/Games/22020");
        check(!zip.exists(), "clickwheel zip consumed");
        String clean = get(new File(game, "Manifest.plist"));
        check(!clean.contains("Digest2") && !clean.contains("<true/>"), "manifest cleaned");
        check(clean.contains("<false/>") && clean.contains("LocalizedNames"), "manifest readable");
        check(new File(game, "Game.bin").isFile(), "game payload copied");
        check(!new File(game, "Game.sinf").exists(), "sinf removed");
        check(!new File(game, "Manifest.plist.p7b").exists(), "p7b removed");

        put(new File(pending, "22020.clickwheel.remove"), "clickwheel");
        DriveSetup.applyCatalog(cw);
        check(!game.exists(), "clickwheel game removed");

        // Homebrew app zip lands in Reprise/Apps (not Games).
        File hb = new File(t, "hb drive");
        Map<String, String> appZip = new HashMap<>();
        appZip.put("Reprise/Apps/MyApp/Manifest.plist", manifest);
        zipFile(new File(DriveSetup.pending(hb), "myapp.app.zip"), appZip);
        DriveSetup.applyCatalog(hb);
        check(new File(hb, "Reprise/Apps/MyApp/Manifest.plist").isFile(), "app installed");
        check(!new File(hb, "Reprise/Games/MyApp").exists(), "app not in Games");

        // RepriseOS self-update marker waits in pending and applies on the next start.
        File mark = new File(t, "marker drive");
        File markerPending = new File(DriveSetup.pending(mark), "reprise.version");
        put(markerPending, "v9.9.9\n");
        DriveSetup.applyCatalog(mark);
        check(!markerPending.exists(), "reprise version marker consumed");
        check(get(new File(mark, "Reprise/reprise-version")).equals("v9.9.9\n"),
                "reprise version marker applied");

        // Calendars: sync and import stage in pending/Calendars and apply on the next start.
        File cal = new File(t, "cal drive");
        String ics = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:1\r\n"
                + "DTSTART:20270101T120000Z\r\nDTEND:20270101T130000Z\r\n"
                + "SUMMARY:Test, one\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        DriveSetup.queueCalendar(cal, "vPod.ics", ics.getBytes("UTF-8"));
        check(get(new File(DriveSetup.pending(cal), "Calendars/vPod.ics")).equals(ics), "calendar staged");
        DriveSetup.applyCalendars(cal);
        check(get(new File(cal, "Calendars/vPod.ics")).equals(ics), "calendar applied");
        check(!new File(DriveSetup.pending(cal), "Calendars").exists(), "calendar staging emptied");
        String ics2 = ics.replace("Test, one", "Changed");
        DriveSetup.queueCalendar(cal, "vPod.ics", ics2.getBytes("UTF-8"));
        DriveSetup.queueCalendar(cal, "Trip.ics", ics.getBytes("UTF-8"));
        DriveSetup.applyCalendars(cal);
        check(get(new File(cal, "Calendars/vPod.ics")).equals(ics2), "sync replaced");
        check(new File(cal, "Calendars/Trip.ics").isFile(), "import kept its name");
        boolean badIcs = false;
        try { DriveSetup.queueCalendar(cal, "bad.ics", "not a calendar".getBytes("UTF-8")); }
        catch (IOException e) { badIcs = e.getMessage().contains("iCalendar"); }
        check(badIcs, "bad calendar refused");

        // Rockbox fork backup creates backup.json and survives startFresh.
        File fk = new File(t, "fork drive");
        put(new File(fk, ".rockbox/config.cfg"), "theme=dark\n");
        put(new File(fk, "Music/song.mp3"), "x");
        File bdir = DriveSetup.backupRockboxForks(fk);
        check(bdir != null && new File(bdir, "backup.json").isFile(), "fork backup.json created");
        String bjson = get(new File(bdir, "backup.json"));
        check(bjson.contains("\".rockbox\"") && bjson.contains("\"files\":1"), "backup.json contents");
        DriveSetup.startFresh(fk, true);
        check(!new File(fk, "Music").exists(), "startFresh emptied music");
        check(new File(bdir, "backup.json").isFile(), "fork backup survives startFresh");

        // Nested zip unwrap: outer wrapper with __MACOSX and one inner game zip
        // unpacks to exact Reprise/Games/<id>/Manifest.plist.
        File nestedDrive = new File(t, "nested drive");
        File innerZip = new File(t, "inner.zip");
        Map<String, String> innerEntries = new HashMap<>();
        innerEntries.put("Game/Manifest.plist", manifest);
        innerEntries.put("Game/Game.bin", "code");
        zipFile(innerZip, innerEntries);
        File outerZip = new File(DriveSetup.pending(nestedDrive), "33030.clickwheel.zip");
        outerZip.getParentFile().mkdirs();
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(outerZip))) {
            z.putNextEntry(new ZipEntry("__MACOSX/._junk"));
            z.write("junk".getBytes());
            z.closeEntry();
            z.putNextEntry(new ZipEntry("GameWrap/inner.zip"));
            z.write(Files.readAllBytes(innerZip.toPath()));
            z.closeEntry();
        }
        DriveSetup.applyCatalog(nestedDrive);
        check(new File(nestedDrive, "Reprise/Games/33030/Manifest.plist").isFile(),
                "nested zip unpacked to exact Reprise/Games/<id>/Manifest.plist");
        check(new File(nestedDrive, "Reprise/Games/33030/Game.bin").isFile(),
                "nested zip payload copied");
        System.out.println("PASS drive setup");
    }
}
