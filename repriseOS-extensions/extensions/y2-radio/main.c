/* SPDX-License-Identifier: GPL-3.0-only */

/* Y2 Radio: the Radio row and Now Playing indicator for the Y2 FM tuner in
 * Alt mode, opening Apple's own OSOS 2.0.5 Radio screen and driving the Y2
 * tuner from its model instead of the 30-pin Radio Remote.
 *
 * The stock Radio screen (Radio_Screen 0x0dad0abe / Radio_Screen_Default
 * 0x0dad0abf) runs on TRadioCntlr. Its property getter is the vtable slot at
 * 0x089899f8 (expected 0x08110924); its tuner provider is the object at
 * TRadioCntlr+0x88, whose vtable (0x089afd68) supplies availability, power,
 * tune and seek at +0x20, +0x24, +0x40, +0x4c and +0x50. While the host reports
 * Alt mode with a plug in the 3.5 mm jack, these hooks answer from
 * podium-radio-ctl through the runner's FM operations 46, 51, 52, 53, 56 and
 * 57. When the native screen cannot be created, the extension falls back to
 * the existing Iridium Classic Radio player (`fm-open`). Mode On keeps the
 * emulated Apple Radio Remote path untouched: the hooks pass through unless
 * the state is Alt. */

#include "fm_state.h"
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
enum { KEY_SHOW_RADIO = 1 };

/* Host FM operations in s5l8702.c / podium-radio-ctl. */
enum {
    FM_OP_STATE = 46,
    FM_OP_POWER = 51,
    FM_OP_TUNE = 52,
    FM_OP_SEEK = 53,
    FM_OP_AUDIO = 56,
    FM_OP_RDS = 57,
};

/* OSOS 2.0.5 native Radio screen and controller. */
#define RADIO_SCREEN 0x0dad0abeu
#define RADIO_LAYOUT 0x0dad0abfu
#define OSOS_UI_GET_CONTROLLER_REGISTRY 0x081d5950u
#define OSOS_UI_CREATE_SCREEN_CONTROLLER 0x081d59e0u
#define OSOS_SCREEN_CONTROLLER_CREATE_NAMED 0x0812a0d8u
#define PROPERTY_STRING 0x53747220u

static rv_extension_handle self;
static struct rv_timer *poll;
static int active;
static int native_opened;
static struct y2_radio_state state;
static char freq_mhz[16];
static char freq_plain[16];
static char station_text[192];
static char error_message[48];
static char error_detail[96];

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

static void refresh_state(void)
{
    char reply[384], rds[512], detail[64];

    state.available = state.jack = state.powered = 0;
    state.khz = 0;
    state.signal = 0;
    state.stereo = 0;
    state.mode[0] = 0;
    station_text[0] = 0;
    if (!self || !host_here())
        return;
    if (radio_call(RADIO_OP_FM_STATE, NULL, reply, sizeof reply) != RADIO_ANSWERED)
        return;
    if (radio_error_detail(reply, detail, sizeof detail))
        return;
    y2_radio_parse(reply, &state);
    if (y2_radio_active(&state)) {
        if (host_call(FM_OP_RDS, NULL, rds, sizeof rds)) {
            char psn[96], rt[160];
            if (y2_radio_line_field(rds, "rt", rt, sizeof rt) && rt[0])
                radio_copy(station_text, sizeof station_text, rt);
            else if (y2_radio_line_field(rds, "psn", psn, sizeof psn) && psn[0])
                radio_copy(station_text, sizeof station_text, psn);
        }
    }
    update_strings();
}

static int host_audio(int on)
{
    char reply[64];

    return host_call(FM_OP_AUDIO, on ? "on" : "off", reply, sizeof reply);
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
    host_audio(1);
    state.powered = 1;
}

static void stop_host_radio(void)
{
    char reply[64];

    host_call(FM_OP_AUDIO, "off", reply, sizeof reply);
    host_call(FM_OP_POWER, "off", reply, sizeof reply);
    state.powered = 0;
}

/* Create Apple's Radio screen controller. The screen class is registered by
 * OSOS itself; the named factory is a fallback for builds whose registry
 * lookup needs the RadioApp name explicitly. */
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

