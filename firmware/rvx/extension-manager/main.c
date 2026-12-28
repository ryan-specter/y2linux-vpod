/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras: one place inside RepriseOS for click-wheel games, RepriseOS games,
 * apps and extensions. Linux owns the download and the volume work
 * (/usr/bin/iridium-install through the data call, docs/IRIDIUM-REPRISE-BRIDGE.md);
 * this app lists them, shows their information and progress, and asks Linux to
 * restart the player when an install or removal is staged.
 *
 * The screen is in Extras, after Games. It replaces the old request-file
 * Extras and the separate Game Installer. */

#include "app.h"
#include "apps_list.h"
#include "host.h"
#include "job.h"
#include "online.h"
#include "rv_api.h"
#include "rv_libc.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "working.h"

#define T(key) rv_text(self, RV_TEXT(key))

/* libgcc's 64-bit divide-by-zero helper references raise() in this Linux
 * cross toolchain; the extension never divides by zero, so a local stub
 * satisfies the link without pulling in libc. */
int raise(int sig)
{
    (void)sig;
    return 0;
}
#define MAX_ITEMS 128
#define REPLY_SIZE 8192
#define LEFT 10
#define TOP 10
#define PARAGRAPH_SPACING 3
#define BTN_OK_SIZE 20

/* 20x20 monochrome alpha mask for the Center/OK button prompt glyph.
 * Derived from y1-community/solar app/src/main/assets/y1/btn_ok.png
 * (Apache License 2.0, compatible with GPL-3.0-only). */
static const uint8_t btn_ok_data[BTN_OK_SIZE * BTN_OK_SIZE] = {
    0, 0, 1, 3, 0, 12, 93, 174, 223, 248, 250, 228, 181, 102, 18, 0, 2, 1, 0, 0,
    0, 1, 1, 0, 84, 212, 255, 255, 255, 255, 255, 255, 255, 255, 222, 99, 0, 1, 1, 0,
    1, 2, 0, 144, 255, 255, 253, 252, 254, 255, 255, 254, 253, 253, 255, 255, 150, 1, 2, 1,
    3, 0, 147, 255, 251, 253, 255, 255, 255, 255, 255, 255, 255, 255, 253, 251, 255, 150, 0, 3,
    0, 92, 255, 250, 251, 252, 252, 252, 254, 255, 254, 252, 255, 255, 252, 253, 250, 255, 85, 0,
    16, 223, 254, 253, 255, 255, 255, 255, 255, 255, 255, 255, 255, 253, 255, 255, 253, 254, 221, 14,
    101, 255, 253, 254, 157, 79, 73, 146, 250, 255, 189, 125, 252, 255, 135, 135, 255, 252, 255, 100,
    181, 254, 255, 122, 1, 123, 134, 10, 99, 255, 131, 11, 255, 145, 0, 196, 255, 250, 254, 181,
    225, 255, 249, 19, 118, 255, 255, 152, 0, 250, 145, 37, 185, 3, 175, 255, 252, 254, 255, 226,
    248, 255, 237, 9, 164, 251, 251, 184, 1, 235, 157, 4, 0, 101, 255, 250, 255, 255, 255, 248,
    250, 255, 239, 9, 163, 254, 254, 187, 0, 238, 150, 26, 100, 26, 231, 254, 253, 255, 255, 245,
    226, 255, 253, 32, 82, 255, 255, 114, 11, 254, 142, 34, 255, 43, 65, 255, 254, 253, 255, 221,
    177, 254, 255, 166, 4, 49, 54, 1, 147, 255, 132, 14, 254, 218, 0, 116, 254, 250, 254, 173,
    91, 255, 253, 255, 211, 150, 149, 202, 255, 255, 220, 187, 253, 255, 204, 174, 253, 254, 255, 89,
    11, 213, 254, 251, 255, 255, 255, 255, 253, 255, 255, 255, 255, 254, 255, 255, 253, 254, 213, 11,
    0, 78, 255, 250, 252, 251, 251, 252, 255, 255, 253, 252, 255, 255, 253, 251, 250, 255, 77, 0,
    3, 0, 139, 255, 251, 253, 255, 255, 255, 255, 255, 255, 255, 255, 253, 252, 255, 138, 0, 3,
    1, 2, 0, 140, 255, 255, 253, 252, 254, 255, 254, 254, 252, 253, 255, 255, 139, 0, 2, 1,
    0, 0, 1, 0, 84, 211, 255, 255, 255, 255, 255, 255, 255, 255, 210, 83, 0, 1, 0, 0,
    0, 0, 0, 3, 0, 10, 89, 169, 216, 242, 239, 215, 169, 88, 10, 0, 3, 0, 0, 0,
};

