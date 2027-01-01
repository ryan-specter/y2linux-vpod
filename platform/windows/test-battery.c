/* Portable unit test for the Windows host battery passthrough mapping,
 * contract JSON writer and settings persistence (vpod_battery.c).
 *
 *   clang -O2 -std=gnu99 -Wall -Wextra -Werror -Isrc test-battery.c \
 *       src/vpod_battery.c -o /tmp/test-battery && /tmp/test-battery
 */
#include "vpod_battery.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_PID() _getpid()
#define TEST_TMP() (getenv("TEMP") ? getenv("TEMP") : ".")
#else
#include <sys/stat.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0755)
#define TEST_PID() getpid()
#define TEST_TMP() "/tmp"
#endif

static void read_file(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
}

int main(void) {
    char root[400];
    snprintf(root, sizeof root, "%s/vpod-win-battery-%ld", TEST_TMP(), (long)TEST_PID());
    TEST_MKDIR(root);
    char json_path[600], supply_dir[600], ac_dir[640], ac_path[680], settings[600];
    snprintf(json_path, sizeof json_path, "%s/power.json", root);
    snprintf(supply_dir, sizeof supply_dir, "%s/power_supply", root);
    snprintf(ac_dir, sizeof ac_dir, "%s/AC", supply_dir);
    snprintf(ac_path, sizeof ac_path, "%s/online", ac_dir);
    snprintf(settings, sizeof settings, "%s/settings.ini", root);
    TEST_MKDIR(supply_dir);
    TEST_MKDIR(ac_dir);

    VpodBatteryReading r;
    char buf[512];

    /* Charging on AC: BatteryFlag high|charging (9), AC online (1), 63 %. */
    vpod_battery_map(1, 9, 63, &r);
    assert(r.present && r.external && r.charging && !r.full && r.percent == 63);
    assert(strcmp(r.status, "Charging") == 0);
    assert(vpod_battery_publish(json_path, supply_dir, 1, &r) == 0);
    read_file(json_path, buf, sizeof buf);
    assert(strcmp(buf, "{\"battery\":{\"has_battery\":true,\"external_power\":true,"
                       "\"charging\":true,\"percent\":63,\"status\":\"Charging\","
                       "\"full_latched\":false}}\n") == 0);
    read_file(ac_path, buf, sizeof buf);
    assert(strcmp(buf, "0\n") == 0); /* no USB passthrough: cable switch off */

    /* On battery: flag high (1), AC offline (0), 63 %. */
    vpod_battery_map(0, 1, 63, &r);
    assert(r.present && !r.external && !r.charging && r.percent == 63);
    assert(strcmp(r.status, "Discharging") == 0);
    assert(vpod_battery_publish(json_path, supply_dir, 1, &r) == 0);
    read_file(json_path, buf, sizeof buf);
    assert(strcmp(buf, "{\"battery\":{\"has_battery\":true,\"external_power\":false,"
                       "\"charging\":false,\"percent\":63,\"status\":\"Discharging\","
                       "\"full_latched\":false}}\n") == 0);

    /* Full on AC: flag high (1), AC online (1), 100 %. */
    vpod_battery_map(1, 1, 100, &r);
    assert(r.present && r.external && !r.charging && r.full && r.percent == 100);
    assert(strcmp(r.status, "Full") == 0);
    assert(vpod_battery_publish(json_path, supply_dir, 1, &r) == 0);
    read_file(json_path, buf, sizeof buf);
    assert(strcmp(buf, "{\"battery\":{\"has_battery\":true,\"external_power\":true,"
                       "\"charging\":false,\"percent\":100,\"status\":\"Full\","
                       "\"full_latched\":true}}\n") == 0);

    /* Plugged in, not charging (charge limit) below full: external only. */
    vpod_battery_map(1, 1, 80, &r);
    assert(r.present && r.external && !r.charging && !r.full && r.percent == 80);
    assert(strcmp(r.status, "Not charging") == 0);

    /* No battery / unknown flags / unknown percent: 100 % on battery. */
    vpod_battery_map(1, 128, 255, &r);
    assert(!r.present && r.percent == 100 && !r.external && !r.charging);
    assert(strcmp(r.status, "Discharging") == 0);
    assert(vpod_battery_publish(json_path, supply_dir, 1, &r) == 0);
    read_file(json_path, buf, sizeof buf);
    assert(strcmp(buf, "{\"battery\":{\"has_battery\":false}}\n") == 0);
    vpod_battery_map(1, 255, 50, &r);
    assert(!r.present && r.percent == 100);
    vpod_battery_map(1, 9, 255, &r);
    assert(!r.present && r.percent == 100);

    /* Toggle off: enabled:false, whatever the reading. */
    vpod_battery_map(1, 9, 63, &r);
    assert(vpod_battery_publish(json_path, supply_dir, 0, &r) == 0);
    read_file(json_path, buf, sizeof buf);
    assert(strcmp(buf, "{\"battery\":{\"enabled\":false}}\n") == 0);

    /* Settings: default ON, off persists, other keys kept. */
    assert(vpod_battery_setting_load(settings) == 1);
    assert(vpod_battery_setting_save(settings, 0) == 0);
    assert(vpod_battery_setting_load(settings) == 0);
    {
        FILE *f = fopen(settings, "ab");
        assert(f != NULL);
        fputs("theme=dark\n", f);
        fclose(f);
    }
    assert(vpod_battery_setting_save(settings, 1) == 0);
    assert(vpod_battery_setting_load(settings) == 1);
    read_file(settings, buf, sizeof buf);
    assert(strstr(buf, "theme=dark") != NULL);
    assert(strstr(buf, "battery_passthrough=1") != NULL);

    printf("test-battery: PASS (map, contract JSON, cable-off supply, settings)\n");
    return 0;
}