/* Raw hook 0: TRadioCntlr property getter. */
static uint32_t radio_property(uint32_t model, uint32_t type, uint32_t property,
                               uint32_t out, const void *next)
{
    (void)model;
    if (host_here() && y2_radio_active(&state) && out &&
        type == PROPERTY_STRING) {
        const char *value = NULL;

        if (property == 0x6280) /* frequency text, e.g. 106.5 MHz */
            value = freq_mhz;
        else if (property == 0x6281) /* frequency without the unit */
            value = freq_plain;
        else if (property == 0x6282 || property == 0x6283 ||
                 property == 0x628b) /* RDS / station text */
            value = station_text[0] ? station_text : freq_mhz;
        if (value) {
            *(const char **)(uintptr_t)out = value;
            return 1;
        }
    }
    return rv_hook_next(next, model, type, property, out, 0, 0);
}

/* Raw hook 1: tuner provider availability (+0x20). */
static uint32_t radio_tuner_available(uint32_t provider, const void *next)
{
    if (host_here() && y2_radio_active(&state))
        return 1;
    return rv_hook_next(next, provider, 0, 0, 0, 0, 0);
}

/* Raw hook 2: tuner power (+0x24). */
static uint32_t radio_tuner_power(uint32_t provider, uint32_t on,
                                  const void *next)
{
    if (!host_here() || !y2_radio_active(&state)) {
        (void)provider;
        return rv_hook_next(next, provider, on, 0, 0, 0, 0);
    }
    if (on) {
        state.khz = current_khz();
        update_strings();
        host_power(1, state.khz);
        host_audio(1);
        state.powered = 1;
    } else {
        stop_host_radio();
    }
    return 0;
}

/* Raw hook 3: set frequency (+0x40), in kHz. */
static uint32_t radio_tuner_tune(uint32_t provider, uint32_t khz,
                                 const void *next)
{
    char reply[96], req[16];

    if (!host_here() || !y2_radio_active(&state) || khz < 87500 || khz > 108000)
        return rv_hook_next(next, provider, khz, 0, 0, 0, 0);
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

static uint32_t radio_seek(uint32_t provider, const void *next,
                           const char *direction)
{
    char reply[128];

    if (!host_here() || !y2_radio_active(&state))
        return rv_hook_next(next, provider, 0, 0, 0, 0, 0);
    if (host_call(FM_OP_SEEK, direction, reply, sizeof reply)) {
        int got;
        if (y2_radio_line_int(reply, "khz", &got) &&
            got >= 87500 && got <= 108000) {
            state.khz = got;
            update_strings();
        }
    }
    return 1;
}

/* Raw hook 4: seek up (+0x4c). */
static uint32_t radio_tuner_seek_up(uint32_t provider, const void *next)
{
    return radio_seek(provider, next, "up");
}

/* Raw hook 5: seek down (+0x50). */
static uint32_t radio_tuner_seek_down(uint32_t provider, const void *next)
{
    return radio_seek(provider, next, "down");
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_RAW_SITE(0), radio_property),
    RV_HOOK_FILTER(RV_RAW_SITE(1), radio_tuner_available),
    RV_HOOK_FILTER(RV_RAW_SITE(2), radio_tuner_power),
    RV_HOOK_FILTER(RV_RAW_SITE(3), radio_tuner_tune),
    RV_HOOK_FILTER(RV_RAW_SITE(4), radio_tuner_seek_up),
    RV_HOOK_FILTER(RV_RAW_SITE(5), radio_tuner_seek_down),
};

static void set_active(int now)
{
    if (!self)
        return;
    if (now == active && rv_setting_get_int(self, KEY_SHOW_RADIO) == active)
        return;
    active = now;
    if (rv_setting_get_int(self, KEY_SHOW_RADIO) != active)
        rv_setting_set_int(self, KEY_SHOW_RADIO, active);
    rv_ui_refresh(self, NULL);
}

static void poll_tick(void *arg)
{
    (void)arg;
    if (!self || !host_here())
        return;
    refresh_state();
    set_active(y2_radio_active(&state));
}

