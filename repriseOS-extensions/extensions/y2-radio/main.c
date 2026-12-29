/* SPDX-License-Identifier: GPL-3.0-only */

/* Y2 Radio: the Radio item and screen for the Y2 FM tuner.
 *
 * FM mode On: podium-radio-ctl presents the emulated Apple Radio Remote
 * while the tuner exists, a plug is in the 3.5 mm jack and the mode is On.
 * OSOS then shows its own Radio row, its own RadioIcon pane (the Radio
 * picture, the frequency text bound to property 0x6281 and the static Dark
 * signal badge) and its own Radio screen (Radio_Screen 0x0dad0abe /
 * Radio_Screen_Default 0x0dad0abf). The extension adds no row, pane or
 * status-bar indicator in this mode; it only keeps two raw hooks bound so
 * the stock Radio screen is driven from the Y2 tuner: the stock Radio Remote
 * provider at TRadioCntlr+0x88 is replaced by a copy whose power, tune,
 * status and seek methods answer from podium-radio-ctl, and the property
 * getter supplies the frequency and RDS strings. Play/Pause on the screen is
 * OSOS's own standby toggle (provider power 0/1), and volume is OSOS's system
 * volume, which the emulator applies to the FM relay sound like any other
 * guest audio. The native Radio screen's own status bar draws the signal
 * icon through property 0x6287; no extension indicator is added to the main
 * menu.
 *
 * FM mode Alt: the screen cannot stay in the guest because the Iridium FM
 * interface runs with the guest stopped. The extension shows its own Radio
 * row, with the Radio picture and badge but no frequency because the tuner
 * is not running while the guest shows it. Choosing the row asks first (a
 * Cancel / Start Radio dialog like Apple's own choices), then asks the host
 * to open its FM player (`fm-open`): the front end stops the guest, runs the
 * Iridium OSOS-replica Radio screen, and restarts the guest on exit.
 *
 * The stock Radio screen's property getter is the vtable slot at 0x089899f8
 * (expected 0x08110924); its tuner provider is the object at TRadioCntlr+0x88,
 * whose vtable (0x089afd68) supplies availability, power, tune,
 * status/frequency and seek at +0x20, +0x24, +0x40, +0x44, +0x4c and +0x50.
 * RepriseOS 0.5.5 shares only eight raw-site hook slots between every
 * extension, so the screen binds two hooks (property getter and availability)
 * and swaps the provider object to a copy with those six methods replaced; the
 * other methods keep the stock OSOS code on a copy of the object state.
 *
 * Properties fed from the host: 0x6280 the frequency with unit ("102.4 MHz"),
 * 0x6281 the frequency alone ("102.4"), 0x6282 the RDS station name (or the
 * stock "Radio" fallback when there is none), and 0x6283 the RDS RadioText
 * line (blank when there is none: the frequency belongs to the big digits and
 * the tuning scale, not to the RDS area). The signal icon, pause glyph, ticks
 * and scanning frames stay the stock getter's own answers from the model
 * state the stock OSOS code keeps. */

#include "fm_state.h"
#include "osos-2.0.5.h"
#include "host.h"
#include "radio.h"
#include "radio_state.h"
#include "rv_api.h"
#include "rv_media.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

#define T(key) rv_text(self, RV_TEXT(key))
#define POLL_MS 1500
enum { KEY_SHOW_RADIO = 1, KEY_SHOW_ROW = 2 };

/* Host FM operations in s5l8702.c / podium-radio-ctl. */
enum {
    FM_OP_STATE = 46,
    FM_OP_POWER = 51,
    FM_OP_TUNE = 52,
    FM_OP_SEEK = 53,
    FM_OP_RDS = 57,
};

/* OSOS 2.0.5 native Radio screen and controller. */
#define RADIO_SCREEN 0x0dad0abeu
#define RADIO_LAYOUT 0x0dad0abfu
#define OSOS_UI_GET_CONTROLLER_REGISTRY 0x081d5950u
#define OSOS_UI_CREATE_SCREEN_CONTROLLER 0x081d59e0u
#define OSOS_SCREEN_CONTROLLER_CREATE_NAMED 0x0812a0d8u
/* TRadioCntlr's own frequency setter: stores the new kHz, updates the tuning
 * dial and tells the views (the stock code calls it when a seek reports the
 * station it found). Used after a host seek so Apple's screen follows it. */
#define OSOS_RADIO_SET_FREQUENCY 0x081114a4u
/* TRadioCntlr standby/stop (0x08111228): provider power(0), state byte +0x2c
 * = 2 (not playing/paused) and property/status updates, so the shared status
 * bar drops the radio signal icon when the Radio screen closes. */
#define OSOS_RADIO_STANDBY 0x08111228u
#define OSOS_RADIO_NOTIFY_TYPE 0x2a2a2a2au
/* Native OSOS settings model, item visibility and Main Menu list update.
 * SettingsModel_ToggleMainMenuItem uses these same calls, but returns early
 * when the Main Menu view is not loaded yet (the extension starts before the
 * menu), leaving the row byte changed and the menu without the row. */
