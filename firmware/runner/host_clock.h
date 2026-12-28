/*
 * host_clock.h: decode the iPod Classic 12-byte SCSI WRITE BUFFER calendar.
 *
 * iTunes and other sync hosts set the iPod clock with WRITE BUFFER mode 1,
 * buffer ID 0, offset 0x0c0000. The 12-byte payload is the host's local civil
 * time and effective UTC offset, not a raw RTC value:
 *
 *   0x00  BE u16  calendar year
 *   0x02  BE u16  zero-based day of year
 *   0x04  i8      effective UTC offset in quarter-hours
 *   0x05  u8      hour (0-23)
 *   0x06  u8      minute (0-59)
 *   0x07  u8      second (0-59)
 *   0x08  u8      DST flag (any nonzero value)
 *   0x09..0x0b    padding (ignored)
 *
 * The absolute time is civil time minus the effective offset. This header is
 * pure arithmetic so a host test can check it without a guest or a clock.
 */
#ifndef HOST_CLOCK_H
#define HOST_CLOCK_H

#include <stdint.h>
#include <string.h>
#include <time.h>

static inline long long host_clock_days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return (long long)era * 146097LL + (long long)doe - 719468LL;
}

/* 1 and *epoch when the payload is a valid civil calendar at a plausible
 * host time (2020-01-01 .. 2100-12-31); 0 otherwise. */
static inline int host_clock_from_write_buffer(const uint8_t p[12], time_t *epoch)
{
    if (!p || !epoch)
        return 0;
    unsigned year = ((unsigned)p[0] << 8) | p[1];
    unsigned doy = ((unsigned)p[2] << 8) | p[3];
    int offset_q = (int)(int8_t)p[4];
    unsigned hour = p[5], minute = p[6], second = p[7];
    if (year < 2020u || year > 2100u || hour > 23u || minute > 59u || second > 59u)
        return 0;
    if (offset_q < -48 || offset_q > 56)          /* UTC-12 .. UTC+14 */
        return 0;
    int leap = (year % 4u == 0u && year % 100u != 0u) || year % 400u == 0u;
    if (doy >= (leap ? 366u : 365u))
        return 0;
    long long days = host_clock_days_from_civil((int)year, 1, 1) + (long long)doy;
    long long utc = days * 86400LL + (long long)hour * 3600LL +
                    (long long)minute * 60LL + (long long)second -
                    (long long)offset_q * 900LL;
    if (utc < 1577836800LL || utc > 4133980799LL) /* 2020-01-01 .. 2100-12-31 */
        return 0;
    *epoch = (time_t)utc;
    return 1;
}

/* The guest-visible PCF50635 calendar window 0x59..0x5f, as BCD local time:
 * which 0..6 is seconds, minutes, hours, weekday, day, month, year. The guest
 * RTC reads this from the host clock on every read, so it follows both the
 * iTunes WRITE BUFFER clock and a later NTP step. */
static inline int host_clock_pmu_bcd(time_t now, int which, uint8_t *bcd)
{
    if (!bcd || which < 0 || which > 6)
        return 0;
    struct tm tm;
    if (!localtime_r(&now, &tm))
        return 0;
    int v;
    switch (which) {
    case 0: v = tm.tm_sec; break;
    case 1: v = tm.tm_min; break;
    case 2: v = tm.tm_hour; break;
    case 3: v = tm.tm_wday; break;
    case 4: v = tm.tm_mday; break;
    case 5: v = tm.tm_mon + 1; break;
    default: v = tm.tm_year % 100; break;
    }
    if (v < 0) v = 0;
    *bcd = (uint8_t)(((v / 10) << 4) | (v % 10));
    return 1;
}

/* Decode a BCD field 0..max. Returns 1 and stores the value when both digits
 * are decimal and the value is not above max. */
static inline int host_clock_bcd_field(uint8_t b, int max, int *out)
{
    int hi = (b >> 4) & 0xf, lo = b & 0xf;
    if (hi > 9 || lo > 9 || hi * 10 + lo > max)
        return 0;
    if (out) *out = hi * 10 + lo;
    return 1;
}

/* Decode the seven PCF50635 calendar bytes a guest writes to 0x59..0x5f
 * (seconds, minutes, hours, weekday, day, month, year as BCD) into civil
 * fields. Returns 1 when every field is valid BCD and names a real calendar
 * date in 2020..2099; the weekday byte is ignored because the date fixes it.
 */
