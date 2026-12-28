#!/bin/sh
# test-host-clock: check the 12-byte WRITE BUFFER calendar parser against
# known UTC instants, offsets and rejected payloads.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -Wall -Wextra -Werror -I"$here/../../runner" -o "$tmp/t" -x c - <<'EOF'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "host_clock.h"

static int fails;

static void put(uint8_t p[12], unsigned y, unsigned doy, int off_q,
                unsigned h, unsigned m, unsigned s, unsigned dst)
{
    memset(p, 0, 12);
    p[0] = (uint8_t)(y >> 8);
    p[1] = (uint8_t)y;
    p[2] = (uint8_t)(doy >> 8);
    p[3] = (uint8_t)doy;
    p[4] = (uint8_t)(int8_t)off_q;
    p[5] = (uint8_t)h;
    p[6] = (uint8_t)m;
    p[7] = (uint8_t)s;
    p[8] = (uint8_t)dst;
    p[9] = 0xaa; p[10] = 0xbb; p[11] = 0xcc;
}

static void expect_ok(const char *name, const uint8_t p[12], long long want)
{
    time_t got = 0;
    if (!host_clock_from_write_buffer(p, &got) || (long long)got != want) {
        fprintf(stderr, "FAIL %s: ok=%d got=%lld want=%lld\n", name,
                host_clock_from_write_buffer(p, &got), (long long)got, want);
        fails++;
    }
}

static void expect_bad(const char *name, const uint8_t p[12])
{
    time_t got = 123;
    if (host_clock_from_write_buffer(p, &got)) {
        fprintf(stderr, "FAIL %s: accepted as %lld\n", name, (long long)got);
        fails++;
    }
}

