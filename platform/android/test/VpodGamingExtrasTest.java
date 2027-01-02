package org.vpod.classic;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** Host check for VpodGamingExtras settings, gx.cmd atomic write and gx.state parsing. */
public final class VpodGamingExtrasTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        File tmp = new File(args[0]);
        check(!VpodGamingExtras.defaultOn(false), "regular vPod defaults off");
        check(VpodGamingExtras.defaultOn(true), "vPod Play defaults on");
        check(!VpodGamingExtras.isEnabled(false, true, false), "unset regular stays off");
        check(VpodGamingExtras.isEnabled(false, false, true), "unset Play stays on");
        check(VpodGamingExtras.isEnabled(true, true, false), "explicit on overrides regular");
        check(!VpodGamingExtras.isEnabled(true, false, true), "explicit off overrides Play");

        check(VpodGamingExtras.validSlot("slot_1-a"), "valid slot");
        check(!VpodGamingExtras.validSlot("Bad Slot"), "reject invalid slot");
        check(!VpodGamingExtras.validSlot(""), "reject empty slot");

        int seq = VpodGamingExtras.send(tmp, 3, "save", "slot1");
        check(seq == 4, "seq increments");
        String cmd = new String(Files.readAllBytes(new File(tmp, "gx.cmd").toPath()), StandardCharsets.UTF_8);
        check(cmd.equals("4 save slot1\n"), "gx.cmd format: " + cmd);
        check(!new File(tmp, "gx.cmd.tmp").exists(), "temp file renamed away");

        String stateText = "enabled=1\npaused=1\nlast=slot1\nslots=quick,slot1\n"
                + "rewind_frames=3\nrewind_bytes=4096\nrewind_span_ms=3000\ncapture_us=90\n";
        try (FileOutputStream out = new FileOutputStream(new File(tmp, "gx.state"))) {
            out.write(stateText.getBytes(StandardCharsets.UTF_8));
        }
        VpodGamingExtras.State st = VpodGamingExtras.readState(tmp);
        check(st != null && st.enabled && st.paused && "slot1".equals(st.last), "gx.state flags");
        check(st.slots.size() == 2 && "quick".equals(st.slots.get(0)), "gx.state slots");
        check(st.summary().contains("Paused") && st.summary().contains("3s rewind"), "summary: " + st.summary());
        System.out.println("PASS gaming-extras");
    }
}
