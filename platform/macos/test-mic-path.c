/* test-mic-path.c: the Mac microphone's path into the runner, end to end.
 *
 * HostMicrophone (Sources/VpodMac/HostMicrophone.swift) converts the Mac's
 * input to S16_LE stereo 44.1 kHz and writes it into the FIFO named by
 * PODIUM_MIC_CAPTURE while $PODIUM_ACCESSORY_DIR/mic reads "on". The runner's
 * acc.c opens that FIFO, keeps a ring of its frames, and dev_i2s.c hands them
 * to the guest through the I2S RX FIFO. This harness is the runner side: it
 * links the real acc.c/dock.c/dev_i2s.c/dev_i2c.c/dev_gpio.c/cable.c/
 * usb_role.c/dev_arc.c models (with the stubs test-accessory.c uses) and runs
 * `test-host-mic writer` against them. It checks that:
 *
 *   1. the mic file presents the microphone accessory (detect counts, source);
 *   2. the guest's I2S reads carry the 440 Hz tone with no zero gap, no
 *      stalled repeat and a 440 Hz zero-crossing rate;
 *   3. turning the mic file off returns the capture input to silence.
 *
 * The guest's reads are paced at its real 44.1 kHz rate (441 frames per
 * 10 ms) after a short warm-up so the ring has its cushion, as in the app.
 *
 * usage: test-mic-path <path to test-host-mic> [seconds]
 */
#include "dock.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "acc.h"
#include "dev.h"

#define IIS_CONFIG     0x00u
#define IIS_FIFO_RD    0x80u
#define IIS_RX_FIFO_EN (1u << 28)

/* ---- stubs for the runner services the models call (see test-accessory.c) ---- */
int g_dev_replay;
static int poweroffs;

uint32_t mach_mem_read(uint32_t addr, int size, uint32_t *val)
{
    (void)addr;
    (void)size;
    if (val) *val = 0;
    return 0;
}
void mach_mem_write(uint32_t addr, int size, uint32_t val)
{
    (void)addr;
    (void)size;
    (void)val;
}
void intc_set_irq(int line, int level) { (void)line; (void)level; }
void mach_volume(uint32_t left_cb, uint32_t right_cb) { (void)left_cb; (void)right_cb; }
void mach_request_poweroff(void) { poweroffs++; }
uint64_t cpu_guest_time_us(void) { return 0; }
uint32_t dev_access_pc(void) { return 0; }
int snap_rw(FILE *f, void *p, size_t n, int save) { (void)f; (void)p; (void)n; (void)save; return 0; }
void backlight_dim_pin(int level) { (void)level; }
void backlight_pins(int enable, int led) { (void)enable; (void)led; }
int s5l8702_clock_from_write_buffer(const uint8_t payload[12])
{
    (void)payload;
    return 0;
}
void host_clock_save_rtc(void) {}
void host_time_sync_request(void) {}
void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
void frameout_event(uint32_t kind, uint32_t value) { (void)kind; (void)value; }

/* ---- the guest's view of the models ---- */

static void i2s_write(uint32_t off, uint32_t v)
{
    uint32_t t = v;
    i2s_access(off, 1, &t, 4);
}
static uint32_t i2s_read(uint32_t off)
{
    uint32_t v = 0xdeadbeefu;
    i2s_access(off, 0, &v, 4);
    return v;
}
static int16_t word_left(uint32_t w) { return (int16_t)(w & 0xffffu); }
static int16_t word_right(uint32_t w) { return (int16_t)(w >> 16); }

