/* Host battery/charging passthrough for the vPod Windows host. */
#include "vpod_battery.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
static int replace_file(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}
#else
static int replace_file(const char *from, const char *to) {
    return rename(from, to);
}
#endif

static int write_atomic(const char *path, const char *text) {
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    size_t len = strlen(text);
    int ok = (fwrite(text, 1, len, f) == len);
    if (fclose(f) != 0) ok = 0;
    if (!ok || replace_file(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

void vpod_battery_map(int ac_line_status, int battery_flag, int life_percent,
                      VpodBatteryReading *out) {
    memset(out, 0, sizeof *out);
    out->percent = 100;
    snprintf(out->status, sizeof out->status, "Discharging");
    /* 128 = no system battery, 255 = unknown flags. */
    if (battery_flag < 0 || battery_flag == 255 || (battery_flag & 128)) return;
    if (life_percent < 0 || life_percent > 100) return;
    int charging = (battery_flag & 8) != 0;
    int ac = (ac_line_status == 1) || (ac_line_status == 255 && charging);
    if (charging) ac = 1;
    out->present = 1;
    out->percent = life_percent;
    out->external = ac;
    out->charging = ac && charging;
    out->full = ac && !charging && life_percent >= 100;
    if (out->charging) snprintf(out->status, sizeof out->status, "Charging");
    else if (out->full) snprintf(out->status, sizeof out->status, "Full");
    else if (ac) snprintf(out->status, sizeof out->status, "Not charging");
}

int vpod_battery_publish(const char *power_json_path, const char *supply_dir,
                         int enabled, const VpodBatteryReading *r) {
    char path[1400], json[512];
    snprintf(path, sizeof path, "%s/AC/online", supply_dir);
    if (write_atomic(path, "0\n") != 0) return -1;
    if (!enabled)
        return write_atomic(power_json_path, "{\"battery\":{\"enabled\":false}}\n");
    if (!r->present)
        return write_atomic(power_json_path, "{\"battery\":{\"has_battery\":false}}\n");
    snprintf(json, sizeof json,
             "{\"battery\":{\"has_battery\":true,\"external_power\":%s,\"charging\":%s,"
             "\"percent\":%d,\"status\":\"%s\",\"full_latched\":%s}}\n",
             r->external ? "true" : "false", r->charging ? "true" : "false",
             r->percent, r->status, r->full ? "true" : "false");
    return write_atomic(power_json_path, json);
}

int vpod_battery_setting_load(const char *settings_path) {
    FILE *f = settings_path && *settings_path ? fopen(settings_path, "rb") : NULL;
    if (!f) return 1;
    char line[256];
    int val = 1;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "battery_passthrough=", 20) == 0) {
            const char *v = line + 20;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '0' || *v == 'f' || *v == 'F' || *v == 'n' || *v == 'N') val = 0;
            else if (*v == '1' || *v == 't' || *v == 'T' || *v == 'y' || *v == 'Y') val = 1;
        }
    }
    fclose(f);
    return val;
}

int vpod_battery_setting_save(const char *settings_path, int enabled) {
    if (!settings_path || !*settings_path) return -1;
    char tmp[1300], line[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", settings_path);
    FILE *out = fopen(tmp, "wb");
    if (!out) return -1;
    FILE *in = fopen(settings_path, "rb");
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, "battery_passthrough=", 20) == 0) continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "battery_passthrough=%d\n", enabled ? 1 : 0);
    int ok = (fclose(out) == 0);
    if (!ok || replace_file(tmp, settings_path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}
