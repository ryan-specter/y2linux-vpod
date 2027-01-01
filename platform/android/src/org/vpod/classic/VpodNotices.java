package org.vpod.classic;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Guest restart/stop notices (docs/GUEST-RESTART-NOTICES.md): one copy table
 * for what finished, what happens next, and when the user is told. English
 * only today — this host has no resource localisation yet; when it gains one,
 * this file is the swap.
 *
 * Copy rules: name the thing by its catalog name, say what the user sees next
 * ("vPod will restart to finish installing it"), never the plumbing words
 * (staged, apply, daemon). One sentence per fact.
 */
public final class VpodNotices {
    private VpodNotices() {}

    /** Names of the catalog items waiting in the pending folder: .rvx
     * extensions plus .zip / .remove game, app and click-wheel items, joined
     * with ", ". Empty when the folder is absent or empty. */
    public static String pendingNames(File pendingFolder) {
        File[] waiting = pendingFolder.listFiles();
        if (waiting == null) return "";
        List<String> names = new ArrayList<>();
        for (File f : waiting) {
            String name = f.getName();
            if (name.endsWith(".rvx")) {
                names.add(name.substring(0, name.length() - 4));
            } else if (name.endsWith(".zip") || name.endsWith(".remove")) {
                String stem = name.substring(0, name.length() - (name.endsWith(".zip") ? 4 : 7));
                int dot = stem.lastIndexOf('.');
                if (dot > 0) names.add(stem.substring(0, dot));
            }
        }
        Collections.sort(names, String.CASE_INSENSITIVE_ORDER);
        StringBuilder out = new StringBuilder();
        for (String name : names) {
            if (out.length() > 0) out.append(", ");
            out.append(name);
        }
        return out.toString();
    }

    /** Title for a catalog item whose download finished before the ask. */
    public static String finishInstallTitle(String name) {
        return "Finish installing " + name + "?";
    }

    /** The ask before an install starts (Get More, docs/GUEST-RESTART-NOTICES.md). */
    public static String installAskTitle(String name) {
        return "Install " + name + "?";
    }

    /** The ask before an install starts: what happens next. */
    public static String installBeforeBody() {
        return "vPod will restart to finish installing it. Your music and settings are kept.";
    }

    /** The confirm button for the install ask. */
    public static String installConfirmButton() {
        return "Install & Restart";
    }

    /** Title for the ask before removing an installed catalog item. */
    public static String removeAskTitle(String name) {
        return "Remove " + name + "?";
    }

    /** Body for the remove ask: what happens next. */
    public static String removeAskBody() {
        return "vPod will restart after removing it.";
    }

    /** The confirm button for the remove ask. */
    public static String removeConfirmButton() {
        return "Remove & Restart";
    }

    /** Confirmation after the restart completed a removal. */
    public static String removedLine(String name) {
        return "Removed " + name + " — vPod restarted.";
    }

    /** Body for any install ask: what happens next, one reassurance line. */
    public static String installAskBody() {
        return "vPod will restart to finish installing it. Your music and settings are kept.";
    }

    /** Title for a library import ask: how many files are waiting. */
    public static String importAskTitle(int n) {
        return n + (n == 1 ? " file imported" : " files imported");
    }

    /** Body for the library import ask. */
    public static String importAskBody() {
        return "vPod will restart to add them to your library.";
    }

    /** Confirmation after the restart completed the installs or the import. */
    public static String doneLine(String names) {
        return "Installed " + names + " — vPod restarted to finish.";
    }

    /** Confirmation for a library import that the restart completed. */
    public static String doneLibraryLine() {
        return "Library updated — vPod restarted.";
    }

    /** The needs-restart banner line while staged items wait for a restart. */
    public static String pendingLine(String names) {
        return "Restart vPod to install " + names + ".";
    }

    /** Inline announce before the runner stops for an install the guest asked for. */
    public static String guestRequestBefore(String names) {
        return "Finishing " + names + "… vPod will restart.";
    }
}
