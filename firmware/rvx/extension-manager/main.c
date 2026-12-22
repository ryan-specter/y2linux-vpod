/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > Extensions: the RepriseOS side of the on-device manager.
 *
 * A RepriseOS extension can only write its own data folder, so it cannot
 * install or delete another extension by itself. The host tool
 * `iridium-reprise-extensions` owns the volume; this app shows its list,
 * writes a one-line request (`install`, `games`, `remove <id>`,
 * `remove-game <folder>`), and shows the answer it leaves in `result.txt`.
 * That is the same handoff the Settings row uses for a release update: the
 * guest asks, Iridium does the volume work, when the owner chooses
 * Apps & Software > RepriseOS extensions in Iridium.
 *
 * `installed.txt` holds one line per package: `ext:<id>.rvx`, or
 * `game:<folder>` optionally followed by a tab and the name Iridium's game
 * catalog gives that folder (`game:14020<TAB>PAC-MAN`), so a click-wheel game
 * shows its title rather than its numeric id. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

#define MAX_ENTRIES 64
#define ENTRY_CHARS 64
#define LINE_CHARS (ENTRY_CHARS + 16)

static rv_extension_handle self;
/* One installed.txt line each, its tab turned into a NUL: a game entry holds
 * the folder, a NUL, then the name, which is empty when the line had none. */
static char entries[MAX_ENTRIES][ENTRY_CHARS];
static uint32_t entry_count;
static char result[2][96] = {
    "No manager run yet.",
    "Iridium > Apps & Software",
};
/* The request waiting for Iridium, read from the request file whenever a
 * screen opens; empty when there is none. */
static char pending[LINE_CHARS];
/* The removal the confirmation dialog is about, and its question. */
static char asking[LINE_CHARS];
static char question[LINE_CHARS];

static uint32_t text_len(const char *text)
{
    uint32_t n = 0;

    while (text && text[n])
        n++;
    return n;
}

static int text_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Copy `in` to `out`, cut to fit and always terminated; returns its length. */
static uint32_t copy_text(char *out, uint32_t capacity, const char *in)
{
    uint32_t n = 0;

    if (!capacity)
        return 0;
    while (in && in[n] && n + 1 < capacity) {
        out[n] = in[n];
        n++;
    }
    out[n] = 0;
    return n;
}

/* Read one text file of the data folder; a missing file reads as empty. */
static void load_file(const char *name, char *out, uint32_t capacity)
{
    struct rv_file *file = 0;
    uint32_t total = 0;

    if (!capacity)
        return;
    out[0] = 0;
    if (rv_file_open(self, name, RV_FILE_READ, &file) != RV_OK)
        return;
    while (total + 1 < capacity) {
        uint32_t got = 0;
        if (rv_file_read(self, file, out + total, capacity - 1 - total, &got) != RV_OK || !got)
            break;
        total += got;
    }
    out[total] = 0;
    rv_file_close(self, file);
}

static void load_installed(void)
{
    /* 18 extensions and 64 named games fit; a longer list is cut. */
    static char buffer[4096];
    char *line;

    entry_count = 0;
    load_file("installed.txt", buffer, sizeof buffer);
    line = buffer;
    while (*line && entry_count < MAX_ENTRIES) {
        char *entry = entries[entry_count];
        char *end = line;
        uint32_t n;
        int tab = 0;

        while (*end && *end != '\n')
            end++;
        n = (uint32_t)(end - line);
        /* The removal request names the id, so the file's suffix is not kept. */
        if (n > 4 && line[n - 4] == '.' && line[n - 3] == 'r' && line[n - 2] == 'v' &&
            line[n - 1] == 'x')
            n -= 4;
        /* Room for the terminator and, on a line with no name, an empty one. */
        if (n > ENTRY_CHARS - 2)
            n = ENTRY_CHARS - 2;
        if (n) {
            for (uint32_t i = 0; i < n; i++) {
                entry[i] = line[i];
                if (line[i] == '\t' && !tab) {
                    entry[i] = 0;
                    tab = 1;
                }
            }
            entry[n] = 0;
            if (!tab)
                entry[n + 1] = 0;
            entry_count++;
        }
        line = *end ? end + 1 : end;
    }
}

static void load_result(void)
{
    static char buffer[256];
    char *line;

    load_file("result.txt", buffer, sizeof buffer);
    line = buffer;
    for (uint32_t row = 0; row < 2; row++) {
        char *end = line;
        uint32_t n;
        while (*end && *end != '\n')
            end++;
        n = (uint32_t)(end - line);
        if (n >= sizeof result[0])
            n = sizeof result[0] - 1;
        for (uint32_t i = 0; i < n; i++)
            result[row][i] = line[i];
        result[row][n] = 0;
        line = *end ? end + 1 : end;
    }
}

/* The request file's first line, or empty when nothing is waiting. */
static void load_pending(void)
{
    load_file("request", pending, sizeof pending);
    for (uint32_t i = 0; pending[i]; i++) {
        if (pending[i] == '\n') {
            pending[i] = 0;
            break;
        }
    }
}

/* The part of an entry after its tag, with *game set for a game; NULL for a
 * line with neither tag. */
static const char *entry_id(const char *entry, int *game)
{
    if (entry[0] == 'e' && entry[1] == 'x' && entry[2] == 't' && entry[3] == ':') {
        *game = 0;
        return entry + 4;
    }
    if (entry[0] == 'g' && entry[1] == 'a' && entry[2] == 'm' && entry[3] == 'e' &&
        entry[4] == ':') {
        *game = 1;
        return entry + 5;
    }
    return NULL;
}

/* What a row shows: a game's catalog name when the list gave one, else the
 * id or folder. */