#define OSOS_SETTINGS_MODEL_GET 0x081e0ff4u
#define OSOS_ITEM_SET_VISIBLE 0x0827e3a8u
#define OSOS_LIST_SET_ITEM_VISIBLE 0x08167f40u
#define OSOS_MUSIC_ROWS 0x08a81898u
#define OSOS_UI_GET 0x0817dde4u
#define OSOS_UI_RES_GET 0x0826c594u
#define OSOS_VIEW_REFRESH 0x08265628u
#define PROPERTY_STRING 0x53747220u

/* TRadioCntlr's tuner provider: [TRadioCntlr+0x88] points at an object whose
 * first word is the vtable at 0x089afd68. The table runs to 0x089afdec (the
 * next class's table) and the stock methods it keeps call its own slots +0x64
 * and +0x6c: a shorter copy leaves those words outside fake_vtable and the
 * first such call jumps to garbage (the 64AA75F2 RepriseOS panic). */
#define RADIO_VTABLE 0x089afd68u
#define RADIO_VTABLE_WORDS 33u
#define RADIO_PROVIDER_OFFSET 0x88u
#define RADIO_PROVIDER_COPY 0x70u

static rv_extension_handle self;
static struct rv_timer *poll;
static struct rv_timer *standby_retry_timer;
static int active;
static int native_opened;
static struct y2_radio_state state;
static char freq_mhz[16];
static char freq_plain[16];
static char rds_ps[96];
static char rds_rt[192];
static char pane_buf[16];
static char error_message[48];
static char error_detail[96];
static uintptr_t fake_vtable[RADIO_VTABLE_WORDS];
static uintptr_t fake_provider_bytes[RADIO_PROVIDER_COPY / sizeof(uintptr_t)];
static int fake_ready;
static uint32_t swapped_model;
static uintptr_t swapped_provider;
static int host_started; /* the host tuner and audio relay are on */
static void *native_controller; /* Apple's pushed Radio screen, while it is up */
static void *menu_controller;   /* the screen under it, from the idle polls */
static int standby_pending;     /* tell the menu status bar again on its first idle poll */

/* Copy a non-negative integer as decimal digits without stdio. */
static void number_text(int value, char *out, unsigned capacity)
{
    char reverse[12];
    unsigned n = 0, r = 0;
    unsigned v = value < 0 ? 0u : (unsigned)value;

    if (!out || !capacity)
        return;
    if (v == 0) {
        out[0] = '0';
        out[1] = 0;
        return;
    }
    /* Subtract instead of dividing: the freestanding ARM build has no
     * libgcc raise stub, and a division helper pulls one in. */
    while (v > 0 && r < sizeof reverse) {
        unsigned quotient = 0;
        while (v >= 10u) {
            v -= 10u;
            quotient++;
        }
        reverse[r++] = (char)('0' + v);
        v = quotient;
    }
    while (r > 0 && n + 1 < capacity)
        out[n++] = reverse[--r];
    out[n] = 0;
}

static int host_call(int op, const char *request, char *reply, unsigned capacity)
{
    char detail[64];

    if (!reply || !capacity)
        return 0;
    if (radio_call((enum radio_op)op, request, reply, capacity) != RADIO_ANSWERED)
        return 0;
    return !radio_error_detail(reply, detail, sizeof detail);
}

static void update_strings(void)
{
    y2_radio_format_khz(state.khz, 1, freq_mhz, sizeof freq_mhz);
    y2_radio_format_khz(state.khz, 0, freq_plain, sizeof freq_plain);
}

/* Read the host FM state. `with_rds` also fetches the tuned station's RDS
 * text; the pane caption needs only the frequency and mode. */
static void refresh_state_with(int with_rds)
{
    char reply[384], rds[512], detail[64];

    state.available = state.jack = state.powered = 0;
    state.khz = 0;
    state.signal = 0;
    state.stereo = 0;
    state.mode[0] = 0;
    if (with_rds)
        rds_ps[0] = rds_rt[0] = 0;
    if (!self || !host_here())
        return;
    if (radio_call(RADIO_OP_FM_STATE, NULL, reply, sizeof reply) != RADIO_ANSWERED)
        return;
    if (radio_error_detail(reply, detail, sizeof detail))
        return;
    y2_radio_parse(reply, &state);
    if (!y2_radio_active(&state))
        rds_ps[0] = rds_rt[0] = 0;
    else if (with_rds) {
        if (host_call(FM_OP_RDS, NULL, rds, sizeof rds)) {
            y2_radio_line_field(rds, "psn", rds_ps, sizeof rds_ps);
            y2_radio_line_field(rds, "rt", rds_rt, sizeof rds_rt);
        }
    }
    update_strings();
}

static void refresh_state(void)
{
    refresh_state_with(1);
}

