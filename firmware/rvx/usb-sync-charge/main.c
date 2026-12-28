/* SPDX-License-Identifier: GPL-3.0-only */

/* USB Sync or Charge, and the iPod's own disk-mode pages.

 * Two things live here, both driven by bridge operation 49
 * (podium-radio-ctl usb-cable-state):

 * 1. The Charge/Sync prompt. When a computer connects in Alternative USB mode
 *    the host asks inside the running guest with the same option-bar dialog
 *    Iridium shows at the selector. A one-second timer asks Linux whether a
 *    prompt is waiting (operations 49 and 50). The dialog uses the stock OSOS
 *    dialog template, so its buttons, glyphs and sliding highlight are the
 *    firmware's own. Charge (the first button, as on the host screen) tells
 *    the host to keep the guest running on a charger. Sync tells it to lend
 *    the disk to the computer. Closing the dialog with Menu answers Charge: a
 *    stray press never exports the disk.

 * 2. The disk-mode pages. Once Linux lends the card to the computer while the
 *    guest stays on screen (Alternative mode, RepriseOS guest), operation 49
 *    reports the phase (connected, syncing or ejecting) and a progress value.
 *    The canvas "usb-disk" draws the iPod classic's own pages on the stock
 *    background, under the stock title bar ("iPod" and the battery): the
 *    orange disc with the plug and "Connected / Eject before disconnecting.",
 *    the turning sync arrows with "Synchronizing / Do not disconnect.", and
 *    the disconnect plug with "OK to Disconnect" and the stock bottom bar
 *    filled to the host battery level. The artwork is the stock OSOS 2.0.5
 *    bitmaps (assets/disk-*.bin, from assets/make_assets.py) drawn as BMaps; the
 *    empty bar follows the look (black on Light, grey on Dark). Positions
 *    match the host notice in firmware/poc/iridium-sky.h (ir_sky_disk,
 *    ir_sky_working) and the stock frames in docs/evidence/2026-12-15-sync-charged/.
 *    No key leaves the page while the computer owns the disk; it closes when
 *    the phase returns to idle (cable out or the guest stops). */

#include "host.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_ui.h"
#include <stddef.h>

#define POLL_MS 1000
#define ARROW_MS 120
#define ARROW_FRAMES 9

enum phase { PHASE_IDLE, PHASE_CONNECTED, PHASE_SYNCING, PHASE_EJECTING };

/* Canvas coordinates (the 20 px stock title bar sits above y = 0). Measured
 * on the stock 320x240 disk-mode frames: the disc bitmap is centred at screen
 * (160, 100) -> canvas (104, 24); the heading baseline is screen y 187 ->
 * canvas 167 and the detail baseline screen y 206 -> canvas 186; the bottom
 * bar sits at screen (60, 207) -> canvas (60, 187), 200 by 12. */
#define DISC_X 104
#define DISC_Y 24
#define ICON_X 104
#define ICON_Y 24
#define ARROW_X 122
#define ARROW_Y 42
#define ARROW_ROWS 76
#define HEAD_BASE 167
#define HEAD_ASCENT 14
#define DETAIL_BASE 186
#define DETAIL_ASCENT 10
#define BAR_X 60
#define BAR_Y 187
#define BAR_W 200
#define BAR_CAP 8
#define BAR_FULL_CAP 7
#define ARROW_FRAME_BYTES 3676 /* 28-byte BMap header + 76 x 48 mask4 rows */
#define BMAP_MIN 28

static rv_extension_handle self;
static struct rv_timer *poll;
static struct rv_timer *anim;
static int dialog_open;     /* our Charge/Sync dialog is up */
static int asked;           /* this ask was already shown (or answered) */
static int answered;        /* chosen() sent the answer; closed() must not */
static int answer_on_close; /* Menu without a choice answers Charge */
static int disk_open;       /* our disk-mode canvas is up */
static uintptr_t disk_token; /* identifies the push whose opened() ran */
static enum phase phase;
static int progress;        /* 0..100, reported with the phase */
static int battery;         /* -1 unknown, else 0..100, for the bottom bar */
static uint32_t arrows;     /* turning-arrow frame while synchronizing */
static int assets_loaded;
static void *asset_disc;
static void *asset_connected;
static void *asset_disconnect;
static void *asset_arrows;
static void *bar_empty[2][3]; /* [0] Light, [1] Dark: left cap, fill, right cap */
static void *bar_full[3];

static const rv_text_id cable_buttons_sync[] = {RV_TEXT(charge), RV_TEXT(sync)};
static const rv_text_id cable_buttons_mtp[] = {RV_TEXT(charge), RV_TEXT(connect)};

#define T(key) rv_text(self, RV_TEXT(key))

