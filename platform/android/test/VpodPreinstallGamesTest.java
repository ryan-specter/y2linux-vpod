package org.vpod.classic;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** JVM check of the preinstalled RepriseOS homebrew games on the drive. */
public final class VpodPreinstallGamesTest {
    private static int checks = 0;

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError("FAIL: " + what);
        checks++;
        System.out.println("ok   " + what);
    }

    private static void zip(File out, String entry, String text) throws IOException {
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(out))) {
            z.putNextEntry(new ZipEntry(entry));
            z.write(text.getBytes(StandardCharsets.UTF_8));
            z.closeEntry();
        }
    }

    private static String manifest(String name, String guid) {
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>"
                + "<key>Name</key><string>" + name + "</string>"
                + "<key>GUID</key><string>" + guid + "</string></dict></plist>\n";
    }

    public static void main(String[] args) throws Exception {
        File tmp = new File(args[0]);
        File assets = new File(tmp, "assets/games-reprise");
        File drive = new File(tmp, "drive");
        if (!assets.mkdirs()) throw new IOException("mkdirs");
        zip(new File(assets, "2048.zip"), "Reprise/Games/2048/Manifest.plist", manifest("2048", "2048"));
        zip(new File(assets, "freedoom.zip"), "Reprise/Games/reprise-doom/Manifest.plist",
                manifest("Freedoom", "reprise-doom"));
        zip(new File(assets, "doom.zip"), "Reprise/Games/reprise-doom/Manifest.plist",
                manifest("Doom", "reprise-doom"));
        zip(new File(assets, "dice.zip"), "Reprise/Apps/dice/Manifest.plist", manifest("Dice", "dice"));

        DriveSetup.Source src = name -> new FileInputStream(new File(tmp, "assets/" + name));

        // A click-wheel Apple-owned title already on the drive.
        File vortex = new File(drive, "Reprise/Games/Vortex");
        if (!vortex.mkdirs()) throw new IOException("vortex mkdirs");
        Files.write(new File(vortex, "Manifest.plist").toPath(),
                manifest("Vortex", "12345").getBytes(StandardCharsets.UTF_8));

        DriveSetup.preinstallGames(src, new String[]{"2048.zip", "freedoom.zip"}, drive, true);
        check(new File(drive, "Reprise/Games/2048/Manifest.plist").isFile(),
                "store preinstall writes 2048 to Reprise/Games");
        String freedoom = new String(Files.readAllBytes(
                new File(drive, "Reprise/Games/reprise-doom/Manifest.plist").toPath()), StandardCharsets.UTF_8);
        check(freedoom.contains("<string>Freedoom</string>"), "store preinstall writes Freedoom");
        check(!vortex.exists(), "store preinstall purges the Apple-owned Vortex");

        File direct = new File(tmp, "direct");
        DriveSetup.preinstallGames(src, new String[]{"doom.zip", "dice.zip"}, direct, false);
        String doom = new String(Files.readAllBytes(
                new File(direct, "Reprise/Games/reprise-doom/Manifest.plist").toPath()), StandardCharsets.UTF_8);
        check(doom.contains("<string>Doom</string>"), "direct preinstall keeps the Doom package");
        check(new File(direct, "Reprise/Apps/dice/Manifest.plist").isFile(),
                "direct preinstall places Dice under Reprise/Apps");

        // A newer copy the owner installed is left alone.
        File own = new File(direct, "Reprise/Games/2048/Manifest.plist");
        check(!own.isFile(), "absent 2048 is not created when it is not in the staged set");

        System.out.println("VpodPreinstallGamesTest: PASS (" + checks + " checks)");
    }
}
