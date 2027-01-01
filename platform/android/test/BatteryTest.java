package org.vpod.classic;

import java.io.File;
import java.nio.file.Files;

/** Host check of VpodBattery against docs/BATTERY-PASSTHROUGH.md; run with test-battery.sh. */
public final class BatteryTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        // Charging at 42 % on USB: real percent, external power, bolt.
        VpodBattery chg = VpodBattery.fromBroadcast(true, true, 42, 100, VpodBattery.STATUS_CHARGING, 2, 4050);
        check(chg.percent == 42, "charging percent");
        check("Charging".equals(chg.status) && chg.charging && !chg.full && chg.externalPower && chg.hasBattery, "charging flags");
        check(chg.toJson().equals("{\"battery\":{\"has_battery\":true,\"external_power\":true,\"charging\":true,"
                + "\"percent\":42,\"status\":\"Charging\",\"full_latched\":false,\"voltage_uv\":4050000}}"),
                "charging json: " + chg.toJson());

        // Full on AC: 100 %, Charged (Full, full_latched, external power).
        VpodBattery full = VpodBattery.fromBroadcast(true, true, 100, 100, VpodBattery.STATUS_FULL, 1, 4200);
        check(full.percent == 100 && "Full".equals(full.status) && full.full && !full.charging && full.externalPower, "full");
        check(full.toJson().contains("\"status\":\"Full\"") && full.toJson().contains("\"full_latched\":true")
                && full.toJson().contains("\"external_power\":true"), "full json: " + full.toJson());

        // On battery: real percent, no bolt.
        VpodBattery dis = VpodBattery.fromBroadcast(true, true, 55, 100, VpodBattery.STATUS_DISCHARGING, 0, 3800);
        check(dis.percent == 55 && "Discharging".equals(dis.status) && !dis.charging && !dis.full && !dis.externalPower, "discharging");
        check(dis.toJson().contains("\"external_power\":false") && dis.toJson().contains("\"percent\":55"), "discharging json");

        // Plugged but not charging (charge limit): external power, not charging.
        VpodBattery idle = VpodBattery.fromBroadcast(true, true, 80, 100, VpodBattery.STATUS_NOT_CHARGING, 1, 3900);
        check(idle.percent == 80 && "Not charging".equals(idle.status) && !idle.charging && !idle.full && idle.externalPower, "not charging");
        check(idle.toJson().contains("\"status\":\"Not charging\"") && idle.toJson().contains("\"charging\":false"), "not charging json");

        // AC-only device without a battery: has_battery:false -> 100 % on battery.
        VpodBattery none = VpodBattery.fromBroadcast(true, false, 100, 100, VpodBattery.STATUS_FULL, 1, -1);
        check(none.toJson().equals("{\"battery\":{\"has_battery\":false}}"), "no battery json: " + none.toJson());

        // No reading yet.
        VpodBattery unknown = VpodBattery.fromBroadcast(true, true, -1, 0, 1, 0, -1);
        check(unknown.toJson().equals("{\"battery\":{\"has_battery\":false}}"), "unknown reading json");

        // Toggle off while charging: enabled:false -> 100 % on battery.
        VpodBattery off = VpodBattery.fromBroadcast(false, true, 42, 100, VpodBattery.STATUS_CHARGING, 2, 4050);
        check(off.toJson().equals("{\"battery\":{\"enabled\":false}}"), "toggle off json: " + off.toJson());

        // Scale other than 100 and clamping.
        VpodBattery scaled = VpodBattery.fromBroadcast(true, true, 1, 3, VpodBattery.STATUS_DISCHARGING, 0, -1);
        check(scaled.percent == 33, "scale 1/3");
        VpodBattery over = VpodBattery.fromBroadcast(true, true, 120, 100, VpodBattery.STATUS_DISCHARGING, 0, -1);
        check(over.percent == 100, "clamp");

        // Atomic write leaves the file at the requested path.
        File dir = new File(args[0], "run");
        File f = new File(dir, "power.json");
        chg.write(f);
        String s = new String(Files.readAllBytes(f.toPath()), "UTF-8");
        check(s.equals(chg.toJson()), "written file: " + s);
        check(!new File(dir, "power.json.new").exists(), "temp file gone");
        off.write(f);
        check(new String(Files.readAllBytes(f.toPath()), "UTF-8").equals("{\"battery\":{\"enabled\":false}}"), "rewritten off file");
        System.out.println("battery-self-test: PASS (charging, full, on-battery, not-charging, no-battery, unknown, off, scale, write)");
    }
}