static void fail(const char *what)
{
    fprintf(stderr, "test-mic-path: FAIL: %s\n", what);
    exit(1);
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "we");
    if (!f) fail("cannot write the accessory state file");
    fputs(text, f);
    fclose(f);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test-mic-path <test-host-mic> [seconds]\n");
        return 2;
    }
    const char *tool = argv[1];
    double seconds = argc > 2 ? atof(argv[2]) : 2.0;
    if (seconds < 0.5) seconds = 0.5;

    char dir[] = "/tmp/vpod-mic-path.XXXXXX";
    if (!mkdtemp(dir)) fail("cannot make a scratch directory");
    if (setenv("PODIUM_ACCESSORY_DIR", dir, 1) != 0) fail("setenv");
    unsetenv("PODIUM_FM_CAPTURE");
    unsetenv("PODIUM_ACC_DETECT");
    unsetenv("PODIUM_DOCK_JACK");

    char path[512], fifo[512];
    snprintf(path, sizeof path, "%s/mic", dir);
    write_text(path, "on\n");
    snprintf(fifo, sizeof fifo, "%s/mic.fifo", dir);
    unlink(fifo);
    if (mkfifo(fifo, 0600) != 0) fail("cannot create the capture FIFO");
    if (setenv("PODIUM_MIC_CAPTURE", fifo, 1) != 0) fail("setenv");

    i2s_reset();
    acc_refresh_now();
    if (!acc_present()) fail("the mic file did not present the accessory");
    if (acc_detect_counts() != ACC_DETECT_COUNTS) fail("the detect channel is not the accessory reading");
    if (strcmp(acc_source_name(), "mic") != 0) fail("the capture source is not the microphone");
    if (!acc_capture_active()) fail("capture is not active with the microphone on");
    i2s_write(IIS_CONFIG, IIS_RX_FIFO_EN);

    char secs[32];
    snprintf(secs, sizeof secs, "%.2f", seconds);
    pid_t pid = fork();
    if (pid < 0) fail("fork");
    if (pid == 0) {
        execl(tool, tool, "writer", fifo, secs, "4800", (char *)NULL);
        _exit(127);
    }

    /* Warm-up: let the writer fill the ring so the guest's paced reads have
     * their cushion (the runner's ring is 8192 frames, 0.19 s). */
    usleep(300000);

    const double t0 = now_ms();
    unsigned long long active = 0, repeats = 0, crossings = 0;
    unsigned long long silent_after_start = 0;
    unsigned zero_run = 0, max_zero_run = 0;
    unsigned long long first_nz_ms = 0;
    int peak = 0, have_prev = 0, prev_sign = 0, status = 0, reaped = 0;
    double sumsq = 0.0;
    int16_t prev = 0;

    while (!reaped) {
        for (int i = 0; i < 441; i++) {
            uint32_t w = i2s_read(IIS_FIFO_RD);
            int16_t l = word_left(w), r = word_right(w);
            if (l == 0) {
                zero_run++;
                if (zero_run > max_zero_run) max_zero_run = zero_run;
                continue;
            }
            if (zero_run >= 3) silent_after_start += zero_run;
            zero_run = 0;
            if (l != r) fail("the two channels of a frame differ");
            if (!active) first_nz_ms = (unsigned long long)(now_ms() - t0);
            active++;
            int a = l < 0 ? -l : l;
            if (a > peak) peak = a;
            sumsq += (double)l * (double)l;
            int sign = l < 0 ? -1 : 1;
            if (have_prev) {
                if (l == prev) repeats++;
                if (sign != prev_sign) crossings++;
            }
            prev = l;
            prev_sign = sign;
            have_prev = 1;
        }
        usleep(10000);
        if (waitpid(pid, &status, WNOHANG) == pid) reaped = 1;
        if (now_ms() - t0 > (seconds + 5.0) * 1000.0) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            fail("the writer did not finish");
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) fail("test-host-mic writer failed");

    double active_s = (double)active / 44100.0;
    double rms = active ? sqrt(sumsq / (double)active) : 0.0;
    double expect_cross = 880.0 * active_s;
    printf("test-mic-path: active %llu frames (%.2f s of 44.1 kHz), first frame at %llu ms, "
           "peak %d, rms %.0f, crossings %llu (expect ~%.0f), repeats %llu, "
           "longest zero run %u, gap frames %llu\n",
           active, active_s, first_nz_ms, peak, rms, crossings, expect_cross,
           repeats, max_zero_run, silent_after_start);

    if (active_s < seconds * 0.5) fail("too few frames reached the guest's capture reads");
    if (peak < 12000 || peak > 20000) fail("peak is not a half-scale sine");
    if (rms < 9000 || rms > 14000) fail("rms is not a half-scale sine");
    if (crossings < expect_cross * 0.7 || crossings > expect_cross * 1.3)
        fail("the zero-crossing rate is not 440 Hz");
    if (max_zero_run > 2 || silent_after_start > 0) fail("the tone has a zero gap");
    if (repeats > active / 10) fail("too many stalled repeat frames");

    /* The mic file goes off: the accessory leaves and the capture reads are
     * silent again, as the guest expects when the accessory is unplugged. */
    write_text(path, "off\n");
    acc_refresh_now();
    if (acc_present()) fail("the accessory stayed presented after the mic file went off");
    if (acc_capture_active()) fail("capture stayed active after the mic file went off");
    for (int i = 0; i < 64; i++) {
        if (i2s_read(IIS_FIFO_RD) != 0) fail("a capture read answered with the accessory off");
    }

    unlink(fifo);
    snprintf(path, sizeof path, "%s/mic", dir);
    unlink(path);
    rmdir(dir);
    puts("test-mic-path: ok");
    return 0;
}