enum { KINDS = 4 };
enum { KIND_CLICKWHEEL, KIND_GAME, KIND_APP, KIND_EXTENSION };
enum { ST_NONE, ST_INSTALLED, ST_UPDATE, ST_STAGED };
enum { CATEGORIES = 5 };

static const char *const kind_names[KINDS] = { "clickwheel", "game", "app", "extension" };

static rv_extension_handle self;

static char list_reply[REPLY_SIZE];
static struct list_item {
    char *id, *name, *version;
    uint32_t bytes;
    uint8_t state;
} items[MAX_ITEMS];
static uint32_t item_count;
static int list_kind;
static char detail_buf[64];

static struct info {
    char name[96], version[32], author[64], description[512], needs[64];
    uint32_t bytes;
    uint8_t state;
} info;
static int info_kind;
static uint8_t info_armed;
static char info_id[48];
static char info_reply[2048];

static char say_title[96], say_text[200];
static void say(const char *title, const char *text);

void extras_say_y2_only(void)
{
    say(T(extras), T(only_y2));
}
/* The host refreshes installed-state.tsv whenever RepriseOS is stopped. Until
 * it has, installed.txt written by the pre-start sync tells this app what is
 * already on the volume, so a first boot never offers an installed item as a
 * fresh install. */
static char installed_ext[64][48];
static uint32_t installed_ext_n;
static char installed_game[64][48];
static uint32_t installed_game_n;
static const rv_text_id ok_only[] = { RV_TEXT(ok) };
static const rv_text_id remove_buttons[] = { RV_TEXT_STOCK(cancel), RV_TEXT(remove) };
static const rv_text_id open_get_more_buttons[] = { RV_TEXT_STOCK(cancel), RV_TEXT(open_get_more_ok) };

static void update_extensions(void);

static int open_get_more_chosen(const struct rv_context *ctx, uint32_t button)
{
    char reply[128];
    char err[120];
    int result;

    (void)ctx;
    if (!host_here()) {
        say(T(extras), T(only_y2));
        return 0;
    }
    if (!button)
        return 1;
    result = radio_call((enum radio_op)JOB_OP_LIST, "__open_iridium_get_more__", reply, sizeof reply);
    if (result != RADIO_ANSWERED) {
        const char *why = radio_status_text(result);
        say(T(extras), why ? why : T(restart_failed));
        return 0;
    }
    if (radio_error_detail(reply, err, sizeof err)) {
        say(T(extras), err);
        return 0;
    }
    return 1;
}

static char *put_text(char *out, const char *end, const char *text)
{
    while (text && *text && out + 1 < end)
        *out++ = *text++;
    *out = 0;
    return out;
}

static char *put_number(char *out, const char *end, uint32_t number)
{
    char digits[12];
    int n = 0;

    if (!number)
        digits[n++] = '0';
    while (number && n < (int)sizeof digits) {
        digits[n++] = (char)('0' + number % 10);
        number /= 10;
    }
    while (n > 0 && out + 1 < end)
        *out++ = digits[--n];
    *out = 0;
    return out;
}

static uint32_t parse_number(const char *text)
{
    uint32_t n = 0;

    while (*text >= '0' && *text <= '9') {
        n = n * 10 + (uint32_t)(*text - '0');
        text++;
    }
    return n;
}

static void put_size(uint32_t bytes, char *out, uint32_t capacity)
{
    char *end = out + capacity;
    char *at;

    if (bytes >= 1024u * 1024u) {
        at = put_number(out, end, bytes / (1024u * 1024u));
        at = put_text(at, end, ".");
        at = put_number(at, end, (bytes / (1024u * 102u)) % 10);
        put_text(at, end, " MB");
    } else if (bytes >= 1024u) {
        at = put_number(out, end, (bytes + 512u) / 1024u);
        put_text(at, end, " KB");
    } else {
        at = put_number(out, end, bytes);
        put_text(at, end, " B");
    }
}