static const char *entry_label(const char *entry)
{
    int game = 0;
    const char *id = entry_id(entry, &game);

    if (!id)
        return entry;
    if (game && id[text_len(id) + 1])
        return id + text_len(id) + 1;
    return id;
}

/* The request that removes an entry: "remove <id>" or "remove-game <folder>". */
static void removal_line(const char *entry, char *out, uint32_t capacity)
{
    int game = 0;
    const char *id = entry_id(entry, &game);
    uint32_t at;

    out[0] = 0;
    if (!id)
        return;
    at = copy_text(out, capacity, game ? "remove-game " : "remove ");
    copy_text(out + at, capacity - at, id);
}

/* Replace the request file with `line`; returns 1 when it was written. */
static int save_request(const char *line)
{
    struct rv_file *file = 0;

    rv_file_delete(self, "request");
    if (rv_file_open(self, "request", RV_FILE_WRITE, &file) != RV_OK)
        return 0;
    rv_file_write(self, file, line, text_len(line));
    rv_file_write(self, file, "\n", 1);
    rv_file_close(self, file);
    copy_text(pending, sizeof pending, line);
    return 1;
}

static void opened(const struct rv_context *ctx)
{
    (void)ctx;
    load_installed();
    load_result();
    load_pending();
}

static uint32_t main_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 4;
}

static const char *main_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    switch (index) {
    case 0:
        *detail = rv_text(ctx->self, RV_TEXT(bundled_set));
        return rv_text(ctx->self, RV_TEXT(install_or_update));
    case 1:
        *detail = rv_text(ctx->self, RV_TEXT(homebrew));
        return rv_text(ctx->self, RV_TEXT(install_games));
    case 2:
        *detail = rv_text(ctx->self, entry_count ? RV_TEXT(choose_to_remove) : RV_TEXT(none_yet));
        return rv_text(ctx->self, RV_TEXT(installed));
    case 3:
        *detail = result[0];
        return rv_text(ctx->self, RV_TEXT(last_answer));
    default:
        *detail = NULL;
        return "";
    }
}

/* Install rows save their request and say so; Installed opens the list.
 * Each pushes a screen, so it returns 0 and this list stays under it. */
static int main_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index == 0 || index == 1) {
        if (save_request(index == 0 ? "install" : "games"))
            rv_ui_push(self, "ext-queued", NULL);
    } else if (index == 2) {
        rv_ui_push(self, "ext-installed", NULL);
    }
    return 0;
}

static uint32_t installed_count(const struct rv_context *ctx)
{
    (void)ctx;
    return entry_count;
}

static const char *installed_row(const struct rv_context *ctx, uint32_t index,
                                 const char **detail)
{
    char line[LINE_CHARS];
    int game = 0;

    *detail = NULL;
    if (index >= entry_count)
        return "";
    if (!entry_id(entries[index], &game))
        return entries[index];
    removal_line(entries[index], line, sizeof line);
    if (pending[0] && text_equal(line, pending))
        *detail = rv_text(ctx->self, RV_TEXT(queued));
    else if (game)
        *detail = rv_text(ctx->self, RV_TEXT(game));
    return entry_label(entries[index]);
}

/* Choosing a row asks first: a stray click on the wheel must not queue a
 * removal. The dialog opens on Cancel. */
static int installed_select(const struct rv_context *ctx, uint32_t index)
{
    uint32_t at;

    if (index >= entry_count)
        return 0;
    removal_line(entries[index], asking, sizeof asking);
    if (!asking[0])
        return 0;
    at = copy_text(question, sizeof question, rv_text(ctx->self, RV_TEXT(remove)));
    at += copy_text(question + at, sizeof question - at, " ");
    at += copy_text(question + at, sizeof question - at, entry_label(entries[index]));
    copy_text(question + at, sizeof question - at, "?");
    rv_ui_push(self, "ext-remove", NULL);
    return 0;
}

static const char *remove_question(const struct rv_context *ctx)
{
    (void)ctx;
    return question;
}

/* Button 1 is Remove; Cancel (0) and Menu leave the request file alone. */
static int remove_chosen(const struct rv_context *ctx, uint32_t button)
{
    if (button == 1 && save_request(asking))
        rv_ui_refresh(ctx->self, "ext-installed");
    return 1;
}

static const rv_text_id one_ok[] = {RV_TEXT(ok)};
static const rv_text_id cancel_remove[] = {RV_TEXT_STOCK(cancel), RV_TEXT(remove)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("extensions", RV_TEXT(extensions), main_count, main_row,
                           .dynamic.select = main_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL,
                           .opened = opened),
    RV_SCREEN_DYNAMIC_LIST("ext-installed", RV_TEXT(installed), installed_count, installed_row,
                           .dynamic.select = installed_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(nothing_installed),
                           .layout = RV_LAYOUT_FULL,
                           .opened = opened),
    RV_SCREEN_DIALOG("ext-queued", RV_TEXT(extensions), RV_TEXT(request_saved),
                     RV_TEXT(finish_in_iridium), one_ok, NULL),
    RV_SCREEN_DIALOG("ext-remove", RV_TEXT(extensions), RV_TEXT(remove),
                     RV_TEXT(finish_in_iridium), cancel_remove, remove_chosen,
                     .dialog.message_text = remove_question),
};

static const struct rv_menu_entry menu_entries[] = {
    /* Directly under Games in Extras, the same place YouTube Music uses; an
     * extension cannot add a row inside the stock Games screen. */
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(extensions), "extensions"),
                  .pane = RV_PANE(.caption = RV_TEXT(add_or_remove))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(menu_entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return &extension;
}