/* True when `a` and `b` are the same word. */
static int same(const char *a, const char *b)
{
    while (a && b && *a && *b) {
        if (*a++ != *b++)
            return 0;
    }
    return a && b && *a == *b;
}

/* True when reply has a line "name<TAB>value". */
static int state_is(const char *reply, const char *name, const char *value)
{
    char field[32];
    uint32_t n = radio_line_count(reply);

    for (uint32_t i = 0; i < n; i++) {
        const char *line = radio_line(reply, i);

        if (line && radio_field(line, 0, field, sizeof field) && same(field, name) &&
            radio_field(line, 1, field, sizeof field) && same(field, value))
            return 1;
    }
    return 0;
}

/* The decimal value of line "name<TAB>value", or `none` when it is absent or
 * not a small number. */
static int state_int(const char *reply, const char *name, int none)
{
    char field[32], value[16];
    uint32_t n = radio_line_count(reply);

    for (uint32_t i = 0; i < n; i++) {
        const char *line = radio_line(reply, i);
        int at = 0, sign = 1, v = 0;

        if (!line || !radio_field(line, 0, field, sizeof field) || !same(field, name))
            continue;
        if (!radio_field(line, 1, value, sizeof value))
            return none;
        if (value[0] == '-') {
            sign = -1;
            at = 1;
        }
        if (value[at] < '0' || value[at] > '9')
            return none;
        for (; value[at] >= '0' && value[at] <= '9'; at++) {
            v = v * 10 + (value[at] - '0');
            if (v > 100000)
                return none;
        }
        if (value[at])
            return none;
        return sign * v;
    }
    return none;
}

static void send_answer(const char *choice)
{
    char reply[32] = "";

    radio_call(RADIO_OP_USB_CABLE_ANSWER, choice, reply, sizeof reply);
}

static int cable_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    answered = 1;
    send_answer(button ? "sync" : "charge");
    return 1;
}

static void cable_closed(const struct rv_context *ctx)
{
    (void)ctx;
    dialog_open = 0;
    if (!answered && answer_on_close)
        send_answer("charge");
    answered = 0;
    answer_on_close = 1;
}

/* ---- The disk-mode canvas ------------------------------------------------- */

static void *load_asset(const char *name, uint32_t minimum)
{
    uint32_t bytes = 0;
    void *p = rv_asset_load(self, name, &bytes);

    if (!p || bytes < minimum) {
        if (p)
            rv_free(self, p);
        return NULL;
    }
    return p;
}

static void disk_assets_load(void)
{
    if (assets_loaded)
        return;
    assets_loaded = 1;
    asset_disc = load_asset("disk-disc", BMAP_MIN);
    asset_connected = load_asset("disk-connected", BMAP_MIN);
    asset_disconnect = load_asset("disk-disconnect", BMAP_MIN);
    asset_arrows = load_asset("disk-arrows", (uint32_t)ARROW_FRAMES * ARROW_FRAME_BYTES);
    bar_empty[0][0] = load_asset("disk-bar-empty-left", BMAP_MIN);
    bar_empty[0][1] = load_asset("disk-bar-empty-fill", BMAP_MIN);
    bar_empty[0][2] = load_asset("disk-bar-empty-right", BMAP_MIN);
    bar_empty[1][0] = load_asset("disk-bar-empty-left-dark", BMAP_MIN);
    bar_empty[1][1] = load_asset("disk-bar-empty-fill-dark", BMAP_MIN);
    bar_empty[1][2] = load_asset("disk-bar-empty-right-dark", BMAP_MIN);
    bar_full[0] = load_asset("disk-bar-full-left", BMAP_MIN);
    bar_full[1] = load_asset("disk-bar-full-fill", BMAP_MIN);
    bar_full[2] = load_asset("disk-bar-full-right", BMAP_MIN);
}

static void disk_assets_free(void)
{
    rv_free(self, asset_disc);
    asset_disc = NULL;
    rv_free(self, asset_connected);
    asset_connected = NULL;
    rv_free(self, asset_disconnect);
    asset_disconnect = NULL;
    rv_free(self, asset_arrows);
    asset_arrows = NULL;
    for (int look = 0; look < 2; look++)
        for (int part = 0; part < 3; part++) {
            rv_free(self, bar_empty[look][part]);
            bar_empty[look][part] = NULL;
        }
    for (int part = 0; part < 3; part++) {
        rv_free(self, bar_full[part]);
        bar_full[part] = NULL;
    }
    assets_loaded = 0;
}

/* One line of text centred across the canvas; `baseline` is the text baseline
 * in canvas coordinates and `ascent` the font's, measured on the stock frames. */
static void draw_centred(int width, int baseline, int ascent, uint8_t font, rv_color ink,
                         const char *text)
{
    if (!text || !text[0])
        return;
    int w = rv_gfx_measure(font, text);
    rv_gfx_text((width - w) >> 1, baseline - ascent, font, ink, text);
}

