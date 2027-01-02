package org.vpod.classic;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Host side of the shared Gaming Extras capability (docs/GAMING-EXTRAS.md):
 * save states, pause, and rewind for the Classic guest. Commands are written
 * atomically via gx.cmd.tmp -> gx.cmd and status is read from gx.state.
 */
final class VpodGamingExtras {
    static final String PREF_KEY = "gaming_extras";

    static final class State {
        boolean enabled;
        boolean paused;
        String last = "";
        List<String> slots = new ArrayList<>();
        int rewindFrames;
        int rewindBytes;
        int rewindSpanMs;
        int captureUs;

        static State parse(String text) {
            if (text == null || text.isEmpty()) return null;
            Map<String, String> kv = new HashMap<>();
            for (String line : text.split("\n")) {
                int eq = line.indexOf('=');
                if (eq <= 0) continue;
                kv.put(line.substring(0, eq).trim(), line.substring(eq + 1).trim());
            }
            if (!kv.containsKey("enabled")) return null;
            State s = new State();
            s.enabled = "1".equals(kv.get("enabled"));
            s.paused = "1".equals(kv.get("paused"));
            String last = kv.get("last");
            s.last = last == null ? "" : last;
            String rawSlots = kv.get("slots");
            if (rawSlots != null && !rawSlots.isEmpty()) {
                for (String item : rawSlots.split(",")) {
                    if (!item.isEmpty()) s.slots.add(item);
                }
            }
            s.rewindFrames = parseInt(kv.get("rewind_frames"));
            s.rewindBytes = parseInt(kv.get("rewind_bytes"));
            s.rewindSpanMs = parseInt(kv.get("rewind_span_ms"));
            s.captureUs = parseInt(kv.get("capture_us"));
            return s;
        }

        String summary() {
            List<String> parts = new ArrayList<>();
            if (paused) parts.add("Paused");
            if (rewindFrames > 0) {
                parts.add(String.format(Locale.ROOT, "%.0fs rewind", rewindSpanMs / 1000.0));
            }
            StringBuilder out = new StringBuilder();
            for (int i = 0; i < parts.size(); i++) {
                if (i > 0) out.append(" \u00B7 ");
                out.append(parts.get(i));
            }
            return out.toString();
        }

        private static int parseInt(String v) {
            if (v == null || v.isEmpty()) return 0;
            try { return Integer.parseInt(v); } catch (NumberFormatException e) { return 0; }
        }
    }

    private VpodGamingExtras() {}

    static boolean defaultOn(boolean playFlavour) {
        return playFlavour;
    }

    static boolean isEnabled(boolean storedPresent, boolean storedValue, boolean playFlavour) {
        return storedPresent ? storedValue : defaultOn(playFlavour);
    }

    /** Valid runner slot names: lowercase [a-z0-9_-], length 1..24. */
    static boolean validSlot(String name) {
        if (name == null || name.isEmpty() || name.length() > 24) return false;
        for (int i = 0; i < name.length(); i++) {
            char c = name.charAt(i);
            boolean ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                    || c == '-' || c == '_';
            if (!ok) return false;
        }
        return true;
    }

    static String formatCommand(int seq, String verb, String arg) {
        if (arg == null || arg.isEmpty()) return seq + " " + verb + "\n";
        return seq + " " + verb + " " + arg + "\n";
    }

    static int send(File tmpDir, int seq, String verb, String arg) throws IOException {
        int next = seq + 1;
        if (!tmpDir.isDirectory() && !tmpDir.mkdirs()) {
            throw new IOException("Cannot create " + tmpDir);
        }
        File tmp = new File(tmpDir, "gx.cmd.tmp");
        File dst = new File(tmpDir, "gx.cmd");
        byte[] data = formatCommand(next, verb, arg).getBytes(StandardCharsets.UTF_8);
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(data);
            out.getFD().sync();
        }
        if (dst.exists()) dst.delete();
        if (!tmp.renameTo(dst)) {
            tmp.delete();
            throw new IOException("Cannot write " + dst);
        }
        return next;
    }

    static State readState(File tmpDir) {
        File state = new File(tmpDir, "gx.state");
        if (!state.isFile()) return null;
        try (FileInputStream in = new FileInputStream(state)) {
            byte[] buf = new byte[4096];
            int n = in.read(buf);
            if (n <= 0) return null;
            return State.parse(new String(Arrays.copyOf(buf, n), StandardCharsets.UTF_8));
        } catch (IOException e) {
            return null;
        }
    }
}
