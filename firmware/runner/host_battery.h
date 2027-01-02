/* Generic host battery/charging contract for the Classic runner.
 *
 * The host publishes its battery in the JSON document PODIUM_POWER_JSON
 * points at (default /run/y2/power.json), in its "battery" object. The Y2
 * fields (percent, status, charging, full_latched, voltage_uv,
 * anchor_percent) keep their meaning. A general-purpose host adds:
 *
 *   "has_battery": false    the host has no battery -> 100 % on battery
 *   "external_power": bool  on mains/charger; authoritative for the battery
 *                           path with no USB cable switch (absent = the live
 *                           cable switch, the Y2 rule)
 *   "enabled": false        the user turned battery passthrough off ->
 *                           fixed 100 % on battery
 *
 * Full contract and state table: docs/BATTERY-PASSTHROUGH.md.
 *
 * Header-only and pure (like battery_anchor.h and pmu_cable.h) so the runner
 * and the hermetic test exercise the same decision. */
#ifndef PODIUM_HOST_BATTERY_H
#define PODIUM_HOST_BATTERY_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battery_anchor.h"

/* What the battery object resolved to. state is the runner's charge letter:
 * 'u' on battery, 'c' charging, 'f' full (100 % Charged), 'r' external power
 * without charging. contract is 1 when the object used a generic field
 * (external_power, has_battery or enabled), which tells the runner the JSON
 * owns external power and the cable-switch edge poll must not run every tick. */
struct host_battery_reading {
    int percent;
    char state;
    int contract;
};

/* Find "key": in the "battery" object and return the text after the colon. */
static inline const char *host_battery_field(const char *json, const char *key) {
    const char *b = strstr(json, "\"battery\"");
    char pattern[48];

    if (!b) return NULL;
    snprintf(pattern, sizeof pattern, "\"%s\":", key);
    b = strstr(b, pattern);
    return b ? b + strlen(pattern) : NULL;
}

/* Read a JSON true/false after optional whitespace; 1 when it parsed. */
static inline int host_battery_bool(const char *v, int *out) {
    while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') v++;
    if (!strncmp(v, "true", 4)) { *out = 1; return 1; }
    if (!strncmp(v, "false", 5)) { *out = 0; return 1; }
    return 0;
}

/* Resolve the battery object into a shown percent and charge letter. cable is
 * the live USB cable switch (1 = cable present), mark_on the Y2 end-of-charge
 * finish mark (/run/podium/charged). Returns 0 when the object gave a reading,
 * -1 otherwise (the caller falls back to the front-end %NNN frames). */
static inline int host_battery_parse(const char *json, int cable, int mark_on,
                                     struct host_battery_reading *out) {
    const char *battery = strstr(json, "\"battery\"");
    const char *v;
    int enabled = 1, has_battery = 1, external = cable, external_known = 0;
    int charging = 0, charging_known = 0, full = 0;
    int pct, uv = -1, anchor, shown;

    if (!battery) return -1;
    if ((v = host_battery_field(json, "enabled")) != NULL)
        (void)host_battery_bool(v, &enabled);
    if ((v = host_battery_field(json, "has_battery")) != NULL)
        (void)host_battery_bool(v, &has_battery);
    if ((v = host_battery_field(json, "external_power")) != NULL &&
        host_battery_bool(v, &external))
        external_known = 1;
    if ((v = host_battery_field(json, "charging")) != NULL &&
        host_battery_bool(v, &charging))
        charging_known = 1;
    v = host_battery_field(json, "status");
    if (v) {
        while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') v++;
        if (!strncmp(v, "\"Full\"", 6))
            full = 1;
        else if (!charging_known && !strncmp(v, "\"Charging\"", 10)) {
            charging = 1;
            charging_known = 1;
        } else if (!charging_known && (!strncmp(v, "\"Not charging\"", 14) ||
                                       !strncmp(v, "\"Discharging\"", 13))) {
            charging = 0;
            charging_known = 1;
        }
    }
    v = host_battery_field(json, "full_latched");
    if (v) {
        int latched = 0;
        if (host_battery_bool(v, &latched) && latched && !charging)
            full = 1;
    }
    out->contract = external_known || host_battery_field(json, "enabled") ||
                    host_battery_field(json, "has_battery");
    /* Passthrough off and a host with no battery both show a fixed 100 % on
     * battery: no bolt, no Charged mark, whatever else the object says. */
    if (!enabled || !has_battery) {
        out->percent = 100;
        out->state = 'u';
        return 0;
    }
    v = host_battery_field(json, "percent");
    if (!v || *v < '0' || *v > '9') return -1;
    pct = atoi(v);
    v = host_battery_field(json, "voltage_uv");
    if (v && *v >= '0') uv = atoi(v);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    anchor = podium_full_anchor(battery);
    shown = podium_full_scaled(pct, anchor);
    /* External power alone is not charging: a host on a charge limit reports
     * external_power:true, charging:false below full, which is 'r' (external,
     * not charging). A charging bit cannot outlive an unplug. */
    if (!external) {
        out->state = 'u';
        out->percent = shown;
        return 0;
    }
    /* Full on external power: the host says Full/full_latched, the gauge is
     * 100 % (99 % only on the legacy Y2 gauge, which rests at 99 % when the
     * cell is full), or the Y2 finish mark sits on a high pack. */
    if (full ||
        (external_known ? pct >= 100 : pct >= 99) ||
        (mark_on && (pct >= 90 || uv >= 4000000))) {
        out->state = 'f';
        out->percent = 100;
    } else if (external_known && charging_known && !charging) {
        out->state = 'r';
        out->percent = shown;
    } else {
        out->state = 'c';
        out->percent = shown;
    }
    return 0;
}

#endif
