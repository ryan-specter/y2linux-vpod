/* The hook contract: an unset HLE leaves the guest image alone. A named hook
 * installs only when the entry has the recorded prologue (see hle.c). This
 * test exists because the default used to be memcpy,memmove, which quietly
 * patched every boot while the header and the measurement record said hooks
 * were opt-in. Run by test-hle-default.sh; it needs no player and no page. */
#include "dev.h"
#include "hle.h"
#include "pv.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define IMAGE_WORDS (0x080000u)             /* 2 MiB, past both Video entries */

static uint32_t g_image[IMAGE_WORDS];
static unsigned g_installs;

/* A few words of guest memory for the scroll-step hook's object; every other
 * address reads 0 and ignores writes. Word accesses only, as the hook makes. */
#define OBJ_BASE 0x09000000u
static uint32_t g_obj[0x2000];

int mach_mem_read(uint32_t addr, int size, uint32_t *val) {
    (void)size;
    *val = addr - OBJ_BASE < sizeof g_obj ? g_obj[(addr - OBJ_BASE) / 4] : 0;
    return 0;
}

int mach_mem_write(uint32_t addr, int size, uint32_t val) {
    (void)size;
    if (addr - OBJ_BASE < sizeof g_obj) g_obj[(addr - OBJ_BASE) / 4] = val;
    return 0;
}

/* The wheel model's counts per detent, as the 6G machine reports them. */
uint32_t s5l8702_wheel_detent_counts(void) { return 8u; }

/* This host test runs with no machine selected; only an explicit hook name
 * installs one, as the unset-HLE cases below check. */
int s5l8702_enabled(void) { return 0; }

/* Run the installed wheel-detent hook once: one delta into one object, the
 * item count it returns. The trap address is the one hle_patch planted. */
static int32_t step(uint32_t trap, int32_t delta) {
    struct arm_cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = OBJ_BASE;
    c.r[1] = (uint32_t)delta;
    c.r[14] = 0x08001234u;
    assert(hle_run(trap, &c) == 1);
    assert(c.r[15] == 0x08001234u);                 /* back to the caller */
    return (int32_t)c.r[0];
}

/* hle_copy reads guest memory through this, but this test never runs a hook. */
uint8_t *mach_ram_ptr(uint32_t addr, uint32_t len) {
    (void)addr; (void)len;
    return NULL;
}

void pv_hle_install(void) { g_installs++; }
/* The last volume the hooks sent to the host, and how many they sent. */
static uint32_t g_vol_cb = 0xffffffffu;
static unsigned g_vol_n;
void mach_volume(uint32_t left, uint32_t right) { (void)right; g_vol_cb = left; g_vol_n++; }
void s5l8702_volume_hooked(void) {}
static uint32_t g_clicker_route;
void mach_clicker_route(uint32_t route) { g_clicker_route = route; }

/* Run the classic-output hook once: SetOutputLevel(level, channel). Returns
 * the level the guest's own stage keeps (r5). */
static uint32_t output(uint32_t trap, uint32_t level, uint32_t channel) {
    struct arm_cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = level;
    c.r[1] = channel;
    assert(hle_run(trap, &c) == 1);
    assert(c.r[15] == 0x81a66ccu && c.r[4] == channel);
    return c.r[5];
}

static void prologue(uint32_t addr, uint32_t a, uint32_t b, uint32_t c) {
    size_t w = addr / 4;
    g_image[w] = a;
    g_image[w + 1] = b;
    g_image[w + 2] = c;
}