static int starts_with(const char *text, const char *prefix)
{
    while (*prefix)
        if (*text++ != *prefix++)
            return 0;
    return 1;
}

static uint8_t parse_state(const char *state)
{
    if (!state)
        return ST_NONE;
    if (starts_with(state, "installed"))
        return ST_INSTALLED;
    if (starts_with(state, "update"))
        return ST_UPDATE;
    if (starts_with(state, "staged"))
        return ST_STAGED;
    return ST_NONE;
}

static const char *state_text(uint8_t state)
{
    switch (state) {
    case ST_INSTALLED: return T(installed);
    case ST_UPDATE: return T(update_available);
    case ST_STAGED: return T(staged_state);
    default: return "";
    }
}

static void make_request(char *out, uint32_t capacity, int kind, const char *id)
{
    radio_copy(out, capacity, kind_names[kind]);
    radio_add(out, capacity, "\t");
    radio_add(out, capacity, id);
}

/* ---- The list ------------------------------------------------------------- */

static int in_list(char list[64][48], uint32_t count, const char *id)
{
    for (uint32_t i = 0; i < count; i++)
        if (list[i][0] && starts_with(id, list[i]) &&
            (!id[radio_strlen(list[i])] || id[radio_strlen(list[i])] == '-'))
            return 1;
    return 0;
}

static void load_installed_file(void)
{
    static char buf[2048];
    struct rv_file *file = 0;
    uint32_t got = 0;

    installed_ext_n = installed_game_n = 0;
    if (rv_file_open(self, "installed.txt", RV_FILE_READ, &file) != RV_OK)
        return;
    if (rv_file_read(self, file, buf, sizeof buf - 1, &got) != RV_OK)
        got = 0;
    rv_file_close(self, file);
    buf[got] = 0;
    char *line = buf;
    while (*line) {
        char *at = line;
        while (*at && *at != '\n')
            at++;
        if (*at)
            *at++ = 0;
        char *next = at;
        if (starts_with(line, "ext:")) {
            char *id = line + 4;
            uint32_t n = radio_strlen(id);
            if (n > 4 && starts_with(id + n - 4, ".rvx"))
                id[n - 4] = 0;
            if (installed_ext_n < 64)
                radio_copy(installed_ext[installed_ext_n++], 48, id);
        } else if (starts_with(line, "game:")) {
            char *id = line + 5;
            char *tab = id;
            while (*tab && *tab != '\t')
                tab++;
            *tab = 0;
            if (installed_game_n < 64)
                radio_copy(installed_game[installed_game_n++], 48, id);
        }
        line = next;
    }
}

static int known_installed(int kind, const char *id)
{
    if (kind == KIND_EXTENSION)
        return in_list(installed_ext, installed_ext_n, id);
    if (kind == KIND_GAME || kind == KIND_CLICKWHEEL)
        return in_list(installed_game, installed_game_n, id);
    return 0;
}

static void load_list(int kind)
{
    list_kind = kind;
    item_count = 0;
    load_installed_file();
    if (radio_call((enum radio_op)JOB_OP_LIST, kind_names[kind], list_reply,
                   sizeof list_reply) != RADIO_ANSWERED ||
        starts_with(list_reply, "error"))
        return;
    char *line = list_reply;
    while (*line && item_count < MAX_ITEMS) {
        char *fields[6];
        int nf = 0;
        char *at = line;

        while (*at && *at != '\n')
            at++;
        if (*at)
            *at++ = 0;
        char *next = at;
        char *p = line;
        fields[nf++] = p;
        while (*p && nf < 6) {
            if (*p == '\t') {
                *p = 0;
                fields[nf++] = p + 1;
            }
            p++;
        }
        line = next;
        if (nf < 6 || !fields[1][0])
            continue;
        struct list_item *it = &items[item_count++];
        it->id = fields[1];
        it->name = fields[2][0] ? fields[2] : fields[1];
        it->version = fields[3];
        it->bytes = parse_number(fields[4]);
        it->state = parse_state(fields[5]);
        if (it->state == ST_NONE && known_installed(kind, it->id))
            it->state = ST_INSTALLED;
    }
}

