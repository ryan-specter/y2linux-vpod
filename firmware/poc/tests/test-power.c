/* Host unit test for the guest's power sense (dev_i2c.c + dev_gpio.c, with
 * the bridge's real live USB switch from usb_bridge.c).
 *
 * The power pins and the PMU's charger status must follow the platform's
 * live USB switch: an unplug clears the guest's charging even while the
 * saved platform state still says "Charging", and the runtime's own
 * detector (power_tick -> host_battery) must notice it with no readable
 * platform state at all. The PMU's OOCS bit 2 is USB power present (set
 * while the cable is in), readable at the retail firmware's 0x08 and the
 * datasheet's 0x01.
 *
 * Build and run with test-power.sh (no player, no root).
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "dev.h"
#include "usb_bridge.h"

/* The I2C controller's register offsets (dev_i2c.c): CTRL, the 7-bit
 * address, and the byte registers, 4 bytes apart. */
#define I2C_CTRL      0x00u
#define I2C_ADDR      0x04u
#define I2C_DATA(n)   (0x0cu + 4u * (n))
#define I2C_CTRL_SEND 0x80u
#define I2C_CTRL_READ 0x20u

/* The GPIO input registers (dev_gpio.c): INPUT_VAL at 0x30, port B in
 * the first group and port L in the third. */
#define GPIO_B_INPUT  0x34u
#define GPIO_L_INPUT  0x13cu

/* ---- stubs for the runner services the models call ---- */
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
/* usb_bridge.c calls the S5L clock helper on WRITE BUFFER; this test has no
 * S5L machine and never sends that command. */
int s5l8702_clock_from_write_buffer(const uint8_t payload[12])
{
    (void)payload;
    return 0;
}
/* The RTC write path calls the host clock helpers (s5l8702.c); this test has
 * no guest clock or host NTP sync. */
void host_clock_save_rtc(void) {}
void host_time_sync_request(void) {}

/* Plug or unplug the simulated cable through the bridge's own override,
 * which the real usb_bridge_cable() reads. */
static void cable(int in) { assert(setenv("PODIUM_USB_CABLE", in ? "1" : "0", 1) == 0); }

/* Point the runtime's host-battery reader at a scratch platform gauge. */
static void write_power_json(const char *body) {
    static char path[] = "/tmp/test-power-json-XXXXXX";
    static int ready;
    if (!ready) {
        int fd = mkstemp(path);
        assert(fd >= 0);
        close(fd);
        assert(setenv("PODIUM_POWER_JSON", path, 1) == 0);
        ready = 1;
    }
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    assert(fputs(body, f) >= 0);
    assert(fclose(f) == 0);
}

/* One guest-style PMU read through the I2C controller: write the register
 * number, then read one byte (SEND starts the transfer, READ selects the
 * direction; the controller clears SEND itself). */
static uint32_t pmu_reg(uint32_t reg) {
    uint32_t v, ctrl, out = 0xdeadbeefu;

    v = 0x10;                               /* PMU address 0x08, write */
    i2c_access(I2C_ADDR, 1, &v, 1);
    v = reg;                                /* the register number */
    i2c_access(I2C_DATA(0), 1, &v, 1);
    ctrl = I2C_CTRL_SEND;                   /* one byte */
    i2c_access(I2C_CTRL, 1, &ctrl, 1);

    v = 0x11;                               /* PMU address 0x08, read */
    i2c_access(I2C_ADDR, 1, &v, 1);
    ctrl = I2C_CTRL_SEND | I2C_CTRL_READ;    /* one byte, read */
    i2c_access(I2C_CTRL, 1, &ctrl, 1);
    i2c_access(I2C_DATA(0), 0, &out, 1);
    return out & 0xffu;
}

/* A guest that writes one transaction to the PMU: the register number,
 * then the value (the controller writes each following byte to the next
 * register, so OOCC1 is 0x08 and the second byte is its value). */