int main(void) {
    /* The two Video entries and their shipped prologues. */
    prologue(0x07cae0u, 0xe3520003u, 0x9afe0d94u, 0xe210c003u);   /* memcpy */
    prologue(0x07cb94u, 0xe0503001u, 0x21520003u, 0x9affffcfu);   /* memmove */
    uint32_t memcpy0 = g_image[0x07cae0u / 4];
    uint32_t memmove0 = g_image[0x07cb94u / 4];

    unsetenv("HLE");
    assert(hle_patch(g_image, IMAGE_WORDS) == 0);
    assert(g_image[0x07cae0u / 4] == memcpy0);       /* image untouched */
    assert(g_image[0x07cb94u / 4] == memmove0);

    setenv("HLE", "none", 1);
    assert(hle_patch(g_image, IMAGE_WORDS) == 0);
    assert(g_image[0x07cae0u / 4] == memcpy0);

    setenv("HLE", "memcpy", 1);
    assert(hle_patch(g_image, IMAGE_WORDS) == 1);
    assert(g_image[0x07cae0u / 4] == 0xe51ff004u);    /* ldr pc, [pc, #-4] */
    assert(g_image[0x07cae0u / 4 + 1] == PV_HLE);
    assert(g_image[0x07cb94u / 4] == memmove0);       /* unnamed: untouched */
    assert(g_installs == 1);

    /* The Classic scroll step: a slow detent (8 counts) is one item whatever
     * the screen's own step and acceleration were; a split detent carries its
     * remainder; a fast detent adds the curve; a reversal and a pause are
     * slow again. */
    prologue(0x1bbce4u, 0xe92d41f0u, 0xe1a06002u, 0xe1a05001u);
    setenv("HLE", "wheel-detent", 1);
    assert(hle_patch(g_image, IMAGE_WORDS) == 1);
    assert(g_image[0x1bbce4u / 4] == 0xe51ff004u);
    uint32_t trap = g_image[0x1bbce4u / 4 + 1];
    g_obj[3] = 8;                                   /* the OS had doubled its factor three times */
    g_obj[6] = 3;                                   /* a Cover Flow-like 3 counts per item */
    usleep(150000);
    assert(step(trap, 8) == 1);                     /* a slow detent: one item */
    assert(g_obj[3] == 1 && g_obj[4] == 8 && g_obj[5] == 0);
    /* The screen takes one item per call. A merged two-detent delta returns
     * one now and one on the next delta-0 call, so the second detent is not
     * lost. A spin leaves extra items pending for the same drain. */
    assert(step(trap, 16) == 1);
    assert(step(trap, 0) == 1);
    assert(step(trap, 0) == 0);
    assert(step(trap, 8) == 1);
    assert(step(trap, 8) == 1);
    assert(step(trap, 8) == 1);
    assert(step(trap, 8) == 1);                     /* the fourth fast detent starts a tail */
    assert(step(trap, 0) == 1);
    g_obj[5] = 0;
    usleep(150000);
    assert(step(trap, 5) == 0 && g_obj[5] == 5);    /* half a detent waits */
    assert(step(trap, 3) == 1 && g_obj[5] == 0);    /* and the rest completes it */
    usleep(150000);
    assert(step(trap, -8) == -1);                   /* a reversal is one item */
    assert(step(trap, 0) == 0);

    /* The Classic output stage: SetVolume sends channel 0 (the listener's
     * level after the limit) and then channel 1 (the fade stage, 256). Only
     * channel 0 reaches the host; the fade channel must not reset it to full. */
    prologue(0x1b165cu, 0xe1a05000u, 0xe1a04001u, 0xebfa1aadu);
    setenv("HLE", "classic-output", 1);
    assert(hle_patch(g_image, IMAGE_WORDS) == 1);
    uint32_t out_trap = g_image[0x1b165cu / 4 + 1];
    assert(output(out_trap, 128, 0) == 256u);        /* guest stage held at full */
    assert(g_vol_cb == 602u && g_vol_n == 1);       /* -6.02 dB to the host */
    assert(output(out_trap, 256, 1) == 256u);        /* the fade channel stays in the guest */
    assert(output(out_trap, 200, 1) == 200u);        /* a fade ramp is not forced to full */
    assert(g_vol_cb == 602u && g_vol_n == 1);       /* and never reaches the host */
    assert(output(out_trap, 0, 0) == 256u && g_vol_cb == 0xffffu); /* mute */

    /* Preferences_GetClickerRoute reads [browser+0xf00]+0xb00 and returns it;
     * the hook publishes the same word to the host's click gate. */
    prologue(0x51594u, 0xe5900f00u, 0xe5900b00u, 0xe12fff1eu);
    setenv("HLE", "clicker-route", 1);
    assert(hle_patch(g_image, IMAGE_WORDS) == 1);
    uint32_t route_trap = g_image[0x51594u / 4 + 1];
    g_obj[0xf00 / 4] = OBJ_BASE + 0x100u;
    g_obj[0xc00 / 4] = CLICKER_BOTH;      /* prefs + 0xb00 */
    struct arm_cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = OBJ_BASE;
    c.r[14] = 0x08001234u;
    assert(hle_run(route_trap, &c) == 1);
    assert(c.r[0] == CLICKER_BOTH);
    assert(c.r[15] == 0x08001234u);
    assert(g_clicker_route == CLICKER_BOTH);

    puts("test-hle-default: PASS (one item per call, merged detents drain, reversal, volume channel 0 only)");
    return 0;
}