static int host_power(int on, int khz)
{
    char reply[96], req[16];

    if (!host_call(FM_OP_POWER, on ? "on" : "off", reply, sizeof reply))
        return 0;
    if (on && khz >= 87500 && khz <= 108000) {
        number_text(khz, req, sizeof req);
        if (!host_call(FM_OP_TUNE, req, reply, sizeof reply))
            return 0;
    }
    return 1;
}

static int current_khz(void)
{
    return state.khz >= 87500 && state.khz <= 108000 ? state.khz : 98500;
}

static void start_host_radio(void)
{
    int khz = current_khz();

    state.khz = khz;
    update_strings();
    host_power(1, khz);
    state.powered = 1;
    host_started = 1;
}

static void stop_host_radio(void)
{
    char reply[64];

    host_call(FM_OP_POWER, "off", reply, sizeof reply);
    state.powered = 0;
    host_started = 0;
}

/* Put Apple's Radio model in its stopped state (+0x2c = 2) and notify the
 * views bound to its properties. The Radio screen does not do this when Menu
 * pops it or the antenna leaves, so the shared status bar kept the signal
 * icon after the radio had stopped. */
static void radio_standby(void)
{
    if (swapped_model)
        ((void (*)(uint32_t))(uintptr_t)OSOS_RADIO_STANDBY)(swapped_model);
}

/* Tuner provider methods in the copied vtable. They run in place of the
 * stock Radio Remote wrappers while the host has the tuner active for this
 * guest (FM mode On, or Alt on a build that opens the screen there); when the
 * host says otherwise they answer zero and never touch it. */
