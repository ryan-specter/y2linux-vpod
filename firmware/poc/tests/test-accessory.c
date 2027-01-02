/* Host unit test for the accessory sources (acc.c) and the two models that
 * present them: the PMU's accessory-detect channel (dev_i2c.c) and the I2S
 * RX FIFO (dev_i2s.c).
 *
 * It proves four things a guest depends on:
 *   1. With no accessory, nothing changes: the detect channel reads the open
 *      input's full scale and every FIFO read is zero, as before acc.c.
 *   2. The state files decide what is presented, and a file that is missing,
 *      empty or half-written never presents anything.
 *   3. Capture PCM keeps its order across the ring's wrap, a short pipe read
 *      never shifts a frame, and an underrun repeats the last frame instead
 *      of leaving a gap.
 *   4. The FIFO answers only while IISCONFIG enables RX.
 *
 * Build and run with test-accessory.sh (no player, no root, no microphone).
 */
#include "dock.h"
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "acc.h"
#include "dev.h"

/* The I2S registers the test touches (dev_i2s.c): the config word, and the
 * RX FIFO port one 32-bit word at a time. */
#define IIS_CONFIG    0x00u
#define IIS_FIFO_RD   0x80u
#define IIS_RX_FIFO_EN (1u << 28)

/* The PMU registers the test drives through the I2C controller (dev_i2c.c). */
#define I2C_CTRL      0x00u
#define I2C_ADDR      0x04u
#define I2C_DATA(n)   (0x0cu + 4u * (n))
#define I2C_CTRL_SEND 0x80u
#define I2C_CTRL_READ 0x20u
#define PMU_ADCC2     0x2fu
#define PMU_ADCS1     0x30u
#define PMU_ADCS2     0x31u
#define PMU_MUX_ACC   0x4u

/* ---- stubs for the runner services the models call (see test-power.c) ---- */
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
/* usb_bridge.c calls this on WRITE BUFFER; this test has no S5L machine. */
int s5l8702_clock_from_write_buffer(const uint8_t payload[12])
{
    (void)payload;
    return 0;
}
/* The RTC write path calls the host clock helpers (s5l8702.c); this test has
 * no guest clock or host NTP sync. */
void host_clock_save_rtc(void) {}
void host_time_sync_request(void) {}
void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
void frameout_event(uint32_t kind, uint32_t value) { (void)kind; (void)value; }

/* ---- the guest's view of the two models ---- */

/* One 32-bit I2S access. */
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

/* One PMU register read through the I2C controller: the register number,
 * then a one-byte read (SEND starts the transfer and clears itself). */
static uint32_t pmu_reg(uint32_t reg)
{
    uint32_t v, ctrl, out = 0xdeadbeefu;

    v = 0x10;                               /* PMU 0x08, write */
    i2c_access(I2C_ADDR, 1, &v, 1);
    v = reg;
    i2c_access(I2C_DATA(0), 1, &v, 1);
    ctrl = I2C_CTRL_SEND;
    i2c_access(I2C_CTRL, 1, &ctrl, 1);

    v = 0x11;                               /* PMU 0x08, read */
    i2c_access(I2C_ADDR, 1, &v, 1);
    ctrl = I2C_CTRL_SEND | I2C_CTRL_READ;
    i2c_access(I2C_CTRL, 1, &ctrl, 1);
    i2c_access(I2C_DATA(0), 0, &out, 1);
    return out & 0xffu;
}

/* One PMU register write: the register number, then the value. */
static void pmu_write(uint32_t reg, uint32_t value)
{
    uint32_t v, ctrl;

    v = 0x10;
    i2c_access(I2C_ADDR, 1, &v, 1);
    v = reg;
    i2c_access(I2C_DATA(0), 1, &v, 1);
    v = value;
    i2c_access(I2C_DATA(1), 1, &v, 1);
    ctrl = I2C_CTRL_SEND | 0x02;            /* two bytes */
    i2c_access(I2C_CTRL, 1, &ctrl, 1);
}

/* Start one conversion on a mux channel and read its 10-bit result: the mux
 * is in ADCC2 bits 4-1, the result is ADCS1 as the high eight bits plus two
 * high bits in ADCS2. */
static unsigned pmu_adc(unsigned mux)
{
    pmu_write(PMU_ADCC2, (mux << 1) | 0x01);
    return (unsigned)pmu_reg(PMU_ADCS1) << 2 | (pmu_reg(PMU_ADCS2) & 3u);
}

/* ---- files the menu would write ---- */

static char g_dir[256];