static void pmu_write(uint32_t reg, uint32_t value) {
    uint32_t v, ctrl;

    v = 0x10;                               /* PMU address 0x08, write */
    i2c_access(I2C_ADDR, 1, &v, 1);
    v = reg;                                /* the register number */
    i2c_access(I2C_DATA(0), 1, &v, 1);
    v = value;                              /* its value */
    i2c_access(I2C_DATA(1), 1, &v, 1);
    ctrl = I2C_CTRL_SEND | 0x02;            /* SEND, two bytes (len-1 = 1) */
    i2c_access(I2C_CTRL, 1, &ctrl, 1);
}

/* The cell reading a guest gets: ADCC2 starts a conversion on the battery
 * channel (mux 2), ADCS1 and ADCS2 hold its ten bits. */
static unsigned battery_adc(void) {
    pmu_write(0x2f, 0x05);
    return pmu_reg(0x30) << 2 | (pmu_reg(0x31) & 3u);
}

static void expect_powered(int charging) {
    assert((gpio_read(GPIO_B_INPUT) & 0x01) == (charging ? 0u : 1u));  /* B0: 0 = charging */
    assert((gpio_read(GPIO_L_INPUT) & 0x20) == 0u);                  /* L5: USB power */
    assert((gpio_read(GPIO_L_INPUT) & 0x08) != 0u);                  /* L3: never FireWire */
    assert(pmu_reg(0x08) == 0x04u);                                  /* OOCS: USB power */
    assert(pmu_reg(0x01) == 0x04u);                                  /* the datasheet's OOCS too */
}

static void expect_unplugged(void) {
    assert((gpio_read(GPIO_B_INPUT) & 0x01) != 0u);                   /* B0: not charging */
    assert((gpio_read(GPIO_L_INPUT) & 0x20) != 0u);                   /* L5: no USB power */
    assert((gpio_read(GPIO_L_INPUT) & 0x08) != 0u);                   /* L3: never FireWire */
    assert(pmu_reg(0x08) == 0x00u);                                   /* OOCS: no USB power */
    assert(pmu_reg(0x01) == 0x00u);
}

