package org.vpod.classic;

import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.List;

/** Host check of the Get More catalog states; run with test-get-more-state.sh. */
public final class VpodGetMoreStateTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void put(File f, byte[] b) throws Exception {
        f.getParentFile().mkdirs();
        try (FileOutputStream out = new FileOutputStream(f)) {
            out.write(b);
        }
    }

    private static final String MANIFEST =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            + "<plist version=\"1.0\"><dict><key>Version</key><string>1.0</string></dict></plist>";

    public static void main(String[] args) throws Exception {
        File t = new File(args[0]);
        File drive = new File(t, "drive");
        File pending = DriveSetup.pending(drive);

        put(new File(drive, "Reprise/Extensions/dsp.rvx"), "dsp-current".getBytes("UTF-8"));
        put(new File(drive, "Reprise/Games/tetris/Manifest.plist"), MANIFEST.getBytes("UTF-8"));
        put(new File(pending, "fm.rvx"), "staged".getBytes("UTF-8"));

        String dspSha = DriveSetup.sha256(new File(drive, "Reprise/Extensions/dsp.rvx"));

        List<VpodAndroidBridge.CatalogItem> items = new ArrayList<>();
        items.add(item("extension", "dsp", "1.0", dspSha, true));
        items.add(item("extension", "dsp", "1.0", "deadbeef", true));
        items.add(item("extension", "fm", "1.0", "cafe", false));
        items.add(item("game", "tetris", "1.0", "", true));
        items.add(item("game", "tetris", "1.1", "", true));
        items.add(item("clickwheel", "vexed", "1.0", "", true));
        items.add(item("app", "notes", "2.0", "", false));
        items.add(item("extension", "bare", "1.0", "", true));

        VpodAndroidBridge.computeStates(drive, items);
        check("installed".equals(items.get(0).state), "extension with matching bytes is installed");
        check("update".equals(items.get(1).state), "extension with different bytes is update");
        check("staged".equals(items.get(2).state), "pending change is staged");
        check("installed".equals(items.get(3).state), "game with matching Manifest Version is installed");
        check("update".equals(items.get(4).state), "game with newer catalog Version is update");
        check("installed".equals(items.get(5).state), "installed click-wheel game is installed");
        check("-".equals(items.get(6).state), "item the drive lacks is -");
        check("installed".equals(items.get(7).state), "extension without a catalog hash stays installed");

        System.out.println("VpodGetMoreStateTest PASS (8 states)");
    }

    private static VpodAndroidBridge.CatalogItem item(String kind, String id, String version,
                                                      String sha, boolean installed) {
        return new VpodAndroidBridge.CatalogItem(kind, id, id, version, "Test", "",
                "https://example.invalid/" + id, "", sha, 0, new ArrayList<>(), installed);
    }
}