static inline int host_clock_pmu_decode(const uint8_t bcd[7], int *sec,
                                       int *min, int *hour, int *mday,
                                       int *mon, int *year)
{
    if (!bcd)
        return 0;
    int s, mi, h, wd, d, mo, y;
    if (!host_clock_bcd_field(bcd[0], 59, &s) ||
        !host_clock_bcd_field(bcd[1], 59, &mi) ||
        !host_clock_bcd_field(bcd[2], 23, &h) ||
        !host_clock_bcd_field(bcd[3], 7, &wd) ||
        !host_clock_bcd_field(bcd[4], 31, &d) ||
        !host_clock_bcd_field(bcd[5], 12, &mo) ||
        !host_clock_bcd_field(bcd[6], 99, &y))
        return 0;
    (void)wd;
    if (d < 1 || mo < 1 || y < 20 || y > 99)
        return 0;
    static const int days_in_month[12] = {31, 28, 31, 30, 31, 30,
                                          31, 31, 30, 31, 30, 31};
    int full_year = 2000 + y;
    int leap = (full_year % 4 == 0 && full_year % 100 != 0) ||
               full_year % 400 == 0;
    int limit = days_in_month[mo - 1] + (mo == 2 && leap ? 1 : 0);
    if (d > limit)
        return 0;
    if (sec) *sec = s;
    if (min) *min = mi;
    if (hour) *hour = h;
    if (mday) *mday = d;
    if (mon) *mon = mo - 1;
    if (year) *year = full_year - 1900;
    return 1;
}

/* The same seven bytes as UTC civil time (the PP502x PCF50605 clock is UTC). */
static inline int host_clock_pmu_utc_epoch(const uint8_t bcd[7], time_t *epoch)
{
    int sec, min, hour, mday, mon, year;
    if (!epoch || !host_clock_pmu_decode(bcd, &sec, &min, &hour, &mday,
                                         &mon, &year))
        return 0;
    long long days = host_clock_days_from_civil(year + 1900, (unsigned)mon + 1,
                                                (unsigned)mday);
    long long utc = days * 86400LL + (long long)hour * 3600LL +
                    (long long)min * 60LL + sec;
    if (utc < 1577836800LL || utc > 4133980799LL)
        return 0;
    *epoch = (time_t)utc;
    return 1;
}

/* The same seven bytes as local civil time (the S5L8702 PCF50635 clock). The
 * host timezone applies, as it does for host_clock_pmu_bcd; the Y2 runs UTC.
 * An impossible local time (a DST gap) is rejected. */
static inline int host_clock_pmu_local_epoch(const uint8_t bcd[7], time_t *epoch)
{
    int sec, min, hour, mday, mon, year;
    if (!epoch || !host_clock_pmu_decode(bcd, &sec, &min, &hour, &mday,
                                         &mon, &year))
        return 0;
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_sec = sec;
    tm.tm_min = min;
    tm.tm_hour = hour;
    tm.tm_mday = mday;
    tm.tm_mon = mon;
    tm.tm_year = year;
    tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    long long tt = (long long)t;
    if (t == (time_t)-1 || tt < 1577836800LL || tt > 4133980799LL)
        return 0;
    struct tm check;
    if (!localtime_r(&t, &check) || check.tm_sec != sec || check.tm_min != min ||
        check.tm_hour != hour || check.tm_mday != mday || check.tm_mon != mon ||
        check.tm_year != year)
        return 0;
    *epoch = t;
    return 1;
}

/* 1 when the wall clock stepped away from monotonic progress by more than
 * tolerance seconds since the last sample. *last_mono < 0 means no sample
 * yet. A guest RTC model that keeps an offset from the host clock drops it
 * when this returns 1, so an NTP or iTunes step also moves the guest. */
static inline int host_clock_stepped(long long host, long long mono,
                              long long *last_host, long long *last_mono,
                              long long tolerance)
{
    if (!last_host || !last_mono)
        return 0;
    int stepped = 0;
    if (*last_mono >= 0) {
        long long expected = *last_host + (mono - *last_mono);
        long long diff = host - expected;
        if (diff < 0) diff = -diff;
        stepped = diff > tolerance;
    }
    *last_host = host;
    *last_mono = mono;
    return stepped;
}

#endif