static int mode_is(const char *mode)
{
    const char *a = state.mode, *b = mode;

    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int host_drive_active(void)
{
    return host_here() && y2_radio_active(&state);
}

/* While FM mode is On the emulated Radio Remote owns the native Radio screen
 * provider, jack or not. When the 3.5 mm plug leaves, OSOS still holds an
 * open Radio screen and calls this provider; keep answering it with the last
 * state instead of falling through to the stock iAP wrapper (its remote has
 * just gone away). That fall-through was the guest watchdog reset on unplug. */
static int native_mode_on(void)
{
    return host_here() && mode_is("on");
}

static void *top_controller(void);

static uint32_t fake_available(uint32_t provider)
{
    (void)provider;
    /* OSOS asks availability for the Radio row and the Radio screen. Answer
     * yes only while the host really drives the tuner (mode On, tuner and
     * 3.5 mm plug present); an unplug hides the row without falling through
     * to the vanished iAP wrapper. */
    if (!native_mode_on())
        return 0;
    return host_drive_active();
}

static uint32_t fake_power(uint32_t provider, uint32_t on)
{
    (void)provider;
    if (!native_mode_on())
        return 0;
    if (on) {
        if (host_drive_active()) {
            /* Native Radio row path: OSOS may call power(1) after pushing its
             * Radio screen or before the push completes. Remember the top
             * controller only when it is not the menu under it; poll_tick
             * captures the Radio controller on the next tick otherwise. */
            if (!native_controller) {
                void *top = top_controller();
                if (top && top != menu_controller)
                    native_controller = top;
            }
            start_host_radio();
            standby_pending = 0;
        }
    } else if (host_started || state.powered) {
        stop_host_radio();
    }
    return 0;
}

/* Provider +0x44: the tuner's current frequency (the stock wrapper takes the
 * output pair first and the provider object second, and fills both words:
 * the last tuned kHz and the tuner's own reading). Whoever asks gets the host
 * tuner's frequency while Alt mode drives it. */
static uint32_t fake_status(uint32_t out, uint32_t provider)
{
    (void)provider;
    if (!native_mode_on() || !out)
        return 0;
    *(uint32_t *)(uintptr_t)out = (uint32_t)state.khz;
    *(uint32_t *)(uintptr_t)(out + 4) = (uint32_t)state.khz;
    return 1;
}

static uint32_t fake_tune(uint32_t provider, uint32_t khz)
{
    char reply[96], req[16];

    (void)provider;
    if (!native_mode_on() || khz < 87500 || khz > 108000)
        return 0;
    if (!host_drive_active())
        return 1;
    state.khz = (int)khz;
    update_strings();
    number_text(state.khz, req, sizeof req);
    if (host_call(FM_OP_TUNE, req, reply, sizeof reply)) {
        int got;
        if (y2_radio_line_int(reply, "khz", &got) &&
            got >= 87500 && got <= 108000)
            state.khz = got;
        update_strings();
    }
    return 1;
}

static uint32_t fake_seek(uint32_t provider, const char *direction)
{
    char reply[128];

    (void)provider;
    if (!native_mode_on())
        return 0;
    if (!host_drive_active())
        return 1;
    if (host_call(FM_OP_SEEK, direction, reply, sizeof reply)) {
        int got;
        if (y2_radio_line_int(reply, "khz", &got) &&
            got >= 87500 && got <= 108000) {
            state.khz = got;
            update_strings();
            /* A real Radio Remote reports the station it found; Apple's
             * controller then runs its own frequency setter, which moves
             * the dial and repaints the digits and title. Do the same. */
            if (swapped_model)
                ((void (*)(uint32_t, uint32_t, uint32_t))(uintptr_t)OSOS_RADIO_SET_FREQUENCY)(
                    swapped_model, (uint32_t)got, 0);
        }
    }
    return 1;
}

static uint32_t fake_seek_up(uint32_t provider)
{
    return fake_seek(provider, "up");
}

static uint32_t fake_seek_down(uint32_t provider)
{
    return fake_seek(provider, "down");
}

static void ensure_fake_provider(void)
{
    const volatile uintptr_t *stock;
    volatile uintptr_t *copy;
    unsigned i;

    if (fake_ready)
        return;
    stock = (const volatile uintptr_t *)(uintptr_t)RADIO_VTABLE;
    copy = fake_vtable;
    /* Keep both pointers in registers: otherwise GCC folds the difference of
     * the two addresses into one relocation, which the RVX packer refuses
     * because the value is not an address inside the module. */
    __asm__ volatile("" : "+r"(stock), "+r"(copy));
    for (i = 0; i < RADIO_VTABLE_WORDS; i++)
        copy[i] = stock[i];
    fake_vtable[0x20 / 4] = (uintptr_t)&fake_available;
    fake_vtable[0x24 / 4] = (uintptr_t)&fake_power;
    fake_vtable[0x40 / 4] = (uintptr_t)&fake_tune;
    fake_vtable[0x44 / 4] = (uintptr_t)&fake_status;
    fake_vtable[0x4c / 4] = (uintptr_t)&fake_seek_up;
    fake_vtable[0x50 / 4] = (uintptr_t)&fake_seek_down;
    fake_ready = 1;
}

static void restore_provider(void);

/* Put the copied provider object at TRadioCntlr+0x88. Its other vtable
 * methods keep running on a byte-for-byte copy of the stock state. */
static void swap_provider(uint32_t model, uintptr_t original)
{
    volatile uintptr_t *src = (volatile uintptr_t *)(uintptr_t)original;
    unsigned i;

    ensure_fake_provider();
    /* A previous Radio screen may already be gone, so do not write to its
     * model; only the new model is live here. */
    swapped_model = 0;
    swapped_provider = 0;
    for (i = 0; i < RADIO_PROVIDER_COPY / sizeof(uintptr_t); i++)
        fake_provider_bytes[i] = src[i];
    fake_provider_bytes[0] = (uintptr_t)fake_vtable;
    swapped_model = model;
    swapped_provider = original;
    *(volatile uintptr_t *)(uintptr_t)(model + RADIO_PROVIDER_OFFSET) =
        (uintptr_t)fake_provider_bytes;
}

static void restore_provider(void)
{
    if (swapped_model && swapped_provider) {
        volatile uintptr_t *slot =
            (volatile uintptr_t *)(uintptr_t)(swapped_model + RADIO_PROVIDER_OFFSET);

        if (*slot == (uintptr_t)fake_provider_bytes)
            *slot = swapped_provider;
    }
    swapped_model = 0;
    swapped_provider = 0;
}

/* Create Apple's Radio screen controller. The screen class is registered by
 * OSOS itself; the named factory is a fallback for builds whose registry
 * lookup needs the RadioApp name explicitly. */
/* The controller on top of OSOS's navigation stack. Apple's Radio screen is
 * pushed there; once another controller is on top (Menu popped the screen)
 * the Radio screen is gone and the tuner must stop. */
static void *top_controller(void)
{
    void *nav = Navigator_Get();

    return nav ? RV_FIELD(nav, Navigator_top_controller, void *) : NULL;
}

static void *create_native_radio(void)
{
    typedef void *(*get_fn)(void);
    typedef void *(*create_fn)(void *, uint32_t, uint32_t, uint32_t);
    typedef void *(*named_fn)(const char *, uint32_t, uint32_t, uint32_t);
    static const char radio_app[] = "RadioApp";
    void *registry, *controller;

    if (!host_here())
        return NULL;
    registry = ((get_fn)(uintptr_t)OSOS_UI_GET_CONTROLLER_REGISTRY)();
    if (!registry)
        return NULL;
    controller = ((create_fn)(uintptr_t)OSOS_UI_CREATE_SCREEN_CONTROLLER)(
        registry, RADIO_SCREEN, RADIO_LAYOUT, 0);
    if (!controller)
        controller = ((named_fn)(uintptr_t)OSOS_SCREEN_CONTROLLER_CREATE_NAMED)(
            radio_app, RADIO_SCREEN, RADIO_LAYOUT, 0);
    return controller;
}

/* Raw hook 0: TRadioCntlr property getter. It answers the frequency and RDS
 * strings from the host and, on its first call while the host drives the
 * tuner, swaps TRadioCntlr's tuner provider to the copied object.
 *
 * 0x6282 is the station name the status bar shows (the stock getter falls
 * back to the "Radio" string when it has none), and 0x6283 is the RDS text
 * line at the bottom of the Default layout. When the host has no RDS text for
 * either, the frequency is not repeated there: 0x6282 falls through to the
 * stock answer ("Radio") and 0x6283 answers an empty string. */
static uint32_t radio_property(uint32_t model, uint32_t type, uint32_t property,
                               uint32_t out, const void *next)
{
    if (native_mode_on() && model) {
        volatile uintptr_t *slot =
            (volatile uintptr_t *)(uintptr_t)(model + RADIO_PROVIDER_OFFSET);
        uintptr_t original = *slot;

        if (original && original != (uintptr_t)fake_provider_bytes)
            swap_provider(model, original);
        if (host_drive_active() && out && type == PROPERTY_STRING) {
            const char *value = NULL;

            if (property == 0x6280) /* frequency text, e.g. 106.5 MHz */
                value = freq_mhz;
            else if (property == 0x6281) /* frequency without the unit */
                value = freq_plain;
            else if (property == 0x6282 && rds_ps[0]) /* station name */
                value = rds_ps;
            else if (property == 0x6283) /* RDS RadioText line, blank if none */
                value = rds_rt;
            if (value) {
                *(const char **)(uintptr_t)out = value;
                return 1;
            }
        }
    }
    return rv_hook_next(next, model, type, property, out, 0, 0);
}

/* Raw hook 1: tuner provider availability (+0x20), for any call that still
 * reaches the stock provider object before the first property read. */
static uint32_t radio_tuner_available(uint32_t provider, const void *next)
{
    if (native_mode_on())
        return host_drive_active();
    return rv_hook_next(next, provider, 0, 0, 0, 0, 0);
}

/* Only the two hooks the shared pool can spare: the first property read swaps
 * the provider vtable (power, tune and seek) as described above. */
static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_RAW_SITE(0), radio_property),
    RV_HOOK_FILTER(RV_RAW_SITE(1), radio_tuner_available),
};

