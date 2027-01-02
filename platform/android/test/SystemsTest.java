package org.vpod.classic;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

/** Host check of VpodSystems; run with test-systems.sh. */
public final class SystemsTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws IOException {
        // One iPod Classic entry; the forks follow. The removed stock row is gone.
        check(VpodSystems.FILES.length == VpodSystems.LABELS.length, "labels match rows");
        check("reprise.bin".equals(VpodSystems.FILES[0]) && "iPod Classic".equals(VpodSystems.LABELS[0]),
              "iPod Classic first");
        check("rockbox.bin".equals(VpodSystems.FILES[1]) && "Rockbox".equals(VpodSystems.LABELS[1]),
              "Rockbox second");
        check("podbox.bin".equals(VpodSystems.FILES[2]) && "PodBox".equals(VpodSystems.LABELS[2]),
              "PodBox third");
        check("rockpod.bin".equals(VpodSystems.FILES[3]) && "RockPod".equals(VpodSystems.LABELS[3]),
              "RockPod fourth");

        // The RepriseOS toggle: iPod Classic boots RepriseOS on, stock firmware off.
        check("reprise.bin".equals(VpodSystems.bodyFile("reprise.bin", true)), "toggle on boots RepriseOS");
        check("osos.bin".equals(VpodSystems.bodyFile("reprise.bin", false)), "toggle off boots stock");
        check("rockbox.bin".equals(VpodSystems.bodyFile("rockbox.bin", false)), "forks ignore the toggle");
        check("rockpod.bin".equals(VpodSystems.bodyFile("rockpod.bin", true)), "forks ignore the toggle on");

        // Old installs that had chosen the stock row fold into iPod Classic
        // with the toggle off; nothing else moves.
        check(VpodSystems.startsStockFirmware("osos.bin"), "old stock row starts with the toggle off");
        check(!VpodSystems.startsStockFirmware("reprise.bin"), "RepriseOS keeps the toggle on");
        check(VpodSystems.canonicalFile("osos.bin").equals("reprise.bin"), "old stock row folds in");
        check(VpodSystems.canonicalFile("rockpod.bin").equals("rockpod.bin"), "fork choice kept");
        check(VpodSystems.canonicalFile(null).equals("reprise.bin"), "null folds to the default");

        // Labels resolve for the pill and the menu.
        check(VpodSystems.labelFor("reprise.bin").equals("iPod Classic"), "pill label");
        check(VpodSystems.labelFor("unknown.bin").equals("iPod Classic"), "unknown falls back");

        // Store-flavour marker: store APKs never offer the RepriseOS toggle.
        check(VpodSystems.storeFlavour(java.util.Arrays.asList("store.flavour", "reprise.bin")),
              "marker asset means store flavour");
        check(!VpodSystems.storeFlavour(java.util.Arrays.asList("reprise.bin", "osos.bin")),
              "sideload assets are not store flavour");
        check(!VpodSystems.storeFlavour(null), "null asset list is not store flavour");

        // vPod Play: RepriseOS boots internally, store or not; Rockbox stays the plain store default.
        check(VpodSystems.defaultFile(true, false).equals("rockbox.bin"), "store boots Rockbox");
        check(VpodSystems.defaultFile(true, true).equals("reprise.bin"), "Play store boots RepriseOS");
        check(VpodSystems.defaultFile(false, true).equals("reprise.bin"), "direct Play boots RepriseOS");
        check(VpodSystems.storeImportRequired(true, false), "plain store needs the user's reprise.bin");
        check(!VpodSystems.storeImportRequired(true, true), "Play store uses the bundled RepriseOS");
        check(VpodSystems.playFlavour(java.util.Arrays.asList("play.flavour", "reprise.bin")),
              "play marker asset means vPod Play");
        check(!VpodSystems.playFlavour(java.util.Arrays.asList("store.flavour")), "store marker is not Play");
        check(!VpodSystems.playFlavour(null), "null asset list is not Play");
        check(!VpodSystems.playShelfOffered(false), "regular vPod offers no vPod Play menu item");
        check(VpodSystems.playShelfOffered(true), "vPod Play APK keeps its Play shelf entry");
    }
}
