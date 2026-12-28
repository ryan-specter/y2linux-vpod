#!/bin/sh
# ir_osos_battery_state: bolt under 100% on a charge source; plug at 100%,
# full_latched or podium-charge's end-of-charge mark on a high pack.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/mark.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "iridium-osos.h"

static const char *charged_path;
static const char *tmproot;

static void expect(const char *label, const char *json, int want_pct, int want_mark,
                   int touch_charged)
{
    if (touch_charged) {
        FILE *cf = fopen(charged_path, "w");
        if (cf)
            fclose(cf);
    } else
        remove(charged_path);

    char path[512];
    snprintf(path, sizeof path, "%s/power.json", tmproot);
    FILE *f = fopen(path, "w");
    if (!f) {
        perror(path);
        exit(1);
    }
    fputs(json, f);
    fclose(f);

    int pct = -2, mark = -2;
    setenv("IRIDIUM_POWER_JSON", path, 1);
    setenv("IRIDIUM_CHARGED_PATH", charged_path, 1);
    ir_osos_battery_state(&pct, &mark);
    if (pct != want_pct || mark != want_mark) {
        fprintf(stderr, "%s: got pct=%d mark=%d, want pct=%d mark=%d\n",
                label, pct, mark, want_pct, want_mark);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <tmpdir> <charged-file>\n", argv[0]);
        return 1;
    }
    tmproot = argv[1];
    charged_path = argv[2];

    expect("rest-50", "{\"battery\":{\"percent\":50,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 50, IR_BATT_BOLT, 1);
    expect("charging-40-charged", "{\"battery\":{\"percent\":40,\"status\":\"Charging\","
           "\"charging\":true,\"full_latched\":false}}", 40, IR_BATT_BOLT, 1);
    expect("full-latched", "{\"battery\":{\"percent\":99,\"status\":\"Charging\","
           "\"charging\":true,\"full_latched\":true}}", 100, IR_BATT_PLUG, 0);
    expect("full-status", "{\"battery\":{\"percent\":100,\"status\":\"Full\","
           "\"charging\":false,\"full_latched\":true}}", 100, IR_BATT_PLUG, 0);
    expect("finish-96", "{\"battery\":{\"percent\":96,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 100, IR_BATT_PLUG, 1);
    expect("finish-92", "{\"battery\":{\"percent\":92,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 100, IR_BATT_PLUG, 1);
    expect("finish-89", "{\"battery\":{\"percent\":89,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 89, IR_BATT_BOLT, 1);
    expect("finish-80", "{\"battery\":{\"percent\":80,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 80, IR_BATT_BOLT, 0);
    expect("full-not-charging", "{\"battery\":{\"percent\":100,\"status\":\"Not charging\","
           "\"charging\":false,\"full_latched\":false}}", 100, IR_BATT_PLUG, 0);
    expect("unplugged-80", "{\"battery\":{\"percent\":80,\"status\":\"Discharging\","
           "\"charging\":false,\"full_latched\":false}}", 80, IR_BATT_NONE, 0);
    expect("unplugged-stale-mark", "{\"battery\":{\"percent\":95,\"status\":\"Discharging\","
           "\"charging\":false,\"full_latched\":false}}", 95, IR_BATT_NONE, 1);
    return 0;
}
EOF

cc -std=gnu99 -O2 -Wall -Wextra -I"$poc" -o "$tmp/mark" "$tmp/mark.c" || exit 1
"$tmp/mark" "$tmp" "$tmp/charged" || { echo "test-iridium-battery-mark: FAIL" >&2; exit 1; }
echo "test-iridium-battery-mark: PASS"