/* Apple's own OSOS Main Menu row table: 34 rows of 20 bytes at 0x08a815f0.
 * A row's title word is at +4 (the Radio row's is 0x0dad00de) and its
 * visibility byte at +0x10. When the emulated Radio Remote attaches in FM
 * mode On, OSOS shows its own Radio row; the extension then hides its own
 * row so there is one Radio item and the stock provider owns the radio. */
#define OSOS_MAIN_ROWS 0x08a815f0u
#define OSOS_MAIN_ROW_COUNT 34u
#define OSOS_MAIN_ROW_STRIDE 20u
#define OSOS_MAIN_RADIO_TITLE 0x0dad00deu

static volatile uint8_t *stock_radio_row(void)
{
    volatile uint8_t *rows = (volatile uint8_t *)(uintptr_t)OSOS_MAIN_ROWS;
    unsigned i;

    for (i = 0; i < OSOS_MAIN_ROW_COUNT; i++) {
        volatile uint8_t *row = rows + i * OSOS_MAIN_ROW_STRIDE;

        if (*(volatile uint32_t *)(volatile void *)(row + 4) == OSOS_MAIN_RADIO_TITLE)
            return row;
    }
    return NULL;
}

static int stock_row_synced;

/* Apply a row's native item visibility and live list membership. The Main
 * Menu row table and the parallel Music Menu row are kept in step, as OSOS's
 * own toggle does, but without its early return when the menu view is not
 * up yet; the poll retries until the settings model and list exist. */
static void apply_stock_radio_visibility(volatile uint8_t *row, int visible)
{
    volatile uint8_t *music = (volatile uint8_t *)(uintptr_t)OSOS_MUSIC_ROWS;
    void *model = ((void *(*)(void))(uintptr_t)OSOS_SETTINGS_MODEL_GET)();
    uintptr_t list;
    unsigned i;

    if (!model)
        return;
    list = *(volatile uintptr_t *)((char *)model + 0x378);
    ((void (*)(uint32_t, uint32_t))(uintptr_t)OSOS_ITEM_SET_VISIBLE)(
        *(volatile uint32_t *)(volatile void *)(row + 0), visible ? 1u : 0u);
    if (list)
        ((void (*)(uintptr_t, uint32_t, uint32_t))(uintptr_t)OSOS_LIST_SET_ITEM_VISIBLE)(
            list, *(volatile uint32_t *)(volatile void *)(row + 0xc), visible ? 1u : 0u);
    for (i = 0; i < OSOS_MAIN_ROW_COUNT; i++) {
        volatile uint8_t *m = music + i * OSOS_MAIN_ROW_STRIDE;

        if (*(volatile uint32_t *)(volatile void *)(m + 4) == OSOS_MAIN_RADIO_TITLE) {
            m[0x10] = visible ? 1u : 0u;
            ((void (*)(uint32_t, uint32_t))(uintptr_t)OSOS_ITEM_SET_VISIBLE)(
                *(volatile uint32_t *)(volatile void *)(m + 0), visible ? 1u : 0u);
            break;
        }
    }
}

