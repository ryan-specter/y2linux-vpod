/* Hermetic test for the host battery/charging contract (host_battery.h),
 * the decision the Classic runner makes from PODIUM_POWER_JSON.
 *
 * Covers the legacy Y2 power.json rules (cable switch owns external power,
 * 99 % rests full) and the general-host fields (external_power, has_battery,
 * enabled, charging): on battery 'u', charging 'c' without any cable switch,
 * full 'f' at 100 % Charged, the unplug edge, a no-battery host at 100 % 'u'
 * with no Charged mark, and toggle off at 100 % 'u'. Build and run with
 * test-host-battery.sh; no player, no root, no file I/O except the anchor
 * override used by one case.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_battery.h"

static struct host_battery_reading parse(const char *json, int cable, int mark_on)
{
    struct host_battery_reading r = { -1, '?', 0 };
    int rc = host_battery_parse(json, cable, mark_on, &r);
    assert(rc == 0);
    return r;
}

static void expect(const char *json, int cable, int mark_on,
                   int pct, char state, int contract)
{
    struct host_battery_reading r = parse(json, cable, mark_on);
    if (r.percent != pct || r.state != state || r.contract != contract) {
        fprintf(stderr, "host battery: %s -> %d %c contract %d, want %d %c %d\n",
                json, r.percent, r.state, r.contract, pct, state, contract);
        assert(0);
    }
}

int main(void)
{
    /* ---- legacy Y2 power.json (no generic fields): contract stays 0 and the
     * behaviour is unchanged: the live cable switch owns external power,
     * 99 % on a cable is full, below 99 % on a cable is charging even when
     * the JSON says Not charging/Full, and the finish mark only counts on a
     * high pack. ---- */
    expect("{\"battery\":{\"percent\":80,\"status\":\"Charging\",\"charging\":true,\"full_latched\":false}}",
           1, 0, 80, 'c', 0);
    expect("{\"battery\":{\"percent\":98,\"status\":\"Charging\",\"charging\":true,\"full_latched\":true}}",
           1, 0, 98, 'c', 0);
    expect("{\"battery\":{\"percent\":99,\"status\":\"Full\",\"charging\":false,\"full_latched\":false}}",
           1, 0, 100, 'f', 0);
    expect("{\"battery\":{\"percent\":99,\"status\":\"Charging\",\"charging\":true,\"full_latched\":false}}",
           1, 0, 100, 'f', 0);          /* the Y2 gauge rests at 99 % when full */
    expect("{\"battery\":{\"percent\":98,\"status\":\"Not charging\",\"charging\":false,\"full_latched\":false}}",
           1, 0, 98, 'c', 0);
    expect("{\"battery\":{\"percent\":100,\"status\":\"Not charging\",\"charging\":false,\"full_latched\":false}}",
           1, 0, 100, 'f', 0);
    expect("{\"battery\":{\"percent\":80,\"status\":\"Full\",\"charging\":false,\"full_latched\":false}}",
           1, 0, 100, 'f', 0);
    expect("{\"battery\":{\"percent\":93,\"status\":\"Charging\",\"charging\":true,\"full_latched\":false,\"voltage_uv\":4061645}}",
           1, 1, 100, 'f', 0);          /* podium-charge finish mark on a high pack */
    expect("{\"battery\":{\"percent\":92,\"status\":\"Not charging\",\"charging\":false,\"full_latched\":false}}",
           1, 1, 100, 'f', 0);
    expect("{\"battery\":{\"percent\":80,\"status\":\"Charging\",\"charging\":true,\"full_latched\":false}}",
           0, 0, 80, 'u', 0);           /* unplugged wins over a stale Charging */
    expect("{\"battery\":{\"percent\":100,\"status\":\"Full\",\"charging\":false,\"full_latched\":true}}",
           0, 1, 100, 'u', 0);          /* full is a cable state; off the cable it is 'u' */
    {
        /* The finish anchor still scales the unplugged percent (Y2 rule). */
        static const char *A = "/tmp/test-host-battery-anchor";
        FILE *f = fopen(A, "w");
        assert(f != NULL && fputs("92\n", f) >= 0 && fclose(f) == 0);
        assert(setenv("PODIUM_FULL_ANCHOR", A, 1) == 0);
        expect("{\"battery\":{\"percent\":92,\"status\":\"Discharging\",\"charging\":false,\"full_latched\":false}}",
               0, 0, 100, 'u', 0);
        expect("{\"battery\":{\"percent\":46,\"status\":\"Discharging\",\"charging\":false,\"full_latched\":false}}",
               0, 0, 50, 'u', 0);
        remove(A);
        unsetenv("PODIUM_FULL_ANCHOR");
    }

    /* ---- general host contract: external_power/charging/has_battery/enabled
     * decide the state; the cable switch (0 on macOS/Windows stubs) is not
     * needed and cannot override external_power. ---- */
    /* On battery. */
    expect("{\"battery\":{\"percent\":57,\"external_power\":false,\"charging\":false,\"status\":\"Discharging\"}}",
           0, 0, 57, 'u', 1);
    expect("{\"battery\":{\"percent\":57,\"external_power\":false,\"charging\":false}}",
           1, 0, 57, 'u', 1);           /* external_power:false beats a cable switch at 1 */
    /* Charging with no cable switch (the macOS/Windows gap). */
    expect("{\"battery\":{\"percent\":57,\"external_power\":true,\"charging\":true,\"status\":\"Charging\"}}",
           0, 0, 57, 'c', 1);
    expect("{\"battery\":{\"percent\":57,\"external_power\": true,\"charging\": true}}",
           0, 0, 57, 'c', 1);           /* whitespace after the colon */
    expect("{\"battery\":{\"percent\":57,\"external_power\":true,\"status\":\"Charging\"}}",
           0, 0, 57, 'c', 1);           /* charging derived from status */
    expect("{\"battery\":{\"percent\":57,\"external_power\":true}}",
           0, 0, 57, 'c', 1);           /* charging unknown on external power: Y2 rule */
    expect("{\"battery\":{\"percent\":80,\"external_power\":true,\"charging\":true,\"status\":\"Not charging\"}}",
           0, 0, 80, 'c', 1);           /* the explicit charging bit wins */
    expect("{\"battery\":{\"percent\":80,\"external_power\":true,\"charging\":true,\"full_latched\":true}}",
           0, 0, 80, 'c', 1);           /* full_latched cannot make a charging pack full */
    expect("{\"battery\":{\"percent\":99,\"external_power\":true,\"charging\":true}}",
           0, 0, 99, 'c', 1);           /* 99 % still charging on a general host */
    /* Full on external power: 100 % Charged. */
    expect("{\"battery\":{\"percent\":100,\"external_power\":true,\"charging\":false,\"status\":\"Full\"}}",
           0, 0, 100, 'f', 1);
    expect("{\"battery\":{\"percent\":100,\"external_power\":true,\"charging\":false,\"status\":\"Not charging\"}}",
           0, 0, 100, 'f', 1);
    expect("{\"battery\":{\"percent\":98,\"external_power\":true,\"charging\":false,\"status\":\"Full\"}}",
           0, 0, 100, 'f', 1);          /* platform Full status is Charged at 100 % */
    expect("{\"battery\":{\"percent\":98,\"external_power\":true,\"charging\":false,\"full_latched\":true}}",
           0, 0, 100, 'f', 1);
    /* External power, not charging, not full: 'r' (no bolt, no forced 100 %). */
    expect("{\"battery\":{\"percent\":80,\"external_power\":true,\"charging\":false,\"status\":\"Not charging\"}}",
           0, 0, 80, 'r', 1);
    expect("{\"battery\":{\"percent\":80,\"external_power\":true,\"status\":\"Not charging\"}}",
           0, 0, 80, 'r', 1);
    expect("{\"battery\":{\"percent\":80,\"external_power\":true,\"charging\":false,\"status\":\"Discharging\"}}",
           0, 0, 80, 'r', 1);
    /* A charging bit cannot outlive an unplug. */
    expect("{\"battery\":{\"percent\":80,\"external_power\":false,\"charging\":true}}",
           1, 0, 80, 'u', 1);
    /* The unplug edge on a running host. */
    expect("{\"battery\":{\"percent\":57,\"external_power\":true,\"charging\":true}}",
           0, 0, 57, 'c', 1);
    expect("{\"battery\":{\"percent\":57,\"external_power\":false,\"charging\":false}}",
           0, 0, 57, 'u', 1);
    /* Explicit has_battery:true is a normal battery host. */
    expect("{\"battery\":{\"has_battery\":true,\"percent\":50,\"external_power\":false,\"charging\":false}}",
           0, 0, 50, 'u', 1);

    /* ---- a host with no battery: 100 % on battery, no bolt, no Charged,
     * whatever else the object claims or the cable/mark say. ---- */
    expect("{\"battery\":{\"has_battery\":false}}", 0, 0, 100, 'u', 1);
    expect("{\"battery\":{\"has_battery\":false,\"percent\":42,\"external_power\":true,"
           "\"charging\":true,\"status\":\"Charging\",\"full_latched\":true}}",
           1, 1, 100, 'u', 1);
    expect("{\"battery\":{\"percent\":42,\"has_battery\":false}}", 1, 0, 100, 'u', 1);

    /* ---- toggle off: fixed 100 % on battery, no bolt, no Charged, and back
     * on resumes the real reading. ---- */
    expect("{\"battery\":{\"enabled\":false}}", 0, 0, 100, 'u', 1);
    expect("{\"battery\":{\"enabled\":false,\"percent\":42,\"external_power\":true,"
           "\"charging\":true,\"status\":\"Full\",\"full_latched\":true}}",
           1, 1, 100, 'u', 1);
    expect("{\"battery\":{\"enabled\":true,\"percent\":57,\"external_power\":true,\"charging\":true}}",
           0, 0, 57, 'c', 1);
    expect("{\"battery\":{\"enabled\":false,\"has_battery\":true,\"percent\":20}}",
           0, 0, 100, 'u', 1);

    /* ---- clamping and no reading. ---- */
    expect("{\"battery\":{\"percent\":150,\"external_power\":true,\"charging\":true}}",
           0, 0, 100, 'f', 1);
    expect("{\"battery\":{\"percent\":0,\"external_power\":false,\"charging\":false}}",
           0, 0, 0, 'u', 1);
    {
        struct host_battery_reading r;
        assert(host_battery_parse("{\"battery\":{\"external_power\":true,\"charging\":true}}",
                                  0, 0, &r) == -1);      /* no percent */
        assert(host_battery_parse("{\"battery\":{\"percent\":\"x\"}}", 0, 0, &r) == -1);
        assert(host_battery_parse("{\"other\":1}", 0, 0, &r) == -1);
        assert(host_battery_parse("", 0, 0, &r) == -1);
    }
    puts("test-host-battery: PASS (legacy Y2, on battery, charging, full, resting, unplug, no-battery, toggle off)");
    return 0;
}