static void draw_piece(int x, int y, void *bmap)
{
    if (bmap)
        rv_gfx_bmap(x, y, bmap);
}

static void draw_tile(int x, int y, int width, void *bmap)
{
    if (bmap && width > 0)
        rv_gfx_bmap_tile(x, y, width, bmap);
}

/* The stock three-piece bar at (BAR_X, BAR_Y): the empty groove, and the full
 * bar from the left up to `pct` when it is above zero. */
static void draw_bar(int dark, int pct)
{
    void **e = bar_empty[dark ? 1 : 0];

    draw_piece(BAR_X, BAR_Y, e[0]);
    draw_tile(BAR_X + BAR_CAP, BAR_Y, BAR_W - 2 * BAR_CAP, e[1]);
    draw_piece(BAR_X + BAR_W - BAR_CAP, BAR_Y, e[2]);
    if (pct <= 0)
        return;
    if (pct > 100)
        pct = 100;
    /* BAR_W * pct / 100 in fixed point: 41/4096 is 1/99.9 (no division is
     * linked into this freestanding module). */
    int w = (BAR_W * pct * 41) >> 12;
    if (w < 2 * BAR_FULL_CAP)
        w = 2 * BAR_FULL_CAP;
    draw_piece(BAR_X, BAR_Y, bar_full[0]);
    draw_tile(BAR_X + BAR_FULL_CAP, BAR_Y, w - 2 * BAR_FULL_CAP, bar_full[1]);
    draw_piece(BAR_X + w - BAR_FULL_CAP, BAR_Y, bar_full[2]);
}

/* 1 when the look is dark: the Appearance extension sets the canvas roles to
 * the theme's colours (Classic dark background #181818), and the core keeps
 * the white light palette when it leaves them stock. */
static int dark_look(void)
{
    rv_color bg = rv_gfx_color(RV_COLOR_BACKGROUND);
    unsigned lum = ((bg >> 16) & 0xffu) + ((bg >> 8) & 0xffu) + (bg & 0xffu);

    return lum < 384;
}

static void usb_disk_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    (void)height;

    if (phase == PHASE_IDLE)
        return;
    draw_piece(DISC_X, DISC_Y, asset_disc);
    if (phase == PHASE_SYNCING) {
        if (asset_arrows) {
            unsigned frame_index = arrows < ARROW_FRAMES ? arrows : 0;
            const unsigned char *frame = (const unsigned char *)asset_arrows +
                                         frame_index * ARROW_FRAME_BYTES;
            rv_gfx_bmap_rows(ARROW_X, ARROW_Y, frame, ARROW_ROWS, 0xff000000u);
        }
        draw_centred(width, HEAD_BASE, HEAD_ASCENT, RV_FONT_LARGE, 0xffffffffu, T(synchronizing));
        draw_centred(width, DETAIL_BASE, DETAIL_ASCENT, RV_FONT_TEXT, 0xfff0f0f0u,
                     T(do_not_disconnect));
    } else if (phase == PHASE_CONNECTED) {
        draw_piece(ICON_X, ICON_Y, asset_connected);
        draw_centred(width, HEAD_BASE, HEAD_ASCENT, RV_FONT_LARGE, 0xffffffffu, T(connected));
        draw_centred(width, DETAIL_BASE, DETAIL_ASCENT, RV_FONT_TEXT, 0xfff0f0f0u,
                     T(eject_before_disconnecting));
    } else if (phase == PHASE_EJECTING) {
        draw_piece(ICON_X, ICON_Y, asset_disconnect);
        draw_centred(width, HEAD_BASE, HEAD_ASCENT, RV_FONT_LARGE, 0xffffffffu,
                     T(ok_to_disconnect));
        draw_bar(dark_look(), battery);
    }
}

/* A computer owns the disk: wheel and keys do nothing on this page, and a
 * long Menu press is the system's own way out. */
static int usb_disk_input(const struct rv_context *ctx, const struct rv_input *input)
{
    (void)ctx;
    (void)input;
    return 1;
}

static void arrow_tick(void *arg)
{
    (void)arg;
    if (!disk_open || phase != PHASE_SYNCING)
        return;
    arrows++;
    if (arrows >= ARROW_FRAMES)
        arrows = 0;
    rv_ui_invalidate(self, NULL);
}

static void usb_disk_opened(const struct rv_context *ctx)
{
    disk_token = (uintptr_t)ctx->arg;
    disk_assets_load();
    arrows = 0;
    rv_timer_cancel(self, &anim);
    anim = rv_timer_start(self, ARROW_MS, 1, arrow_tick, NULL);
    rv_ui_invalidate(self, NULL);
}