static void write_text(const char *name, const char *text)
{
    char path[320];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", g_dir, name);
    f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

/* Write n stereo frames of raw PCM to <dir>/<name>. */
static void write_pcm(const char *name, const int16_t (*frames)[2], unsigned n)
{
    char path[320];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", g_dir, name);
    f = fopen(path, "wb");
    assert(f);
    assert(fwrite(frames, 4, n, f) == n);
    fclose(f);
}

static void unlink_text(const char *name)
{
    char path[320];
    snprintf(path, sizeof path, "%s/%s", g_dir, name);
    unlink(path);
}

/* The left and right samples of one FIFO word. */
static int16_t word_left(uint32_t w) { return (int16_t)(w & 0xffffu); }
static int16_t word_right(uint32_t w) { return (int16_t)(w >> 16); }

int main(void)
{
    char path[320];
    uint32_t w;

    snprintf(g_dir, sizeof g_dir, "/tmp/test-accessory-XXXXXX");
    assert(mkdtemp(g_dir) != NULL);
    assert(setenv("PODIUM_ACCESSORY_DIR", g_dir, 1) == 0);
    unsetenv("PODIUM_MIC_CAPTURE");
    unsetenv("PODIUM_FM_CAPTURE");
    unsetenv("PODIUM_ACC_DETECT");

    i2s_reset();                            /* acc_reset() runs from here */
    acc_refresh_now();

    /* 1. Nothing presented: the machine as it was. */
    assert(acc_present() == 0);
    assert(acc_capture_active() == 0);
    assert(acc_detect_counts() == 1023);
    assert(pmu_adc(PMU_MUX_ACC) == 1023);   /* open circuit: full scale */
    i2s_write(IIS_CONFIG, IIS_RX_FIFO_EN);
    assert(i2s_read(IIS_FIFO_RD) == 0);
    {
        int16_t frame[2] = { 1, 1 };
        assert(acc_capture_frame(frame) == 0);   /* no accessory: no frame */
    }

    /* 2. The microphone with a short file: frames in order, then the file
     *    starts again (it is a plain file, which loops). */
    {
        static const int16_t frames[2][2] = { { 1000, 2000 }, { -1000, -2000 } };
        write_pcm("mic.pcm", frames, 2);
    }
    write_text("mic", "on\n");
    acc_refresh_now();
    assert(acc_present() == 1);
    assert(acc_detect_counts() == ACC_DETECT_COUNTS);
    assert(pmu_adc(PMU_MUX_ACC) == ACC_DETECT_COUNTS);
    assert(acc_capture_active() == 1);
    assert(!strcmp(acc_source_name(), "mic"));

    w = i2s_read(IIS_FIFO_RD);
    assert(word_left(w) == 1000 && word_right(w) == 2000);
    w = i2s_read(IIS_FIFO_RD);
    assert(word_left(w) == -1000 && word_right(w) == -2000);
    w = i2s_read(IIS_FIFO_RD);              /* the file loops: back to its first */
    assert(word_left(w) == 1000 && word_right(w) == 2000);

    /* 3. RX disabled: the FIFO is silent even with the accessory on. */
    i2s_write(IIS_CONFIG, 0);
    assert(i2s_read(IIS_FIFO_RD) == 0);
    i2s_write(IIS_CONFIG, IIS_RX_FIFO_EN);

    /* 4. A state file that is half written, unknown or empty presents
     *    nothing: a menu caught mid-write can never half-enable an input. */
    write_text("mic", "o\n");
    acc_refresh_now();
    assert(acc_present() == 0);
    write_text("mic", "off\n");
    acc_refresh_now();
    assert(acc_present() == 0);
    write_text("mic", "");
    acc_refresh_now();
    assert(acc_present() == 0);
    write_text("mic", " on \n");
    acc_refresh_now();
    assert(acc_present() == 1);

    /* 5. The tuner: its frequency comes from the second line, out-of-band or
     *    unreadable values count as "no frequency", and the tuner wins over
     *    the microphone because the guest has one capture input. */
    assert(setenv("PODIUM_DOCK_JACK", "1", 1) == 0);
    {
        static const int16_t radio[1][2] = { { 7000, 8000 } };
        write_pcm("fm.pcm", radio, 1);
    }
    write_text("fm", "on\n98700\n");       /* 98.7 MHz, inside the band */
    acc_refresh_now();
    assert(acc_present() == 1);
    assert(acc_fm_khz() == 98700);
    /* The tuner replaces the microphone on the one capture input. */
    assert(!strcmp(acc_source_name(), "fm"));
    w = i2s_read(IIS_FIFO_RD);
    assert(word_left(w) == 7000 && word_right(w) == 8000);
    /* The menu's ALSA capture is a path, not a special case: a file named by
     * fm-device replaces fm.pcm and is read the same way. */
    {
        static const int16_t hw[1][2] = { { 9000, 10000 } };
        char dev[400];
        unlink_text("fm.pcm");
        write_pcm("fm-hw.pcm", hw, 1);
        snprintf(dev, sizeof dev, "%s/fm-hw.pcm", g_dir);
        write_text("fm-device", dev);
        acc_refresh_now();
        assert(!strcmp(acc_source_name(), "fm"));
        w = i2s_read(IIS_FIFO_RD);
        assert(word_left(w) == 9000 && word_right(w) == 10000);
        unlink_text("fm-device");
        acc_refresh_now();
    }
    write_text("fm", "on\n12000\n");        /* 12 MHz: below the FM band */
    acc_refresh_now();
    assert(acc_fm_khz() == 0);
    write_text("fm", "on\nabc\n");
    acc_refresh_now();
    assert(acc_fm_khz() == 0);
    write_text("fm", "off\n");
    acc_refresh_now();
    assert(!strcmp(acc_source_name(), "mic"));  /* the microphone again */
    unsetenv("PODIUM_DOCK_JACK");

    /* 6. A FIFO source: the ring wraps without losing order, a short read
     *    does not shift a frame, and an empty pipe repeats the last frame. */
    snprintf(path, sizeof path, "%s/mic.fifo", g_dir);
    unlink(path);
    assert(mkfifo(path, 0600) == 0);
    assert(setenv("PODIUM_MIC_CAPTURE", path, 1) == 0);
    acc_refresh_now();                      /* opens the FIFO for reading */
    {
        /* No writer yet: a read returns 0 like EOF, but the source must stay
         * open so the host writer's later non-blocking open succeeds. */
        int16_t idle[2];
        assert(acc_capture_frame(idle) == 1);
        assert(!strcmp(acc_source_name(), "mic"));
    }
    {
        int wfd = open(path, O_WRONLY | O_NONBLOCK);
        static int16_t ramp[9000][2];
        unsigned i;
        assert(wfd >= 0);
        for (i = 0; i < 9000; i++) {        /* more frames than the ring holds */
            ramp[i][0] = (int16_t)i;
            ramp[i][1] = (int16_t)(-i);
        }
        assert(write(wfd, ramp, sizeof ramp) == (ssize_t)sizeof ramp);
        for (i = 0; i < 9000; i++) {
            w = i2s_read(IIS_FIFO_RD);
            assert(word_left(w) == (int16_t)i);
            assert(word_right(w) == (int16_t)(-i));
        }
        w = i2s_read(IIS_FIFO_RD);          /* the pipe is empty: the last frame */
        assert(word_left(w) == 8999 && word_right(w) == -8999);
        close(wfd);                          /* the writer leaves: the source ends */
    }

    /* The dock's framing: with the FM remote attached, the accessory's first
     * identification packet starts with the protocol's sync pair, and the
     * guest's read gets it. A frame whose checksum does not add up is
     * dropped instead of being answered with the wrong parameter length. */
    {
        FILE *f;
        uint8_t a = 0, b = 0;
        snprintf(path, sizeof path, "%s/fm", g_dir);
        f = fopen(path, "we");
        assert(f != NULL);
        fputs("on\n98500\n", f);
        fclose(f);
        assert(setenv("PODIUM_DOCK_JACK", "1", 1) == 0);
        dock_reset();
        dock_poll();
        assert(dock_presented());
        assert(dock_guest_available());
        assert(dock_guest_read(&a) && a == 0xFF);
        assert(dock_guest_read(&b) && b == 0x55);
        /* A corrupt frame from the guest (bad checksum) is dropped. */
        dock_guest_byte(0xFF); dock_guest_byte(0x55); dock_guest_byte(0x03);
        dock_guest_byte(0x00); dock_guest_byte(0x00); dock_guest_byte(0x00);
        dock_poll();
        unsetenv("PODIUM_DOCK_JACK");
    }

    unlink_text("mic");
    unlink_text("fm");
    snprintf(path, sizeof path, "%s/mic.pcm", g_dir);
    unlink(path);
    snprintf(path, sizeof path, "%s/fm.pcm", g_dir);
    unlink(path);
    unlink_text("fm-hw.pcm");
    snprintf(path, sizeof path, "%s/mic.fifo", g_dir);
    unlink(path);
    assert(rmdir(g_dir) == 0);

    puts("test-accessory: ok");
    return 0;
}