int main(void) {
    /* The saved state says "Charging" while the cable is out: the model
     * must report no charger and not charging. */
    cable(0);
    i2c_reset();                             /* power_set(71,'f') at boot */
    expect_unplugged();
    power_set(70, 'c');
    expect_unplugged();

    /* The runtime's own detector must see the unplug with no readable
     * platform state: power_tick -> host_battery returns the live switch's
     * 'u' (with the level the guest already shows), and the pins clear. */
    power_tick(0);
    expect_unplugged();

    /* The cable is in and the battery is charging. */
    cable(1);
    power_set(70, 'c');
    expect_powered(1);

    /* Full: powered, not charging. */
    power_set(100, 'f');
    expect_powered(0);

    /* The runtime's host-battery detector must follow the platform gauge:
     * charging below 99 %, Charged at 99 % and above, and a stale Charging
     * JSON ignored once the cable is out. */
    write_power_json("{\"battery\":{\"percent\":80,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":false}}");
    cable(1);
    power_resume();
    power_tick(0);
    expect_powered(1);

    write_power_json("{\"battery\":{\"percent\":98,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":true}}");
    power_resume();
    power_tick(0);
    expect_powered(1);

    /* Below 99 % stays charging even if the JSON already says Full. */
    write_power_json("{\"battery\":{\"percent\":98,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(1);

    /* 99 % on a cable is Charged (the Y2 gauge rests at 99 % when full). */
    write_power_json("{\"battery\":{\"percent\":99,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(0);

    write_power_json("{\"battery\":{\"percent\":100,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(0);

    /* Below 99 %, Not charging on a cable is still the charging bolt. */
    write_power_json("{\"battery\":{\"percent\":98,\"status\":\"Not charging\","
                     "\"charging\":false,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(1);

    /* 100 % Not charging on a cable is Charged, not a mid-charge rest. */
    write_power_json("{\"battery\":{\"percent\":100,\"status\":\"Not charging\","
                     "\"charging\":false,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(0);

    /* The kernel reports Discharging while it starts a charge on a
     * charge-only cable: the cable is still present, so OOCS stays set and
     * the charging pin goes low. */
    write_power_json("{\"battery\":{\"percent\":50,\"status\":\"Discharging\","
                     "\"charging\":false,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(1);
    power_set(50, 'u');                    /* stale 'u' cannot drop the cable; it rests as 'r' */
    expect_powered(0);
    power_set(50, 'c');
    expect_powered(1);

    write_power_json("{\"battery\":{\"percent\":80,\"status\":\"Full\","
                     "\"charging\":false,\"full_latched\":false}}");
    power_resume();
    power_tick(0);
    expect_powered(1);

    write_power_json("{\"battery\":{\"percent\":80,\"status\":\"Charging\","
                     "\"charging\":true,\"full_latched\":false}}");
    cable(0);
    power_resume();
    power_tick(0);
    expect_unplugged();

    /* On battery the guest sees the level going down: the battery channel
     * reads lower at 30 % than at 80 %, without a cable ever moving. */
    {
        unsigned at80 = battery_adc();
        write_power_json("{\"battery\":{\"percent\":30,\"status\":\"Discharging\","
                         "\"charging\":false,\"full_latched\":false}}");
        power_tick(10000000);
        expect_unplugged();
        assert(battery_adc() < at80);
    }

    /* No gauge at all: the cable's return still reaches the guest. */
    unlink(getenv("PODIUM_POWER_JSON"));
    cable(1);
    power_tick(20000000);
    expect_powered(1);

    /* The finish anchor (podium-charge) is the pack's 100 %: on battery a
     * full pack at the finish gauge keeps showing 100 %, the ADC follows the
     * scaled level down, and a platform anchor_percent already scales
     * power.json so the file is not applied twice. */
    {
        static const char *A = "/tmp/test-power-anchor";
        FILE *f = fopen(A, "w");
        unsigned full_adc, raw46, raw90;

        assert(f != NULL && fputs("92\n", f) >= 0 && fclose(f) == 0);
        setenv("PODIUM_FULL_ANCHOR", A, 1);
        cable(0);
        power_set(100, 'u');
        full_adc = battery_adc();
        write_power_json("{\"battery\":{\"percent\":92,\"status\":\"Discharging\","
                         "\"charging\":false,\"full_latched\":false}}");
        power_resume();
        power_tick(30000000);
        assert(battery_adc() == full_adc);            /* 92 % at the anchor is 100 % */
        power_set(46, 'u');
        raw46 = battery_adc();
        write_power_json("{\"battery\":{\"percent\":46,\"status\":\"Discharging\","
                         "\"charging\":false,\"full_latched\":false}}");
        power_resume();
        power_tick(45000000);
        assert(battery_adc() > raw46 && battery_adc() < full_adc); /* 50 % > 46 % */
        remove(A);
        power_set(90, 'u');
        raw90 = battery_adc();
        write_power_json("{\"battery\":{\"percent\":90,\"status\":\"Discharging\","
                         "\"charging\":false,\"full_latched\":false,\"anchor_percent\":88.0}}");
        power_resume();
        power_tick(60000000);
        assert(battery_adc() == raw90);               /* platform anchor: no double scale */
        unsetenv("PODIUM_FULL_ANCHOR");
        cable(1);
        power_set(70, 'c');
        power_resume();
    }
    cable(1);
    power_set(70, 'c');
    power_resume();
    expect_powered(1);

    /* A guest that writes OOCC1 bit 0 powers off without disturbing the
     * OOCS status (the write goes to the write-only register). */
    pmu_write(0x08, 0x01);                   /* OOCC1, GOSTDBY */
    assert(poweroffs == 1);
    assert(pmu_reg(0x08) == 0x04u);

    puts("test-power: ok");
    return 0;
}