static uint32_t category_count(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? CATEGORIES : 0;
}

static const char *category_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    *detail = NULL;
    switch (index) {
    case KIND_CLICKWHEEL: return T(clickwheel_games);
    case KIND_GAME: return T(reprise_games);
    case KIND_APP: return T(apps);
    case KIND_EXTENSION: return T(extensions);
    default: return T(update_extensions);
    }
}

static int category_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (!host_here())
        return 1;
    if (index < (uint32_t)KINDS) {
        list_kind = (int)index;
        rv_ui_push(self, "extras-list", NULL);
    } else if (index == (uint32_t)KINDS) {
        update_extensions();
    }
    return 0;
}

static const char *list_title(const struct rv_context *ctx)
{
    (void)ctx;
    switch (list_kind) {
    case KIND_CLICKWHEEL: return T(clickwheel_games);
    case KIND_GAME: return T(reprise_games);
    case KIND_APP: return T(apps);
    default: return T(extensions);
    }
}

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? item_count : 0;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    if (!host_here() || index >= item_count)
        return "";
    const struct list_item *it = &items[index];
    char *end = detail_buf + sizeof detail_buf;
    char *at = put_text(detail_buf, end, it->version);
    const char *state = state_text(it->state);

    if (state[0]) {
        at = put_text(at, end, " ");
        put_text(at, end, state);
    }
    *detail = detail_buf[0] ? detail_buf : NULL;
    return it->name;
}

static void list_opened(const struct rv_context *ctx)
{
    (void)ctx;
    if (!host_here()) {
        rv_ui_refresh(self, "extras-list");
        return;
    }
    load_list(list_kind);
    rv_ui_refresh(self, "extras-list");
}

static void load_info(int kind, int index)
{
    info_kind = kind;
    info.name[0] = info.version[0] = info.author[0] = info.description[0] =
        info.needs[0] = info_id[0] = 0;
    info.bytes = 0;
    info.state = ST_NONE;
    if (index < 0 || (uint32_t)index >= item_count)
        return;
    radio_copy(info_id, sizeof info_id, items[index].id);
    char request[96];
    make_request(request, sizeof request, kind, info_id);
    if (radio_call((enum radio_op)JOB_OP_INFO, request, info_reply, sizeof info_reply) !=
            RADIO_ANSWERED || starts_with(info_reply, "error"))
        return;
    char *line = info_reply;
    while (*line) {
        char *at = line;
        while (*at && *at != '\n')
            at++;
        if (*at)
            *at++ = 0;
        char *next = at;
        char *tab = line;
        while (*tab && *tab != '\t')
            tab++;
        if (*tab) {
            *tab++ = 0;
            if (starts_with(line, "name"))
                radio_copy(info.name, sizeof info.name, tab);
            else if (starts_with(line, "version"))
                radio_copy(info.version, sizeof info.version, tab);
            else if (starts_with(line, "author"))
                radio_copy(info.author, sizeof info.author, tab);
            else if (starts_with(line, "description"))
                radio_copy(info.description, sizeof info.description, tab);
            else if (starts_with(line, "size"))
                info.bytes = parse_number(tab);
            else if (starts_with(line, "needs"))
                radio_copy(info.needs, sizeof info.needs, tab);
            else if (starts_with(line, "state"))
                info.state = parse_state(tab);
        }
        line = next;
    }
    if (!info.name[0])
        radio_copy(info.name, sizeof info.name, items[index].name);
    if (!info.version[0])
        radio_copy(info.version, sizeof info.version, items[index].version);
}

static int list_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index >= item_count)
        return 0;
    load_info(list_kind, (int)index);
    if (info.state == ST_NONE && known_installed(list_kind, info_id))
        info.state = ST_INSTALLED;
    if (!info.name[0]) {
        radio_copy(say_title, sizeof say_title, T(info));
        radio_copy(say_text, sizeof say_text, T(list_error));
        rv_ui_push(self, "extras-say", NULL);
        return 0;
    }
    rv_ui_push(self, "extras-info", NULL);
    return 0;
}

/* ---- Information and actions --------------------------------------------- */