/* Show or hide OSOS's own Radio row so the menu and pane follow the jack and
 * host state without a key press. Returns 1 when the row or its list entry
 * changed and the menu must repaint. */
static int set_stock_radio_row(int visible)
{
    volatile uint8_t *row = stock_radio_row();
    int changed = 0;

    if (!row)
        return 0;
    if ((row[0x10] != 0) != (visible != 0)) {
        row[0x10] = visible ? 1u : 0u;
        stock_row_synced = 0;
        changed = 1;
    }
    if (!stock_row_synced) {
        apply_stock_radio_visibility(row, visible);
        if (((void *(*)(void))(uintptr_t)OSOS_SETTINGS_MODEL_GET)() != NULL)
            stock_row_synced = 1;
        changed = 1;
    }
    if (changed) {
        void *app = ((void *(*)(void))(uintptr_t)OSOS_UI_GET)();

        if (app) {
            void **vt = *(void ***)app;
            void *view = ((void *(*)(void *, uint32_t))(void *)(uintptr_t)vt[0xf8 / 4])(
                app, 0x0dad01b3u);

            if (view &&
                ((void *(*)(void *, uint32_t))(uintptr_t)OSOS_UI_RES_GET)(
                    view, 0x1700u))
                ((void (*)(void *))(uintptr_t)OSOS_VIEW_REFRESH)(view);
        }
    }
    return changed;
}

/* Tell the native Radio model that the host frequency changed, so the Radio
 * pane caption and an open Radio screen show the new station. The stock
 * setter moves the dial and notifies 0x6280; 0x6281, the pane's plain text,
 * is notified here too. */
static void radio_frequency_changed(void)
{
    volatile uintptr_t *vtable;
    uintptr_t notify;

    if (!swapped_model)
        return;
    ((void (*)(uint32_t, uint32_t, uint32_t))(uintptr_t)OSOS_RADIO_SET_FREQUENCY)(
        swapped_model, (uint32_t)state.khz, 0);
    vtable = *(volatile uintptr_t * volatile *)(uintptr_t)swapped_model;
    notify = vtable ? vtable[0x58 / 4] : 0;
    if (notify)
        ((void (*)(uint32_t, uint32_t, uint32_t))notify)(
            swapped_model, OSOS_RADIO_NOTIFY_TYPE, 0x6281u);
}

static int row_shown;
static int hooks_bound;
static int bind_radio_hooks(void);
static void unbind_radio_hooks(void);

static void set_active(int now, int row)
{
    if (!self)
        return;
    if (now == active && row == row_shown &&
        rv_setting_get_int(self, KEY_SHOW_RADIO) == now &&
        rv_setting_get_int(self, KEY_SHOW_ROW) == row)
        return;
    active = now;
    row_shown = row;
    if (rv_setting_get_int(self, KEY_SHOW_RADIO) != active)
        rv_setting_set_int(self, KEY_SHOW_RADIO, active);
    if (rv_setting_get_int(self, KEY_SHOW_ROW) != row_shown)
        rv_setting_set_int(self, KEY_SHOW_ROW, row_shown);
    rv_ui_refresh(self, NULL);
}

static void standby_retry(void *arg);

