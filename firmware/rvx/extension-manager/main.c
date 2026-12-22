/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > Extensions: the RepriseOS side of the on-device manager.
 *
 * A RepriseOS extension can only write its own data folder, so it cannot
 * install or delete another extension by itself. The host tool
 * `iridium-reprise-extensions` owns the volume; this app shows its list,
 * writes a one-line request (`install`, `games`, `remove <id>`), and shows the
 * answer it leaves in `result.txt`. That is the same handoff the Settings row
 * uses for a release update: the guest asks, Iridium does the volume work. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

#define MAX_ENTRIES 64
#define ENTRY_CHARS 40

static rv_extension_handle self;
static char entries[MAX_ENTRIES][ENTRY_CHARS];
static uint32_t entry_count;
static char result[2][96] = {
    "No manager run yet.",
    "Iridium > Apps & Software",
};
static char dialog_detail[64];

static uint32_t text_len(const char *text)
{
    uint32_t n = 0;

    while (text && text[n])
        n++;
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
    static char buffer[2048];
    char *line;

    entry_count = 0;
    load_file("installed.txt", buffer, sizeof buffer);
    line = buffer;
    while (*line && entry_count < MAX_ENTRIES) {
        char *end = line;
        uint32_t n;

        while (*end && *end != '\n')
            end++;
        n = (uint32_t)(end - line);
        /* The removal request names the id, so the file's suffix is not kept. */
        if (n > 4 && line[n - 4] == '.' && line[n - 3] == 'r' && line[n - 2] == 'v' &&
            line[n - 1] == 'x')
            n -= 4;
        if (n) {
            if (n >= ENTRY_CHARS)
                n = ENTRY_CHARS - 1;
            for (uint32_t i = 0; i < n; i++)
                entries[entry_count][i] = line[i];
            entries[entry_count][n] = 0;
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

static void ask(const char *line)
{
    struct rv_file *file = 0;
    uint32_t n = text_len(line);

    rv_file_delete(self, "request");
    if (rv_file_open(self, "request", RV_FILE_WRITE, &file) != RV_OK)
        return;
    rv_file_write(self, file, line, n);
    rv_file_write(self, file, "\n", 1);
    rv_file_close(self, file);
    rv_ui_push(self, "ext-queued", NULL);
}

static void opened(const struct rv_context *ctx)
{
    (void)ctx;
    load_installed();
    load_result();
}

static uint32_t main_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 4;
}

static const char *main_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    switch (index) {
    case 0:
        *detail = "Bundled set";
        return "Install or update";
    case 1:
        *detail = "Homebrew";
        return "Install games";
    case 2:
        *detail = entry_count ? "Choose to remove" : "None yet";
        return "Installed";
    case 3:
        *detail = result[0];
        return "Last answer";
    default:
        *detail = NULL;
        return "";
    }
}

static int main_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index == 0)
        ask("install");
    else if (index == 1)
        ask("games");
    else if (index == 2)
        rv_ui_push(self, "ext-installed", NULL);
    return 1;
}

static uint32_t installed_count(const struct rv_context *ctx)
{
    (void)ctx;
    return entry_count;
}

static const char *installed_row(const struct rv_context *ctx, uint32_t index,
                                 const char **detail)
{
    const char *entry;

    (void)ctx;
    *detail = NULL;
    if (index >= entry_count)
        return "";
    /* Lines are "ext:<id>" or "game:<folder>": show the name, mark games. */
    entry = entries[index];
    if (entry[0] == 'e' && entry[1] == 'x' && entry[2] == 't' && entry[3] == ':')
        return entry + 4;
    if (entry[0] == 'g' && entry[1] == 'a' && entry[2] == 'm' && entry[3] == 'e' &&
        entry[4] == ':') {
        *detail = "Game";
        return entry + 5;
    }
    return entry;
}

static int installed_select(const struct rv_context *ctx, uint32_t index)
{
    char line[ENTRY_CHARS + 8];
    const char *entry;
    uint32_t out = 0;

    (void)ctx;
    if (index >= entry_count)
        return 1;
    entry = entries[index];
    if (entry[0] == 'e' && entry[1] == 'x' && entry[2] == 't' && entry[3] == ':') {
        const char *name = entry + 4;
        uint32_t n = text_len(name);
        if (n > 4 && name[n - 4] == '.' && name[n - 3] == 'r' && name[n - 2] == 'v' &&
            name[n - 1] == 'x')
            n -= 4;
        for (uint32_t i = 0; i < 7; i++)
            line[out++] = "remove "[i];
        for (uint32_t i = 0; i < n && out + 1 < sizeof line; i++)
            line[out++] = name[i];
        line[out] = 0;
    } else if (entry[0] == 'g' && entry[1] == 'a' && entry[2] == 'm' && entry[3] == 'e' &&
               entry[4] == ':') {
        const char *name = entry + 5;
        for (uint32_t i = 0; i < 12; i++)
            line[out++] = "remove-game "[i];
        for (uint32_t i = 0; name[i] && out + 1 < sizeof line; i++)
            line[out++] = name[i];
        line[out] = 0;
    } else {
        return 1;
    }
    for (uint32_t i = 0; i < sizeof dialog_detail && line[i]; i++)
        dialog_detail[i] = line[i];
    ask(line);
    return 1;
}

static int dialog_ok(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    (void)button;
    return 1;
}

/* The dialog's detail is the request line just saved, known only at run time. */
static const char *queued_detail(const struct rv_context *ctx)
{
    (void)ctx;
    return dialog_detail;
}

static const rv_text_id one_ok[] = {RV_TEXT(ok)};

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
                           .opened = opened),
    RV_SCREEN_DIALOG("ext-queued", RV_TEXT(extensions), RV_TEXT(request_saved), 0,
                     one_ok, dialog_ok, .dialog.detail_text = queued_detail),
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