static const char *said_title(const struct rv_context *ctx) { (void)ctx; return say_title; }
static const char *said_text(const struct rv_context *ctx) { (void)ctx; return say_text; }

static void say(const char *title, const char *text)
{
    radio_copy(say_title, sizeof say_title, title);
    radio_copy(say_text, sizeof say_text, text);
    rv_ui_push(self, "extras-say", NULL);
}

static const char *info_title(const struct rv_context *ctx)
{
    (void)ctx;
    return info.name[0] ? info.name : T(info);
}

static const char *action_label(void)
{
    if (info.state == ST_INSTALLED)
        return T(remove);
    if (info.state == ST_UPDATE)
        return T(update);
    if (info.state == ST_STAGED)
        return T(finish_action);
    return T(install);
}

/* A restart is what puts a staged install or removal in place. Linux stops
 * the guest, applies it and starts the guest again. */
static void restart_after(void)
{
    char reply[128];
    char err[120];
    int result = radio_call((enum radio_op)JOB_OP_RESTART, NULL, reply, sizeof reply);

    if (result != RADIO_ANSWERED) {
        const char *why = radio_status_text(result);
        say(info.name, why ? why : T(restart_failed));
        return;
    }
    if (radio_error_detail(reply, err, sizeof err)) {
        say(info.name, err);
        return;
    }
    say(T(restarting), T(restarting_detail));
}

static void staged_done(int ok, char *text)
{
    char name[96];
    radio_copy(name, sizeof name, info.name[0] ? info.name : T(info));
    working_close();
    if (!ok) {
        say(name, text);
        return;
    }
    restart_after();
}

static void remove_done(int ok, char *text)
{
    char name[96];
    radio_copy(name, sizeof name, info.name[0] ? info.name : T(info));
    working_close();
    if (!ok) {
        say(name, text);
        return;
    }
    restart_after();
}

static void start_remove(void)
{
    char request[96];
    make_request(request, sizeof request, info_kind, info_id);
    working_start(self, "extras-working", info.name, T(removing), JOB_OP_REMOVE,
                  request, remove_done);
}

static int remove_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (!button)
        return 1;
    start_remove();
    return 0;
}

static void update_done(int ok, char *text)
{
    working_close();
    if (!ok) {
        say(T(update_extensions), text);
        return;
    }
    radio_copy(info.name, sizeof info.name, T(update_extensions));
    restart_after();
}

/* Get the newest versions of every installed RepriseOS/vPod extension and
 * our Rockbox add-ons, then restart into the applying page. */
static void update_extensions(void)
{
    working_start(self, "extras-working", T(update_extensions), T(updating_extensions),
                  JOB_OP_UPDATE, NULL, update_done);
}

static void do_action(void)
{
    char request[96];

    if (info.state == ST_INSTALLED) {
        rv_ui_push(self, "extras-remove", NULL);
        return;
    }
    make_request(request, sizeof request, info_kind, info_id);
    working_start(self, "extras-working", info.name, T(preparing), JOB_OP_INSTALL,
                  request, staged_done);
}