static void poll_tick(void *arg)
{
    int old_khz = state.khz;
    int was_row = row_shown;
    int now_active, now_row, row_changed = 0, stopped = 0;

    (void)arg;
    if (!self || !host_here())
        return;
    refresh_state();
    now_active = y2_radio_active(&state);
    /* FM mode On: podium-radio-ctl keeps the emulated Radio Remote attached
     * while the tuner and 3.5 mm plug are present, so OSOS shows its own
     * Radio row and RadioIcon pane. Leave the stock row to OSOS; only clear
     * a stale row when the host says the radio is not active (no plug, Alt
     * or Off). The extension's own row is for Alt only, where the Iridium
     * player runs with the guest stopped. */
    now_row = now_active && mode_is("alt");
    if (mode_is("on") && now_active)
        row_changed = set_stock_radio_row(1);
    else
        row_changed = set_stock_radio_row(0);
    /* FM mode On: bind the two raw hooks while the mode is On, jack or not.
     * Keeping them bound across an unplug or replug is what keeps an open
     * Radio screen alive: unbinding them while OSOS still calls the provider
     * sent it to the vanished iAP remote and the guest watchdog reset. Also
     * pause/resume the host relay when the antenna plug leaves and returns
     * while the screen is open. */
    if (mode_is("on")) {
        bind_radio_hooks();
        if (!now_active && host_started) {
            stop_host_radio();
            radio_standby();
            standby_pending = 1;
            stopped = 1;
        }
    } else if (hooks_bound) {
        unbind_radio_hooks();
    }
    /* Apple's Radio screen does not call provider power(0) when Menu pops it:
     * stop the tuner and relay as soon as it is no longer the top screen, and
     * clear the model's playing state so the status bar signal icon goes.
     * The Radio controller is whichever top controller is not the menu under
     * it; an exit before the first poll (top back on the menu) stops too. */
    {
        void *top = top_controller();

        if (native_controller) {
            /* The Radio screen is gone however the host was stopped (Menu,
             * another app, or an unplug that already powered the tuner off).
             * Put the stock provider back so nothing outside the Radio screen
             * can reach the copied vtable, then stop the radio. */
            if (!top || top != native_controller) {
                stop_host_radio();
                native_controller = NULL;
                radio_standby();
                standby_pending = 1;
                restore_provider();
                stopped = 1;
            }
        } else if (!host_started) {
            /* Keep the Main Menu controller seen first. A Radio screen opened
             * from OSOS's own row starts with the host still off; recording it
             * as the menu would make the next poll stop its tuner as soon as
             * playback starts. */
            if (top && !menu_controller)
                menu_controller = top;
        } else if (top && menu_controller) {
            if (top != menu_controller) {
                native_controller = top;
            } else {
                stop_host_radio();
                radio_standby();
                standby_pending = 1;
                restore_provider();
                stopped = 1;
            }
        }
    }
    /* The menu redrew its status bar while the model still said playing; a
     * second standby notification on the first idle poll reaches the menu
     * view now that it is on top, so the signal icon goes without a key. */
    if (standby_pending && !standby_retry_timer)
        standby_retry_timer = rv_timer_start(self, 300, 0, standby_retry, NULL);
    if (standby_pending && !host_started && top_controller() &&
        top_controller() == menu_controller) {
        radio_standby();
        standby_pending = 0;
        stopped = 1;
    }
    /* A tuner left powered by an earlier session (a guest restart after a
     * crash, for example) is not a radio this session plays: stop it here,
     * since no Radio screen owns it. */
    if (state.powered && !host_started)
        stop_host_radio();
    set_active(now_active, now_row);
    /* The pane shows the tuned frequency: repaint it when the station or the
     * row's visibility changed. Also repaint after hiding a stale stock row. */
    if (row_changed) {
        rv_ui_refresh(self, NULL);
        rv_ui_redraw(self);
    }
    if (now_active && mode_is("on") && state.khz != old_khz) {
        radio_frequency_changed();
        rv_ui_redraw(self);
    }
    if (now_row && was_row && state.khz != old_khz)
        rv_ui_refresh(self, NULL);
    if (stopped)
        rv_ui_redraw(self);
}

/* Run on the next tick after the Radio screen closes: the menu drew its
 * status bar before the model stopped, so notify it again now that it is on
 * top, then repaint the top bar without waiting for the next poll. */
static void standby_retry(void *arg)
{
    (void)arg;
    standby_retry_timer = NULL;
    if (standby_pending && !host_started && top_controller() &&
        top_controller() == menu_controller) {
        radio_standby();
        standby_pending = 0;
        rv_ui_redraw(self);
    }
}

static void start_poll(void)
{
    if (poll || !self || !host_here())
        return;
    poll = rv_timer_start(self, POLL_MS, 1, poll_tick, NULL);
    rv_timer_start(self, 1, 0, poll_tick, NULL);
}

/* RepriseOS 0.5.5 shares a pool of eight raw sites between all extensions.
 * Better Keyboard alone holds five, so the six hooks the screen first used
 * could not all bind and the module fell back to Classic Radio. Bind the two
 * that remain, while the host drives FM mode On: the property getter
 * is required, availability is an extra guard for early provider calls. When
 * even the getter cannot bind, open_radio falls back to Classic Radio. */
static int bind_radio_hooks(void)
{
    int result;

    if (hooks_bound & 1)
        return 1;
    result = rv_hook_bind(self, &hooks[0]);
    if (result != RV_OK && result != RV_ALREADY_BOUND)
        return 0;
    hooks_bound = 1;
    result = rv_hook_bind(self, &hooks[1]);
    if (result == RV_OK || result == RV_ALREADY_BOUND)
        hooks_bound |= 2;
    return 1;
}

static void unbind_radio_hooks(void)
{
    if (hooks_bound & 2)
        rv_hook_unbind(self, &hooks[1]);
    if (hooks_bound & 1)
        rv_hook_unbind(self, &hooks[0]);
    hooks_bound = 0;
    restore_provider();
}

/* Ask the host to open its FM player: fm-open writes the FM request, the
 * front end stops the guest, runs Iridium's OSOS-replica Radio screen and
 * restarts the guest when it exits. Fills the error strings and returns 0 on
 * failure. */