int main(void)
{
    setenv("TZ", "UTC", 1);
    tzset();
    uint8_t p[12];
    /* 2024-03-10 01:30:00, UTC-5 (offset -20 qh), US DST flag 0. */
    put(p, 2024, 69, -20, 1, 30, 0, 0);
    expect_ok("2024 DST gap -5", p, 1710052200LL);
    /* Same civil time with DST flag set: the offset already carries DST,
     * so the flag must not change the instant. */
    put(p, 2024, 69, -20, 1, 30, 0, 1);
    expect_ok("DST flag ignored", p, 1710052200LL);
    /* 2025-01-01 00:05:00 at UTC+5:30. */
    put(p, 2025, 0, 22, 0, 5, 0, 0);
    expect_ok("2025 +5:30", p, 1735670100LL);
    /* Leap day 2024 (doy 59 = Feb 29) at UTC. */
    put(p, 2024, 59, 0, 12, 0, 0, 0);
    expect_ok("leap day", p, 1709208000LL);
    /* 2024-12-31 (doy 365 in a leap year) 23:59:59 at UTC-12: the UTC
     * instant is 2025-01-01 11:59:59. */
    put(p, 2024, 365, -48, 23, 59, 59, 0);
    expect_ok("leap year last day", p, 1735732799LL);

    put(p, 2019, 0, 0, 0, 0, 0, 0); expect_bad("year 2019", p);
    put(p, 2101, 0, 0, 0, 0, 0, 0); expect_bad("year 2101", p);
    put(p, 2023, 365, 0, 0, 0, 0, 0); expect_bad("non-leap doy 365", p);
    put(p, 2024, 366, 0, 0, 0, 0, 0); expect_bad("leap doy 366", p);
    put(p, 2024, 0, 0, 24, 0, 0, 0); expect_bad("hour 24", p);
    put(p, 2024, 0, 0, 0, 60, 0, 0); expect_bad("minute 60", p);
    put(p, 2024, 0, 0, 0, 0, 60, 0); expect_bad("second 60", p);
    put(p, 2024, 0, 57, 0, 0, 0, 0); expect_bad("offset +57 qh", p);
    put(p, 2024, 0, -49, 0, 0, 0, 0); expect_bad("offset -49 qh", p);
    if (host_clock_from_write_buffer(NULL, &(time_t){0})) fails++;

    /* Guest RTC 0x59..0x5f follows host local time (UTC here). */
    setenv("TZ", "UTC0", 1);
    tzset();
    static const uint8_t want1[7] = { 0x00, 0x30, 0x06, 0x00, 0x10, 0x03, 0x24 };
    static const uint8_t want2[7] = { 0x00, 0x30, 0x07, 0x00, 0x10, 0x03, 0x24 };
    static const uint8_t want3[7] = { 0x00, 0x05, 0x00, 0x03, 0x01, 0x01, 0x25 };
    for (int i = 0; i < 7; i++) {
        uint8_t got = 0;
        if (!host_clock_pmu_bcd(1710052200LL, i, &got) || got != want1[i]) {
            fprintf(stderr, "FAIL guest RTC %d morning: got %02x want %02x\n", i, got, want1[i]);
            fails++;
        }
        /* One hour later (a host time step): the same guest read moves. */
        if (!host_clock_pmu_bcd(1710055800LL, i, &got) || got != want2[i]) {
            fprintf(stderr, "FAIL guest RTC %d after step: got %02x want %02x\n", i, got, want2[i]);
            fails++;
        }
        if (!host_clock_pmu_bcd(1735689900LL, i, &got) || got != want3[i]) {
            fprintf(stderr, "FAIL guest RTC %d new year: got %02x want %02x\n", i, got, want3[i]);
            fails++;
        }
    }
    uint8_t one;
    if (host_clock_pmu_bcd(0, -1, &one) || host_clock_pmu_bcd(0, 7, &one) ||
        host_clock_pmu_bcd(0, 0, NULL)) {
        fprintf(stderr, "FAIL guest RTC accepted an invalid register\n");
        fails++;
    }

    /* Guest-written PCF50635/PCF50605 calendar bytes -> epoch (local and UTC). */
    {
        const uint8_t ok[7] = {0x00, 0x00, 0x10, 0x01, 0x28, 0x12, 0x26};
        const uint8_t leap[7] = {0x00, 0x00, 0x12, 0x04, 0x29, 0x02, 0x24};
        const uint8_t bad_year[7] = {0x00, 0x00, 0x10, 0x01, 0x28, 0x12, 0x19};
        const uint8_t bad_feb[7] = {0x00, 0x00, 0x10, 0x01, 0x29, 0x02, 0x26};
        const uint8_t bad_day[7] = {0x00, 0x00, 0x10, 0x01, 0x32, 0x12, 0x26};
        const uint8_t bad_mon[7] = {0x00, 0x00, 0x10, 0x01, 0x28, 0x13, 0x26};
        const uint8_t bad_hour[7] = {0x00, 0x00, 0x24, 0x01, 0x28, 0x12, 0x26};
        const uint8_t bad_sec[7] = {0x60, 0x00, 0x10, 0x01, 0x28, 0x12, 0x26};
        const uint8_t bad_bcd[7] = {0x0a, 0x00, 0x10, 0x01, 0x28, 0x12, 0x26};
        time_t ep = 0;
        if (!host_clock_pmu_local_epoch(ok, &ep) || (long long)ep != 1798452000LL) {
            fprintf(stderr, "FAIL guest RTC set local: ok=%d got=%lld\n",
                    host_clock_pmu_local_epoch(ok, &ep), (long long)ep);
            fails++;
        }
        if (!host_clock_pmu_utc_epoch(ok, &ep) || (long long)ep != 1798452000LL) {
            fprintf(stderr, "FAIL guest RTC set UTC: got=%lld\n", (long long)ep);
            fails++;
        }
        if (!host_clock_pmu_utc_epoch(leap, &ep) || (long long)ep != 1709208000LL) {
            fprintf(stderr, "FAIL guest RTC leap day: got=%lld\n", (long long)ep);
            fails++;
        }
        const uint8_t *bad[] = {bad_year, bad_feb, bad_day, bad_mon,
                                bad_hour, bad_sec, bad_bcd};
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            ep = 123;
            if (host_clock_pmu_local_epoch(bad[i], &ep) ||
                host_clock_pmu_utc_epoch(bad[i], &ep)) {
                fprintf(stderr, "FAIL guest RTC accepted invalid calendar %zu\n", i);
                fails++;
            }
        }
        if (host_clock_pmu_local_epoch(NULL, &ep) ||
            host_clock_pmu_local_epoch(ok, NULL) ||
            host_clock_pmu_utc_epoch(NULL, &ep) ||
            host_clock_pmu_utc_epoch(ok, NULL)) {
            fprintf(stderr, "FAIL guest RTC accepted NULL\n");
            fails++;
        }
    }

    /* Wall-clock step detector for guest RTC offsets. */
    long long lh = 0, lm = -1;
    if (host_clock_stepped(1000, 100, &lh, &lm, 2) != 0) {
        fprintf(stderr, "FAIL step detector first sample\n"); fails++;
    }
    if (host_clock_stepped(1010, 110, &lh, &lm, 2) != 0) {
        fprintf(stderr, "FAIL step detector steady clock\n"); fails++;
    }
    if (host_clock_stepped(4610, 111, &lh, &lm, 2) != 1) {
        fprintf(stderr, "FAIL step detector forward NTP step\n"); fails++;
    }
    if (host_clock_stepped(4611, 112, &lh, &lm, 2) != 0) {
        fprintf(stderr, "FAIL step detector after forward step\n"); fails++;
    }
    if (host_clock_stepped(4551, 113, &lh, &lm, 2) != 1) {
        fprintf(stderr, "FAIL step detector backward step\n"); fails++;
    }
    if (host_clock_stepped(4554, 115, &lh, &lm, 2) != 0) {
        fprintf(stderr, "FAIL step detector tolerance\n"); fails++;
    }
    if (host_clock_stepped(100, 100, NULL, NULL, 2) != 0) {
        fprintf(stderr, "FAIL step detector NULL\n"); fails++;
    }

    if (fails) return 1;
    puts("host-clock tests passed");
    return 0;
}
EOF
"$tmp/t"
