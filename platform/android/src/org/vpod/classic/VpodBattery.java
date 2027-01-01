package org.vpod.classic;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.Charset;

/**
 * Maps the Android battery broadcast to the runner's host power contract
 * (docs/BATTERY-PASSTHROUGH.md, PODIUM_POWER_JSON): has_battery,
 * external_power, charging, percent, status and full_latched. Plain Java so
 * test-battery.sh can run it on a computer.
 */
final class VpodBattery {
    /** BatteryManager.EXTRA_STATUS values. */
    static final int STATUS_CHARGING = 2;
    static final int STATUS_DISCHARGING = 3;
    static final int STATUS_NOT_CHARGING = 4;
    static final int STATUS_FULL = 5;
    private static final Charset UTF8 = Charset.forName("UTF-8");

    /** The user turned passthrough off: fixed 100 % on battery. */
    static final VpodBattery DISABLED =
            new VpodBattery(false, false, 100, "Discharging", false, false, false, -1);
    /** No battery or no reading yet: fixed 100 % on battery. */
    static final VpodBattery ABSENT =
            new VpodBattery(false, true, 100, "Discharging", false, false, false, -1);

    final boolean hasBattery;
    final boolean enabled;
    final int percent;
    final String status;
    final boolean charging;
    final boolean full;
    final boolean externalPower;
    final int voltageUv;

    private VpodBattery(boolean hasBattery, boolean enabled, int percent, String status,
                        boolean charging, boolean full, boolean externalPower, int voltageUv) {
        this.hasBattery = hasBattery;
        this.enabled = enabled;
        this.percent = percent;
        this.status = status;
        this.charging = charging;
        this.full = full;
        this.externalPower = externalPower;
        this.voltageUv = voltageUv;
    }

    /**
     * One battery reading. level/scale come from EXTRA_LEVEL/EXTRA_SCALE,
     * status from EXTRA_STATUS, pluggedBits from EXTRA_PLUGGED (AC/USB/wireless),
     * voltageMv from EXTRA_VOLTAGE. present is EXTRA_PRESENT: an AC-powered
     * device without a battery reports 100 % and no charger state.
     */
    static VpodBattery fromBroadcast(boolean enabled, boolean present, int level, int scale,
                                     int status, int pluggedBits, int voltageMv) {
        if (!enabled) return DISABLED;
        if (!present || scale <= 0 || level < 0) return ABSENT;
        int pct = Math.round(level * 100f / scale);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        boolean external = pluggedBits != 0;
        boolean charging = external && status == STATUS_CHARGING;
        boolean full = external && status == STATUS_FULL;
        String st = charging ? "Charging" : full ? "Full" : external ? "Not charging" : "Discharging";
        int uv = voltageMv > 0 ? voltageMv * 1000 : -1;
        return new VpodBattery(true, true, pct, st, charging, full, external, uv);
    }

    String toJson() {
        if (!enabled) return "{\"battery\":{\"enabled\":false}}";
        if (!hasBattery) return "{\"battery\":{\"has_battery\":false}}";
        StringBuilder b = new StringBuilder(160);
        b.append("{\"battery\":{\"has_battery\":true,\"external_power\":").append(externalPower)
                .append(",\"charging\":").append(charging)
                .append(",\"percent\":").append(percent)
                .append(",\"status\":\"").append(status).append('"')
                .append(",\"full_latched\":").append(full);
        if (voltageUv > 0) b.append(",\"voltage_uv\":").append(voltageUv);
        b.append("}}");
        return b.toString();
    }

    /** Write the power file through a temporary name, so a reader never sees half a file. */
    void write(File file) throws IOException {
        File dir = file.getParentFile();
        if (dir != null && !dir.isDirectory() && !dir.mkdirs()) {
            throw new IOException("Cannot create " + dir);
        }
        File tmp = new File(dir, file.getName() + ".new");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(toJson().getBytes(UTF8));
        }
        if (!tmp.renameTo(file)) {
            if (!file.delete() || !tmp.renameTo(file)) throw new IOException("Cannot write " + file);
        }
    }
}
