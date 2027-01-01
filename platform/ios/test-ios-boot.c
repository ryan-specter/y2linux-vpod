/* Host harness for test-ios-boot.sh: drives the real runner through the iOS
 * C bridge. Usage: test-ios-boot FIRMWARE_DIR WORK_DIR OUT_DIR [MUSIC_DIR]
 * Boots RepriseOS, turns the wheel, selects, stops, then boots osos (and
 * Rockbox when staged) in the same process. PCM is counted, never played. */
#include "VpodRunnerBridge.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static uint8_t frame[VPOD_IOS_FRAME_BYTES], saved[VPOD_IOS_FRAME_BYTES];
static double t0, first_frame, last_change;
static int frames, clicks, backlight;
static long pcm_bytes;
static const char *fw, *work, *outdir;

static void fail(const char *what) { printf("FAIL: %s\n", what); fflush(stdout); _exit(1); }
static void check(int ok, const char *what) { if (!ok) fail(what); }

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9 - t0;
}

static const char *path(const char *dir, const char *name) {
    static char buf[8][1200];
    static int i;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof buf[i], "%s/%s", dir, name);
    return buf[i];
}

static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n) {
    uint8_t b[4];
    be32(b, n); fwrite(b, 1, 4, f); fwrite(type, 1, 4, f);
    if (n) fwrite(d, 1, n, f);
    uLong c = crc32(crc32(0, (const Bytef *)type, 4), d, n);
    be32(b, (uint32_t)c); fwrite(b, 1, 4, f);
}
/* Writes the current frame as an RGB PNG. */
static void shot(const char *name) {
    static uint8_t raw[240 * 961], z[240 * 961 + 4096];
    for (int y = 0; y < 240; y++) {
        uint8_t *r = raw + y * 961;
        *r++ = 0;
        for (int x = 0; x < 320; x++) {
            unsigned v = frame[(y * 320 + x) * 2] | frame[(y * 320 + x) * 2 + 1] << 8;
            *r++ = (v >> 11) * 255 / 31; *r++ = ((v >> 5) & 63) * 255 / 63; *r++ = (v & 31) * 255 / 31;
        }
    }
    uLongf zn = sizeof z;
    check(compress(z, &zn, raw, sizeof raw) == Z_OK, "compress");
    uint8_t ihdr[13] = { 0, 0, 1, 64, 0, 0, 0, 240, 8, 2, 0, 0, 0 };
    FILE *f = fopen(path(outdir, name), "wb");
    check(f != NULL, "open png");
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, (uint32_t)zn); chunk(f, "IEND", ihdr, 0);
    fclose(f);
    printf("  %6.2f s  %s\n", now(), name);
}

/* Drains frames, events and PCM for `secs` seconds. */
static void pump(double secs) {
    static uint8_t next[VPOD_IOS_FRAME_BYTES], pcm[16384];
    double end = now() + secs;
    do {
        vpod_ios_event_t ev;
        ssize_t n = vpod_ios_read_pcm(pcm, sizeof pcm);
        if (n > 0) pcm_bytes += n;
        int rc = vpod_ios_poll_frame(next, sizeof next, NULL, NULL, NULL, &ev);
        if (rc == 1) {
            if (!frames++) first_frame = now();
            if (memcmp(frame, next, sizeof frame)) { memcpy(frame, next, sizeof frame); last_change = now(); }
        } else if (rc == 2) {
            if (ev.kind == 1) clicks++;
            if (ev.kind == 3) backlight = (int)ev.value;
        } else {
            if (!vpod_ios_is_running()) { printf("runner exited with %d\n", vpod_ios_stop()); fail("guest stopped early"); }
            usleep(2000);
        }
    } while (now() < end);
}

static void keys(const char *k) { check(vpod_ios_send_keys((const uint8_t *)k, strlen(k)) == (ssize_t)strlen(k), "send keys"); }

/* Waits for the first frame, then until the left half of the screen (the
 * menu; the right half may animate) has been still for `quiet` seconds. */
static void boot(const char *body, const char *drive, int apple, double quiet) {
    check(vpod_ios_prepare_drive(fw, drive, body) == 0, "prepare drive");
    vpod_ios_config_t cfg = { path(fw, body), drive, apple ? path(fw, "Firmware-38.9.0.5") : NULL,
                              path(work, "tmp"), "performance", 1, 0 };
    frames = clicks = backlight = 0; pcm_bytes = 0; last_change = 0;
    memset(frame, 0, sizeof frame);
    t0 = 0; t0 = now();
    check(vpod_ios_start(&cfg) == 0, "start");
    while (!frames && now() < 120) pump(0.01);
    check(frames > 0, "no frame in 120 s");
    printf("%s: first frame %.2f s\n", body, first_frame);
    double still = now();
    memcpy(saved, frame, sizeof frame);
    while (now() - still < quiet && now() < 150) {
        pump(0.1);
        for (int y = 0; y < 240; y++)
            if (memcmp(saved + y * 640, frame + y * 640, 300)) { still = now(); memcpy(saved, frame, sizeof frame); break; }
    }
    printf("%s: menu settled %.2f s (%d frames, backlight %d)\n", body, still, frames, backlight);
}

static void stop(void) {
    double t = now();
    int rc = vpod_ios_stop();
    printf("  stop rc=%d in %.2f s, %d click events, %ld PCM bytes\n", rc, now() - t, clicks, pcm_bytes);
    check(rc == 0 && !vpod_ios_is_running(), "stop");
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    fw = argv[1]; work = argv[2]; outdir = argv[3];
    setvbuf(stdout, NULL, _IOLBF, 0);
    char drive[1100];
    snprintf(drive, sizeof drive, "%s/drive", work);

    /* An app may be launched with stdin closed. */
    close(0);
    /* The app imports before it prepares the drive, even on first launch. */
    check(mkdir(drive, 0755) == 0, "mkdir drive");
    if (argc > 4) {
        check(vpod_ios_import_tracks(drive, argv[4]) == 0, "import");
        check(vpod_ios_import_tracks(drive, argv[4]) == 0, "second import");
        fclose(fopen(path(argv[4], "other.aiff"), "w"));
        check(vpod_ios_import_tracks(drive, argv[4]) == -1, "unsupported audio reported");
    }

    boot("reprise.bin", drive, 1, 4.0);
    check(vpod_ios_import_tracks(drive, work) == -1, "import refused while running");
    shot("host-reprise-before.png");
    memcpy(saved, frame, sizeof frame);
    for (int i = 0; i <= 3; i++) {
        char k[8];
        snprintf(k, sizeof k, "@%02x", i * 10);
        keys(k); pump(0.15);
    }
    keys("&"); pump(1.5);
    shot("host-reprise-wheel.png");
    check(memcmp(saved, frame, sizeof frame) != 0, "wheel changed nothing");
    memcpy(saved, frame, sizeof frame);
    keys("C"); pump(0.1); keys("c"); pump(2.5);
    shot("host-reprise-after.png");
    check(memcmp(saved, frame, sizeof frame) != 0, "select changed nothing");
    stop();

    boot("osos.bin", drive, 1, 3.0);
    shot("host-osos.png");
    stop();

    if (access(path(fw, "rockbox.bin"), R_OK) == 0) {
        char rb[1100];
        snprintf(rb, sizeof rb, "%s/rbdrive", work);
        boot("rockbox.bin", rb, 0, 3.0);
        shot("host-rockbox.png");
        stop();
    }
    printf("PASS\n");
    return 0;
}
