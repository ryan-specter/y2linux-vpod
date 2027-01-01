package org.vpod.classic;

import java.io.File;
import java.nio.file.Files;

/**
 * Checks the guest restart/stop notice contract on Android
 * (docs/GUEST-RESTART-NOTICES.md): the copy table wording, the jargon guard,
 * and the pending-folder scan that names a restart.
 */
public class NoticeTest {
    private static int failures = 0;

    private static void check(boolean cond, String what) {
        System.out.println((cond ? "ok   " : "FAIL ") + what);
        if (!cond) failures++;
    }

    public static void main(String[] args) throws Exception {
        // 1. Install ask copy: plain, says the restart, reassures.
        check(VpodNotices.finishInstallTitle("Balance").equals("Finish installing Balance?"),
                "install ask title names the extension");
        check(VpodNotices.installAskBody().equals(
                        "vPod will restart to finish installing it. Your music and settings are kept."),
                "install ask body says the restart plainly");

        // 2. Import ask copy.
        check(VpodNotices.importAskTitle(3).equals("3 files imported"), "import ask title counts files");
        check(VpodNotices.importAskTitle(1).equals("1 file imported"), "import ask title is singular for one");
        check(VpodNotices.importAskBody().equals("vPod will restart to add them to your library."),
                "import ask body says what happens next");

        // 3. Done and pending copy.
        check(VpodNotices.doneLine("Balance").equals("Installed Balance — vPod restarted to finish."),
                "done line names what was installed");
        check(VpodNotices.doneLibraryLine().equals("Library updated — vPod restarted."),
                "library done line");
        check(VpodNotices.pendingLine("Balance").equals("Restart vPod to install Balance."),
                "needs-restart line tells the user what to do");
        check(VpodNotices.guestRequestBefore("Balance, Zuma").equals("Finishing Balance, Zuma… vPod will restart."),
                "guest-request notify line joins names");

        // 4. Jargon guard: no plumbing words anywhere in the copy.
        String all = (VpodNotices.finishInstallTitle("X") + " " + VpodNotices.installAskBody()
                + " " + VpodNotices.importAskTitle(2) + " " + VpodNotices.importAskBody()
                + " " + VpodNotices.doneLine("X") + " " + VpodNotices.doneLibraryLine()
                + " " + VpodNotices.pendingLine("X") + " " + VpodNotices.guestRequestBefore("X"))
                .toLowerCase();
        for (String word : new String[] {"staged", "apply", "daemon", "mtools", "commit", ".rvx"}) {
            check(!all.contains(word), "copy avoids the plumbing word '" + word + "'");
        }

        // 5. The pending scan that answers the guest's install request: names
        //    come from the pending folder, without the .rvx ending, empty when
        //    nothing waits.
        File work = new File(args[0]);
        File pending = new File(work, "pending");
        pending.mkdirs();
        new File(pending, "balance.rvx").createNewFile();
        new File(pending, "zuma.rvx").createNewFile();
        new File(pending, "readme.txt").createNewFile();
        check(VpodNotices.pendingNames(pending).equals("balance, zuma"),
                "pending scan names the waiting extensions, ignoring other files");
        check(VpodNotices.pendingNames(new File(work, "absent")).isEmpty(),
                "pending scan is empty when the folder is absent");
        new File(pending, "balance.rvx").delete();
        new File(pending, "zuma.rvx").delete();
        check(VpodNotices.pendingNames(pending).isEmpty(),
                "pending scan is empty once the restart applied the files");

        System.out.println(failures == 0 ? "notice-self-test: PASS" : "notice-self-test: FAIL (" + failures + ")");
        if (failures > 0) System.exit(1);
    }
}
