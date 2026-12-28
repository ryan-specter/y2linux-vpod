/* Shared battery finish-anchor scaling for Iridium, podium-emulator, and the
 * guest runners (dev_i2c.c, s5l8702.c).
 *
 * podium-charge writes the gauge percent (80..100) at end-of-charge to
 * /data/podium/full-anchor and keeps it after the cable leaves, because the
 * platform gauge holds at 92-96 % during top-off. That percent is the pack's
 * 100 % and scales below it; Charged gating stays in each caller.
 */
#ifndef BATTERY_ANCHOR_H
#define BATTERY_ANCHOR_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Returns the finish anchor (80..100), or 0 when absent, invalid, in a
 * hermetic test without an explicit anchor override, or when battery already
 * carries its own numeric anchor_percent. */
static inline int podium_full_anchor(const char *battery, int hermetic_test)
{
    const char *p = battery ? strstr(battery, "\"anchor_percent\":") : NULL;
    const char *path;
    FILE *f;
    char buf[16];
    size_t n;
    int anchor;

    if (p) {
        p += sizeof "\"anchor_percent\":" - 1;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '-' || (*p >= '0' && *p <= '9'))
            return 0;                   /* the platform already scales its percent */
    }
    path = getenv("PODIUM_FULL_ANCHOR");
    if (!path || !*path)
        path = getenv("IRIDIUM_FULL_ANCHOR");
    if (!path || !*path) {
        const char *pj = getenv("PODIUM_POWER_JSON");
        const char *ij = getenv("IRIDIUM_POWER_JSON");
        if (hermetic_test || (pj && *pj) || (ij && *ij))
            return 0;                   /* hermetic test: no host anchor file */
        path = "/data/podium/full-anchor";
    }
    f = fopen(path, "r");
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    anchor = atoi(buf);
    return anchor >= 80 && anchor <= 100 ? anchor : 0;
}

/* Shown percent for a gauge percent and a full anchor: the anchor is 100 %
 * and the gauge scales below it, rounded and capped at 100. */
static inline int podium_full_scaled(int percent, int anchor)
{
    int shown;

    if (anchor < 80 || anchor > 100 || percent <= 0 || percent >= 100)
        return percent;
    shown = (percent * 100 + anchor / 2) / anchor;
    return shown > 100 ? 100 : shown;
}

#endif
