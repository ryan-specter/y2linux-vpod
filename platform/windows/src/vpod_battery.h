/* Host battery/charging passthrough for the vPod Windows host.
 *
 * Maps GetSystemPowerStatus() into the shared runner battery contract
 * (firmware/runner/host_battery.h, docs/BATTERY-PASSTHROUGH.md), written to
 * the JSON document PODIUM_POWER_JSON points at, and persists the opt-out
 * toggle (default ON). */
#ifndef VPOD_BATTERY_H
#define VPOD_BATTERY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int  present;    /* host has a battery */
    int  percent;    /* 0..100 */
    int  charging;
    int  full;
    int  external;   /* on AC power */
    char status[16]; /* Charging | Discharging | Full | Not charging */
} VpodBatteryReading;

/* Map GetSystemPowerStatus() fields (ACLineStatus, BatteryFlag,
 * BatteryLifePercent; -1 or 255 when unknown) into a reading. No battery,
 * unknown flags or an unknown percent give 100 % on battery (no bolt, no
 * Charged). */
void vpod_battery_map(int ac_line_status, int battery_flag, int life_percent,
                      VpodBatteryReading *out);

/* Write the contract JSON (has_battery / external_power / charging / percent
 * / status / full_latched, or enabled:false for the toggle off, or
 * has_battery:false) and an offline AC supply under supply_dir so the
 * runner's USB cable switch stays off. Returns 0 on success. */
int vpod_battery_publish(const char *power_json_path, const char *supply_dir,
                         int enabled, const VpodBatteryReading *r);

/* Settings file: battery_passthrough=1|0; default 1 (on). */
int vpod_battery_setting_load(const char *settings_path);
int vpod_battery_setting_save(const char *settings_path, int enabled);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_BATTERY_H */