static int same_text(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void info_opened(const struct rv_context *ctx)
{
    (void)ctx;
    info_armed = 0;
}

/* Right-aligned 1.5 px rounded pill matching RepriseOS extension-info. */
static int state_pill(int width, int y, uint8_t state, int *left)
{
    rv_color c;
    const char *name;

    *left = width - LEFT;
    if (state == ST_INSTALLED) {
        c = 0xff2e8b57u;
        name = T(installed);
    } else if (state == ST_UPDATE) {
        c = 0xffde894eu;
        name = T(update_available);
    } else if (state == ST_STAGED) {
        c = 0xff0084dcu;
        name = T(staged_state);
    } else {
        return y;
    }
    int16_t w = (int16_t)(rv_gfx_measure(RV_FONT_TEXT, name) + 12);
    int16_t h = (int16_t)(rv_gfx_line_height(RV_FONT_TEXT) - 1);
    int16_t x = (int16_t)(width - LEFT - w);
    int16_t top = (int16_t)(y - 1);
    struct rv_rect r = { x, top, w, h };

    rv_gfx_fill(&r, (c & 0x00ffffffu) | 0x8b000000u);
    r.y = (int16_t)(top + 1);
    r.height = (int16_t)(h - 2);
    rv_gfx_fill(&r, c);
    r = (struct rv_rect){ (int16_t)(x + 1), top, (int16_t)(w - 2), h };
    rv_gfx_fill(&r, c);
    rv_gfx_text(x + 6, y, RV_FONT_TEXT, 0xffffffffu, name);
    *left = x - 6;
    return top + h;
}

/* Draw the 20x20 Center/OK button mask tinted to `ink`, batching horizontal
 * runs of equal alpha so it takes far fewer fill calls. */
static void draw_ok_glyph(int x, int y, rv_color ink)
{
    rv_color rgb = ink & 0x00ffffffu;

    for (int row = 0; row < BTN_OK_SIZE; row++) {
        const uint8_t *src = btn_ok_data + row * BTN_OK_SIZE;
        int col = 0;
        while (col < BTN_OK_SIZE) {
            uint8_t a = src[col];
            int start = col++;
            while (col < BTN_OK_SIZE && src[col] == a)
                col++;
            if (a >= 8) {
                struct rv_rect r = { (int16_t)(x + start), (int16_t)(y + row),
                                     (int16_t)(col - start), 1 };
                rv_gfx_fill(&r, rgb | ((rv_color)a << 24));
            }
        }
    }
}

static void info_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    struct rv_rect all = { 0, 0, (int16_t)width, (int16_t)height };
    rv_color bg = rv_gfx_color(RV_COLOR_BACKGROUND);
    rv_color title_ink = rv_gfx_color(RV_COLOR_TEXT);
    rv_color text_ink = rv_gfx_color(RV_COLOR_PARAGRAPH);
    rv_color line_ink = rv_gfx_color(RV_COLOR_SEPARATOR);
    int across = width - 2 * LEFT;
    int step = rv_gfx_line_height(RV_FONT_TEXT) + PARAGRAPH_SPACING;
    int show_needs = info.needs[0] && !same_text(info.needs, "None") &&
                     !same_text(info.needs, T(none_word));
    int meta_rows = 1 + (show_needs ? 1 : 0);
    int top_rows = height - (meta_rows + 1) * RV_GFX_ROW_HEIGHT;
    char header[160], size_buf[24];
    int has_ver = info.version[0] && !same_text(info.version, "-");

    rv_gfx_fill(&all, bg);

    if (has_ver && info.author[0]) {
        char *at = put_text(header, header + sizeof header, T(version_prefix));
        at = put_text(at, header + sizeof header, " ");
        at = put_text(at, header + sizeof header, info.version);
        at = put_text(at, header + sizeof header, " ");
        at = put_text(at, header + sizeof header, T(by_lower));
        at = put_text(at, header + sizeof header, " ");
        put_text(at, header + sizeof header, info.author);
    } else if (has_ver) {
        char *at = put_text(header, header + sizeof header, T(version_prefix));
        at = put_text(at, header + sizeof header, " ");
        put_text(at, header + sizeof header, info.version);
    } else if (info.author[0]) {
        char *at = put_text(header, header + sizeof header, T(by));
        at = put_text(at, header + sizeof header, " ");
        put_text(at, header + sizeof header, info.author);
    } else {
        put_text(header, header + sizeof header, info.name);
    }

    int left = width - LEFT;
    int pill = state_pill(width, TOP, info.state, &left);
    int y = rv_gfx_paragraph(LEFT, TOP, left - LEFT, RV_FONT_TITLE, title_ink, header, 2);
    if (y < pill)
        y = pill;
    y += 10;

    int room = top_rows - y - 8;
    if (room > 0 && info.description[0])
        rv_gfx_paragraph(LEFT, y, across, RV_FONT_TEXT, text_ink, info.description,
                         (uint32_t)(room / (step > 0 ? step : 1)));

    int row = top_rows;
    if (info.bytes)
        put_size(info.bytes, size_buf, sizeof size_buf);
    else
        put_text(size_buf, size_buf + sizeof size_buf, "-");
    struct rv_rect rule = { 0, (int16_t)row, (int16_t)width, 1 };
    rv_gfx_fill(&rule, line_ink);
    rv_gfx_row(row, width, T(size_label), size_buf, 0);
    row += RV_GFX_ROW_HEIGHT;
    if (show_needs) {
        rule.y = (int16_t)row;
        rv_gfx_fill(&rule, line_ink);
        rv_gfx_row(row, width, T(needs_label), info.needs, 0);
        row += RV_GFX_ROW_HEIGHT;
    }

    /* Bottom action bar: Center/OK button prompt glyph beside the action label. */
    rule.y = (int16_t)row;
    rv_gfx_fill(&rule, line_ink);
    const char *act = action_label();
    int act_w = rv_gfx_measure(RV_FONT_TITLE, act);
    int total_w = BTN_OK_SIZE + 6 + act_w;
    int ax = (width - total_w) / 2;
    draw_ok_glyph(ax, row + (RV_GFX_ROW_HEIGHT - BTN_OK_SIZE) / 2 + 1, title_ink);
    struct rv_rect act_rect = { (int16_t)(ax + BTN_OK_SIZE + 6), (int16_t)(row + 1),
                                (int16_t)(act_w + 4), (int16_t)(RV_GFX_ROW_HEIGHT - 1) };
    rv_gfx_text_in(&act_rect, RV_FONT_TITLE, title_ink, act, RV_ALIGN_LEFT);
}

