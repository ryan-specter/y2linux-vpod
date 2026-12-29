/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > Games > Get Games: list the click-wheel and RepriseOS homebrew
 * games from the catalog the Iridium tool writes into this extension's data
 * folder, and write the chosen game to `request`. The guest cannot reach the
 * network, so the Iridium game installer reads that request, downloads the
 * zip, verifies its SHA-256 and installs it on the shared volume. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "rv_libc.h"

/* libgcc's 64-bit divide-by-zero helper references raise() in this Linux
 * cross toolchain; the extension never divides by zero, so a local stub
 * satisfies the link without pulling in libc. */
int raise(int sig)
{
    (void)sig;
    return 0;
}

/* The front end intercepts this ARM trap word (the loader's trap for the
 * semihosting svc 0x123456) and handles vPod operations above 0xff. Keep
 * the function in ARM state: the running extension is Thumb. */
#define PV_CALL_GAME_INSTALL 0x102u
static RV_ARM uint32_t host_call(uint32_t op, uint32_t arg)
{
    register uint32_t r0 __asm__("r0") = op;
    register uint32_t r1 __asm__("r1") = arg;
    __asm__ volatile(".word 0xe7f600f5" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}

#define CATALOG_MAX 16384
#define MAX_GAMES 128

struct game {
    uint8_t kind; /* 0 click-wheel, 1 RepriseOS homebrew */
    char *id;
    char *name;
    char *version;
};

static char catalog_buf[CATALOG_MAX];
static struct game games[MAX_GAMES];
static int game_count;
static int catalog_loaded;
static char detail_buf[64];

static void load_catalog(const struct rv_context *ctx)
{
    if (catalog_loaded)
        return;
    catalog_loaded = 1;
    game_count = 0;
    struct rv_file *file = 0;
    if (rv_file_open(ctx->self, "catalog.tsv", RV_FILE_READ, &file) != RV_OK)
        return;
    uint32_t got = 0;
    rv_file_read(ctx->self, file, catalog_buf, sizeof(catalog_buf) - 1, &got);
    rv_file_close(ctx->self, file);
    catalog_buf[got] = 0;

    char *p = catalog_buf;
    while (*p && game_count < MAX_GAMES) {
        char *line = p;
        while (*p && *p != '\n')
            p++;
        if (*p)
            *p++ = 0;
        if (*line == '#' || !*line)
            continue;
        char *fields[7];
        int nf = 0;
        char *q = line;
        fields[nf++] = q;
        while (*q && nf < 7) {
            if (*q == '\t') {
                *q = 0;
                fields[nf++] = q + 1;
            }
            q++;
        }
        if (nf < 4)
            continue;
        struct game *g = &games[game_count++];
        g->kind = fields[0][0] == 'r' ? 1 : 0;
        g->id = fields[1];
        g->name = fields[2];
        g->version = fields[3];
    }
}

static uint32_t count_kind(const struct rv_context *ctx, int kind)
{
    load_catalog(ctx);
    uint32_t n = 0;
    for (int i = 0; i < game_count; i++)
        if (games[i].kind == kind)
            n++;
    return n;
}

static uint32_t clickwheel_count(const struct rv_context *ctx) { return count_kind(ctx, 0); }
static uint32_t reprise_count(const struct rv_context *ctx) { return count_kind(ctx, 1); }

static const char *row_kind(const struct rv_context *ctx, uint32_t index,
                            const char **detail, int kind)
{
    load_catalog(ctx);
    uint32_t n = 0;
    for (int i = 0; i < game_count; i++) {
        if (games[i].kind != kind)
            continue;
        if (n == index) {
            if (detail) {
                rv_format(detail_buf, sizeof(detail_buf), "%s %s",
                          rv_text(ctx->self, kind ? RV_TEXT(homebrew) : RV_TEXT(clickwheel)),
                          games[i].version);
                *detail = detail_buf;
            }
            return games[i].name;
        }
        n++;
    }
    if (detail)
        *detail = 0;
    return "";
}

static const char *clickwheel_row(const struct rv_context *ctx, uint32_t index,
                                  const char **detail)
{
    return row_kind(ctx, index, detail, 0);
}

static const char *reprise_row(const struct rv_context *ctx, uint32_t index,
                               const char **detail)
{
    return row_kind(ctx, index, detail, 1);
}

static int select_kind(const struct rv_context *ctx, uint32_t index, int kind)
{
    load_catalog(ctx);
    uint32_t n = 0;
    for (int i = 0; i < game_count; i++) {
        if (games[i].kind != kind)
            continue;
        if (n == index) {
            struct rv_file *file = 0;
            rv_file_delete(ctx->self, "request");
            if (rv_file_open(ctx->self, "request", RV_FILE_WRITE, &file) == RV_OK) {
                char line[160];
                uint32_t len = rv_format(line, sizeof(line), "%s %s\n",
                                         kind ? "reprise" : "clickwheel", games[i].id);
                rv_file_write(ctx->self, file, line, len);
                rv_file_close(ctx->self, file);
                rv_ui_push(ctx->self, "requested", 0);
                /* Stop the guest, download and install on the host, then
                 * start the guest again. */
                host_call(PV_CALL_GAME_INSTALL, 0);
            }
            return 0;
        }
        n++;
    }
    return 0;
}

static int clickwheel_select(const struct rv_context *ctx, uint32_t index)
{
    return select_kind(ctx, index, 0);
}

static int reprise_select(const struct rv_context *ctx, uint32_t index)
{
    return select_kind(ctx, index, 1);
}

static const rv_text_id asked[] = {
    RV_TEXT(asked1),
    RV_TEXT(asked2),
};

static const struct rv_row games_rows[] = {
    RV_ROW_PUSH(RV_TEXT(clickwheel_games), "clickwheel_list"),
    RV_ROW_PUSH(RV_TEXT(reprise_games), "reprise_list"),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_LIST("games_menu", RV_TEXT(get_games), games_rows),
    RV_SCREEN_DYNAMIC_LIST("clickwheel_list", RV_TEXT(clickwheel_games),
                           clickwheel_count, clickwheel_row,
                           .dynamic.select = clickwheel_select,
                           .dynamic.empty = RV_TEXT(no_catalog)),
    RV_SCREEN_DYNAMIC_LIST("reprise_list", RV_TEXT(reprise_games),
                           reprise_count, reprise_row,
                           .dynamic.select = reprise_select,
                           .dynamic.empty = RV_TEXT(no_catalog)),
    RV_SCREEN_TEXT("requested", RV_TEXT(game_requested), asked),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(get_games), "games_menu"),
                  .pane = RV_PANE(.caption = RV_TEXT(download_and_install), .bitmap = RV_BITMAP("game-installer"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    (void)handle;
    return &extension;
}