static void usb_disk_closed(const struct rv_context *ctx)
{
    /* A newer push may already be open (its opened() ran first): keep its
     * assets and its timer. */
    if ((uintptr_t)ctx->arg != disk_token)
        return;
    rv_timer_cancel(self, &anim);
    disk_assets_free();
    disk_token = 0;
}

/* ---- The poll ------------------------------------------------------------- */

static void poll_state(void *arg)
{
    char reply[224] = "";
    int ask, preferred, mtp, done;
    enum phase new_phase = PHASE_IDLE;
    int new_progress, new_battery;

    (void)arg;
    if (!host_here())
        return;
    if (radio_call(RADIO_OP_USB_CABLE_STATE, NULL, reply, sizeof reply) != RADIO_ANSWERED)
        return;
    ask = state_is(reply, "ask", "1");
    mtp = state_is(reply, "pref", "mtp");
    preferred = state_is(reply, "pref", "linux") || mtp;
    done = state_is(reply, "answer", "sync") || state_is(reply, "answer", "charge");
    if (state_is(reply, "phase", "connected"))
        new_phase = PHASE_CONNECTED;
    else if (state_is(reply, "phase", "syncing"))
        new_phase = PHASE_SYNCING;
    else if (state_is(reply, "phase", "ejecting"))
        new_phase = PHASE_EJECTING;
    new_progress = state_int(reply, "progress", 0);
    if (new_progress < 0)
        new_progress = 0;
    if (new_progress > 100)
        new_progress = 100;
    new_battery = state_int(reply, "battery", -1);
    if (new_battery < 0 || new_battery > 100)
        new_battery = -1;

    /* Linux lends the card to the computer: the disk-mode page owns the
     * screen. It replaces a prompt left open if the host moved on by itself. */
    if (new_phase != PHASE_IDLE) {
        if (dialog_open) {
            answer_on_close = 0;
            rv_ui_pop(self);
            dialog_open = 0;
            answered = 0;
            answer_on_close = 1;
        }
        if (!disk_open) {
            phase = new_phase;
            progress = new_progress;
            battery = new_battery;
            arrows = 0;
            disk_token++;
            if (rv_ui_push(self, "usb-disk", (void *)disk_token) == RV_OK) {
                disk_open = 1;
            } else {
                phase = PHASE_IDLE;
            }
        } else if (new_phase != phase || new_progress != progress || new_battery != battery) {
            if (new_phase != phase && new_phase == PHASE_SYNCING)
                arrows = 0;
            phase = new_phase;
            progress = new_progress;
            battery = new_battery;
            rv_ui_invalidate(self, NULL);
        }
        return;
    }

    /* No export: the Charge/Sync prompt, as before. */
    if (disk_open) {
        rv_ui_pop(self);
        disk_open = 0;
        phase = PHASE_IDLE;
    }
    if (!ask || !preferred || done) {
        if (dialog_open) {
            answer_on_close = 0;
            rv_ui_pop(self);        /* the cable left, or the host moved on */
        }
        if (!ask)
            asked = 0;
        return;
    }
    if (dialog_open || asked)
        return;
    if (rv_ui_push(self, mtp ? "usb-connect" : "usb-cable", NULL) == RV_OK) {
        asked = 1;
        dialog_open = 1;
        answered = 0;
        answer_on_close = 1;
        send_answer("shown");       /* hold the host's fallback timer */
    }
}

/* Once the main module has loaded, on the UI task, start looking for a cable
 * prompt and a disk export. The core stops the timers when the extension
 * unloads. */
static void setting_changed(uint16_t key)
{
    if (key != RV_SETTING_KEY_ALL || !host_here() || poll)
        return;
    dialog_open = asked = answered = 0;
    answer_on_close = 1;
    disk_open = 0;
    phase = PHASE_IDLE;
    battery = -1;
    poll = rv_timer_start(self, POLL_MS, 1, poll_state, NULL);
}

static void unload(void)
{
    poll = NULL;
    anim = NULL;
    dialog_open = 0;
    disk_open = 0;
}

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("usb-cable", RV_TEXT(usb), RV_TEXT(question), 0,
                     cable_buttons_sync, cable_chosen, .dialog.initial = 0,
                     .closed = cable_closed),
    RV_SCREEN_DIALOG("usb-connect", RV_TEXT(usb), RV_TEXT(question_connect), 0,
                     cable_buttons_mtp, cable_chosen, .dialog.initial = 0,
                     .closed = cable_closed),
    RV_SCREEN_CANVAS("usb-disk", RV_TEXT(ipod), usb_disk_draw, usb_disk_input,
                     .canvas.background = RV_BACKGROUND_ABOUT,
                     .opened = usb_disk_opened, .closed = usb_disk_closed),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens),
    .unload = unload, .setting_changed = setting_changed,
};

static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off, RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return host_init(handle) ? &extension : &extension_off;
}