static void start_poll(void)
{
    if (poll || !self || !host_here())
        return;
    poll = rv_timer_start(self, POLL_MS, 1, poll_tick, NULL);
    rv_timer_start(self, 1, 0, poll_tick, NULL);
}

/* RepriseOS 0.5.5 shares a pool of eight raw sites between all extensions.
 * Better Keyboard alone holds five, so a descriptor that bound these six
 * hooks at load made the whole module fail to load (and with it the Radio
 * row). Bind them only while the native Radio screen is open; when the pool
 * is full, open_radio falls back to Classic Radio. */
static int hooks_bound;

static int bind_radio_hooks(void)
{
    unsigned i;

    if (hooks_bound)
        return 1;
    for (i = 0; i < sizeof hooks / sizeof hooks[0]; i++) {
        int result = rv_hook_bind(self, &hooks[i]);

        if (result != RV_OK && result != RV_ALREADY_BOUND) {
            while (i > 0)
                rv_hook_unbind(self, &hooks[--i]);
            return 0;
        }
    }
    hooks_bound = 1;
    return 1;
}

static void unbind_radio_hooks(void)
{
    unsigned i;

    if (!hooks_bound)
        return;
    for (i = 0; i < sizeof hooks / sizeof hooks[0]; i++)
        rv_hook_unbind(self, &hooks[i]);
    hooks_bound = 0;
}

static int indicator_available(const struct rv_context *ctx)
{
    (void)ctx;
    start_poll();
    return active;
}

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return T(pane_caption);
}

static void open_radio(const struct rv_context *ctx)
{
    char reply[512], detail[96];
    int result;

    (void)ctx;
    refresh_state();
    if (y2_radio_active(&state)) {
        void *controller = create_native_radio();
        if (controller && bind_radio_hooks()) {
            start_host_radio();
            rv_controller_push(ctx->controller, controller);
            native_opened = 1;
            return;
        }
    }
    /* The native screen is not available here: fall back to Iridium's
     * Classic Radio player, as the original FM Radio extension did. */
    reply[0] = 0;
    result = radio_call(RADIO_OP_FM_OPEN, NULL, reply, sizeof reply);
    if (result == RADIO_ANSWERED && !radio_error_detail(reply, detail, sizeof detail))
        return;
    radio_copy(error_message, sizeof error_message, T(fm_error));
    error_detail[0] = 0;
    if (result == RADIO_ANSWERED) {
        radio_copy(error_detail, sizeof error_detail, detail);
    } else {
        const char *why = radio_status_text(result);
        if (why)
            radio_copy(error_detail, sizeof error_detail, why);
    }
    rv_ui_push(self, "fm-error", NULL);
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

static const rv_text_id ok_only[] = {RV_TEXT(ok)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("fm-error", RV_TEXT(radio), 0, 0, ok_only, NULL,
                     .dialog.message_text = error_text,
                     .dialog.detail_text = error_more),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_MAIN, RV_MAIN_RADIO, RV_ROW_ACTION(RV_TEXT(radio), open_radio),
                  .shown_by = KEY_SHOW_RADIO,
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-radio"))),
};

static const struct rv_indicator indicators[] = {
    {.text = NULL, .icon = RV_BITMAP("indicator-radio"), .available = indicator_available},
};

static const struct rv_setting settings[] = {
    RV_SETTING_BOOL(KEY_SHOW_RADIO, 0, 0),
};

static void changed(uint16_t key)
{
    if (key == RV_SETTING_KEY_ALL) {
        if (rv_setting_get_int(self, KEY_SHOW_RADIO))
            rv_setting_set_int(self, KEY_SHOW_RADIO, 0);
        start_poll();
    }
}

static void extension_unload(void)
{
    if (native_opened || state.powered) {
        if (host_here() && y2_radio_active(&state))
            stop_host_radio();
    }
    unbind_radio_hooks();
    native_opened = 0;
    poll = NULL;
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SETTINGS(settings),
    .unload = extension_unload,
    .setting_changed = changed,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
    RV_INDICATORS(indicators),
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
    hooks_bound = 0;
    native_opened = 0;
    poll = NULL;
    return host_init(handle) ? &extension : &extension_off;
}
