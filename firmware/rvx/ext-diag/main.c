/* SPDX-License-Identifier: GPL-3.0-only */

/* ExtDiag: the loader's own verdict, on the panel.
 *
 * The guest's Settings > Extensions screen only lists packages the core
 * started, so a refused package leaves no visible reason. This extension asks
 * the core's `reprise` library for every installed package and draws the ones
 * that are not running with their state, so a panel capture names the refusal
 * (1 conflict, 2 no library, 3 library symbol, 4 no memory, 5 site mismatch,
 * 6 load, 8 incompatible, 9 too new, 10 unreadable, 11 duplicate).
 *
 * It also writes the same text to its data folder, which is readable from the
 * host while the guest is stopped. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "reprise.h"

#define MAX_ROWS 14
#define ROW_CHARS 40

static rv_extension_handle self;
static char rows[MAX_ROWS][ROW_CHARS];
static const char *lines[MAX_ROWS];
static uint32_t row_count;

static uint32_t append(char *out, uint32_t at, const char *text)
{
    for (uint32_t i = 0; text[i] && at + 1 < ROW_CHARS; i++)
        out[at++] = text[i];
    out[at] = 0;
    return at;
}

static uint32_t append_u32(char *out, uint32_t at, uint32_t value)
{
    char digits[11];
    uint32_t n = 0;

    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < sizeof digits);
    while (n && at + 1 < ROW_CHARS)
        out[at++] = digits[--n];
    out[at] = 0;
    return at;
}

static void add_row(const char *text)
{
    if (row_count >= MAX_ROWS)
        return;
    lines[row_count] = rows[row_count];
    append(rows[row_count], 0, text);
    row_count++;
}

/* The same text in the extension's data folder, so a host can read the
 * verdict while the guest is stopped instead of reading the panel. */
static void dump(void)
{
    struct rv_file *file = 0;

    if (rv_file_open(self, "state.txt", RV_FILE_WRITE, &file) != RV_OK)
        return;
    for (uint32_t i = 0; i < row_count; i++) {
        uint32_t n = 0;
        while (lines[i][n])
            n++;
        rv_file_write(self, file, lines[i], n);
        rv_file_write(self, file, "\n", 1);
    }
    rv_file_close(self, file);
}

static void build(void);
static void dump(void);

/* The file API belongs to the UI task, so the dump runs from a one-shot timer
 * after the extension is running rather than from rv_module_entry. */
static void dump_later(void *arg)
{
    (void)arg;
    build();
    dump();
}

static void build(void)
{
    uint32_t count = RV_OPTIONAL(reprise_extension_count, 0);

    row_count = 0;
    add_row("Installed:");
    {
        char head[ROW_CHARS];
        uint32_t at = append(head, 0, "");
        at = append_u32(head, at, count);
        at = append(head, at, " packages");
        add_row(head);
    }
    for (uint32_t i = 0; i < count && row_count < MAX_ROWS; i++) {
        struct reprise_extension ext;
        if (!RV_OPTIONAL(reprise_extension, 0, i, &ext))
            continue;
        if (ext.state == REPRISE_EXTENSION_RUNNING)
            continue;
        {
            char row[ROW_CHARS];
            uint32_t at = append(row, 0, ext.id && ext.id[0] ? ext.id : "?");
            at = append(row, at, " = ");
            at = append_u32(row, at, ext.state);
            if (ext.state == REPRISE_EXTENSION_CONFLICT && ext.holder && ext.holder[0]) {
                at = append(row, at, " ");
                at = append(row, at, ext.holder);
            } else if ((ext.state == REPRISE_EXTENSION_NO_LIBRARY ||
                        ext.state == REPRISE_EXTENSION_LIBRARY_SYMBOL) &&
                       ext.library && ext.library[0]) {
                at = append(row, at, " ");
                at = append(row, at, ext.library);
            }
            add_row(row);
        }
    }
    if (row_count == 2)
        add_row("all running");
    while (row_count < 3)
        add_row("");
}

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("diag", "Extension states", lines),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_PUSH("ExtDiag", "diag"),
                  .pane = RV_PANE(.caption = "Why an extension did not start")),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    build();
    rv_timer_start(self, 4000, 0, dump_later, 0);
    return &extension;
}