static int open_fm_player(void)
{
    char reply[512], detail[96];
    int result;

    reply[0] = 0;
    error_detail[0] = 0;
    result = radio_call(RADIO_OP_FM_OPEN, NULL, reply, sizeof reply);
    if (result == RADIO_ANSWERED && !radio_error_detail(reply, detail, sizeof detail))
        return 1;
    if (result == RADIO_ANSWERED) {
        radio_copy(error_detail, sizeof error_detail, detail);
    } else {
        const char *why = radio_status_text(result);
        if (why)
            radio_copy(error_detail, sizeof error_detail, why);
    }
    radio_copy(error_message, sizeof error_message, T(fm_error));
    return 0;
}

/* The Alt mode confirmation dialog: Cancel keeps the guest; Start Radio asks
 * the host for the Iridium FM player (the guest then stops). */
static int alt_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button == 0)
        return 1;
    if (open_fm_player())
        return 1;
    rv_ui_push(self, "fm-error", NULL);
    return 0;
}

static void open_radio(const struct rv_context *ctx)
{
    (void)ctx;
    refresh_state();
    if (!y2_radio_active(&state))
        goto failed;
    /* FM mode Alt: the Iridium FM player runs with the guest stopped, so ask
     * first and let the host stop the guest and open the player. */
    if (mode_is("alt")) {
        rv_ui_push(self, "fm-alt-confirm", NULL);
        return;
    }
    /* FM mode On: Apple's own Radio screen with the host driving its tuner
     * through the hooked provider. */
    {
        void *controller = create_native_radio();
        if (controller && bind_radio_hooks()) {
            start_host_radio();
            host_started = 1;
            native_controller = controller;
            rv_controller_push(ctx->controller, controller);
            native_opened = 1;
            return;
        }
    }
failed:
    if (!open_fm_player()) {
        if (!error_message[0])
            radio_copy(error_message, sizeof error_message, T(fm_error));
        rv_ui_push(self, "fm-error", NULL);
    }
}

static const char *error_text(const struct rv_context *ctx)
{
    (void)ctx;
    return error_message;
}

static const char *error_more(const struct rv_context *ctx)
{
    (void)ctx;
    return error_detail;
}

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    /* Apple's Radio pane shows the tuned frequency under the picture, for
     * example "98.5"; with no valid frequency the line stays blank. Alt mode
     * shows no frequency because the tuner runs only once the guest stops.
     * Read the host state here so the pane is current the moment the Main Menu
     * draws, for example right after the Radio screen closes. */
    if (!self || !host_here())
        return "";
    refresh_state_with(0);
    if (!y2_radio_pane_caption(&state, freq_plain, pane_buf, sizeof pane_buf))
        return "";
    return pane_buf;
}

static const rv_text_id ok_only[] = {RV_TEXT(ok)};
static const rv_text_id alt_buttons[] = {RV_TEXT_STOCK(cancel), RV_TEXT(fm_start)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("fm-error", RV_TEXT(radio), 0, 0, ok_only, NULL,
                     .dialog.message_text = error_text,
                     .dialog.detail_text = error_more),
    RV_SCREEN_DIALOG("fm-alt-confirm", RV_TEXT(radio), RV_TEXT(fm_confirm), RV_TEXT(fm_detail),
                     alt_buttons, alt_chosen, .dialog.initial = 1),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_MAIN, RV_MAIN_RADIO, RV_ROW_ACTION(RV_TEXT(radio), open_radio),
                  .shown_by = KEY_SHOW_ROW,
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("radio-pane")),
                  .extra = RV_PANE_EXTRA(.badge = RV_BITMAP("radio-badge"))),
};

static const struct rv_setting settings[] = {
    RV_SETTING_BOOL(KEY_SHOW_RADIO, 0, 0),
    RV_SETTING_BOOL(KEY_SHOW_ROW, 0, 0),
};

static void changed(uint16_t key)
{
    if (key == RV_SETTING_KEY_ALL) {
        if (rv_setting_get_int(self, KEY_SHOW_RADIO))
            rv_setting_set_int(self, KEY_SHOW_RADIO, 0);
        if (rv_setting_get_int(self, KEY_SHOW_ROW))
            rv_setting_set_int(self, KEY_SHOW_ROW, 0);
        active = 0;
        row_shown = 0;
        start_poll();
    }
}

static void extension_unload(void)
{
    if ((host_started || native_opened) && host_here())
        stop_host_radio();
    host_started = 0;
    unbind_radio_hooks();
    native_opened = 0;
    native_controller = NULL;
    poll = NULL;
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SETTINGS(settings),
    .unload = extension_unload,
    .setting_changed = changed,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

/* A real iPod Classic gets no Radio row and no indicator from this extension:
 * the radio it has is not the Y2's. No hooks are bound without the host. */
static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off,
    RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    active = 0;
    row_shown = 0;
    hooks_bound = 0;
    native_opened = 0;
    host_started = 0;
    native_controller = NULL;
    menu_controller = NULL;
    standby_pending = 0;
    stock_row_synced = 0;
    poll = NULL;
    rds_ps[0] = rds_rt[0] = 0;
    swapped_model = 0;
    swapped_provider = 0;
    if (!host_init(handle))
        return &extension_off;
    start_poll();
    return &extension;
}