static int info_input(const struct rv_context *ctx, const struct rv_input *input)
{
    (void)ctx;
    if (input->button != RV_BUTTON_CENTER)
        return 0;
    if (input->kind == RV_INPUT_PRESS) {
        info_armed = 1;
        return 1;
    }
    if (input->kind == RV_INPUT_LONG_PRESS) {
        info_armed = 0;
        return 1;
    }
    if (input->kind == RV_INPUT_RELEASE) {
        int go = info_armed;
        info_armed = 0;
        if (go)
            do_action();
        return 1;
    }
    return 1;
}

/* ---- Screens and entry ---------------------------------------------------- */

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("extras", RV_TEXT(extras), RV_TEXT(open_get_more_question),
                     RV_TEXT(open_get_more_detail), open_get_more_buttons, open_get_more_chosen,
                     .bitmap = RV_BITMAP("extras")),
    RV_SCREEN_DYNAMIC_LIST("extras-browse", RV_TEXT(extras), category_count, category_row,
                           .dynamic.select = category_select, .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(only_y2)),
    RV_SCREEN_DYNAMIC_LIST("extras-list", 0, list_count, list_row,
                           .title_text = list_title, .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(no_items), .opened = list_opened),
    RV_SCREEN_CANVAS("extras-info", 0, info_draw, info_input,
                     .title_text = info_title, .opened = info_opened),
    WORKING_PAGE("extras-working", RV_TEXT(menu_cancels)),
    RV_SCREEN_DIALOG("extras-remove", RV_TEXT(remove), RV_TEXT(remove_question),
                     RV_TEXT(remove_detail), remove_buttons, remove_chosen),
    RV_SCREEN_DIALOG("extras-say", 0, 0, 0, ok_only, NULL,
                     .title_text = said_title, .dialog.message_text = said_text),
    ONLINE_PAGES,
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(extras), "extras"),
                  .pane = RV_PANE(.bitmap = RV_BITMAP("extras"))),
};

/* YouTube Music owns the single exclusive Games/Apps list hook and calls this
 * service to open Get More for the "get-more" row. The Extras row is the
 * fallback for an iPod without the Homebrew extension's Apps list. */
static void open_get_more(void)
{
    if (!host_here()) {
        extras_say_y2_only();
        return;
    }
    rv_ui_push(self, "extras", NULL);
}

static const struct apps_list_service apps_list_service = { open_get_more };

static const struct rv_descriptor in_apps = {
    .size = sizeof in_apps,
    .service = &apps_list_service,
    RV_SCREENS(screens),
};

static const struct rv_descriptor in_extras = {
    .size = sizeof in_extras,
    .service = &apps_list_service,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

/* A real iPod Classic: no menu row and no app package, but keep the service so
 * a stale Get More app row still opens the compatibility message. */
static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off,
    .service = &apps_list_service,
    RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    online_init(self);
    if (!host_init(handle))
        return &extension_off;
    if (!extras_app_list_there())
        return &in_extras;
    extras_app_start(self);
    return &in_apps;
}
