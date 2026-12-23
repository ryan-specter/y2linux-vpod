/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras: one place inside RepriseOS for click-wheel games, RepriseOS games,
 * apps and extensions. Linux owns the download and the volume work
 * (/usr/bin/iridium-install through the data call, docs/IRIDIUM-REPRISE-BRIDGE.md);
 * this app lists them, shows their information and progress, and asks Linux to
 * restart the player when an install or removal is staged.
 *
 * The screen is in Extras, after Games. It replaces the old request-file
 * Extras and the separate Game Installer. */

#include "job.h"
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

enum { KINDS = 4 };
enum { KIND_CLICKWHEEL, KIND_GAME, KIND_APP, KIND_EXTENSION };
enum { ST_NONE, ST_INSTALLED, ST_UPDATE, ST_STAGED };
enum { CATEGORIES = 4 };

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
    char name[96], version[32], author[64], description[256], needs[64];
    uint32_t bytes;
    uint8_t state;
} info;
static int info_kind;
static char info_id[48];
static char info_reply[1024];

static char say_title[96], say_text[200];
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
    return CATEGORIES;
}

static const char *category_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    *detail = NULL;
    switch (index) {
    case KIND_CLICKWHEEL: return T(clickwheel_games);
    case KIND_GAME: return T(reprise_games);
    case KIND_APP: return T(apps);
    default: return T(extensions);
    }
}

static int category_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index < CATEGORIES) {
        list_kind = (int)index;
        rv_ui_push(self, "extras-list", NULL);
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
    return item_count;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    if (index >= item_count)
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
        return T(update_available);
    return T(install);
}

static const char *action_hint(void)
{
    if (info.state == ST_INSTALLED)
        return T(press_select_remove);
    if (info.state == ST_UPDATE)
        return T(press_select_update);
    if (info.state == ST_STAGED)
        return T(press_select_finish);
    return T(press_select_install);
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

static void info_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    rv_color dim = rv_gfx_color(RV_COLOR_DIM), text = rv_gfx_color(RV_COLOR_PARAGRAPH),
             line = rv_gfx_color(RV_COLOR_SEPARATOR);
    int across = width - 2 * LEFT;
    int bottom = height - 3 * RV_GFX_ROW_HEIGHT;
    char line_buf[160], size_buf[24];
    char *end = line_buf + sizeof line_buf;

    rv_gfx_about_top(0, width, info.name, info.version, RV_BITMAP("extras"));
    int y = 43;
    if (info.author[0]) {
        char *at = put_text(line_buf, end, T(by));
        at = put_text(at, end, " ");
        put_text(at, end, info.author);
        y = rv_gfx_paragraph(LEFT, y, across, RV_FONT_TEXT, dim, line_buf, 1);
    }
    y += 4;
    int room = bottom - y - 8;
    int step = rv_gfx_line_height(RV_FONT_TEXT) + 2;
    if (room > 0 && info.description[0])
        rv_gfx_paragraph(LEFT, y, across, RV_FONT_TEXT, text, info.description,
                         (uint32_t)(room / (step > 0 ? step : 1)));

    int row = bottom;
    if (info.bytes)
        put_size(info.bytes, size_buf, sizeof size_buf);
    else
        put_text(size_buf, size_buf + sizeof size_buf, "-");
    struct rv_rect rule = { 0, (int16_t)row, (int16_t)width, 1 };
    rv_gfx_fill(&rule, line);
    rv_gfx_row(row, width, T(size_label), size_buf, 0);
    row += RV_GFX_ROW_HEIGHT;
    rule.y = (int16_t)row;
    rv_gfx_fill(&rule, line);
    rv_gfx_row(row, width, T(needs_label), info.needs[0] ? info.needs : T(none_word), 0);
    row += RV_GFX_ROW_HEIGHT;
    rule.y = (int16_t)row;
    rv_gfx_fill(&rule, line);
    rv_gfx_row(row, width, action_label(), action_hint(), 0);
}

static int info_input(const struct rv_context *ctx, const struct rv_input *input)
{
    (void)ctx;
    if (input->button != RV_BUTTON_CENTER)
        return 0;
    if (input->kind == RV_INPUT_PRESS)
        do_action();
    return 1;
}

/* ---- Screens and entry ---------------------------------------------------- */

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("extras", RV_TEXT(extras), category_count, category_row,
                           .dynamic.select = category_select, .dynamic.detail = RV_DETAIL_BESIDE,
                           .bitmap = RV_BITMAP("extras")),
    RV_SCREEN_DYNAMIC_LIST("extras-list", 0, list_count, list_row,
                           .title_text = list_title, .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(no_items), .opened = list_opened),
    RV_SCREEN_CANVAS("extras-info", 0, info_draw, info_input,
                     .title_text = info_title, .canvas.background = RV_BACKGROUND_ABOUT),
    WORKING_PAGE("extras-working", RV_TEXT(menu_cancels)),
    RV_SCREEN_DIALOG("extras-remove", RV_TEXT(remove), RV_TEXT(remove_question),
                     RV_TEXT(remove_detail), remove_buttons, remove_chosen),
    RV_SCREEN_DIALOG("extras-say", 0, 0, 0, ok_only, NULL,
                     .title_text = said_title, .dialog.message_text = said_text),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(extras), "extras"),
                  .pane = RV_PANE(.bitmap = RV_BITMAP("extras"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return &extension;
}
