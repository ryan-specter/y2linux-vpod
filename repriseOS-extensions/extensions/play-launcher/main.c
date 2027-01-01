/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's launch path. At boot (main module, trigger "always") this reads
 * the request file the vPod Play host staged in this extension's data folder
 * (/Reprise/Data/Extensions/play-launcher/request, one line: the game id as
 * the Games list spells it). When the OS next builds the Games list — the
 * vPod Play host opens Extras > Games right after boot, and a user opening it
 * does the same — this finds the game in the built list and asks the OS to
 * launch it exactly as if the user had selected it on the screen. With no
 * request file — any full vPod build, or a Play build that only browses — the
 * extension does nothing: the capability gate is the staged request, never a
 * firmware or build name.
 *
 * The request is consumed when it is read; a launch that never found its row
 * is reported in the status file, and the host re-stages a request whenever
 * it wants one. */

#include "rv_api.h"
#include "rv_libc.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include "osos-2.0.5.h"
#include <stddef.h>

#define REQUEST_NAME "request"
#define ID_BYTES 96

static rv_extension_handle self;

/* One status line per attempt into the data folder; the host reads it from
 * the drive to see how far the launch got. */
static void note(const char *text)
{
    char line[96];
    memcpy(line, "v6 ", 3);
    uint32_t n = strlen(text);
    if (n > sizeof line - 4)
        n = sizeof line - 4;
    memcpy(line + 3, text, n);
    line[3 + n] = 0;
    struct rv_file *f;
    rv_file_delete(self, "status");
    if (rv_file_open(self, "status", RV_FILE_WRITE, &f) == RV_OK) {
        rv_file_write(self, f, line, (uint32_t)strlen(line));
        rv_file_close(self, f);
    }
}

/* What the list scan saw, for the status note the attempt leaves behind. */
static char scan_note[80];

/* The requested id, while a launch is pending. */
static char pending_id[ID_BYTES];

/* The Games list is embedded in the service at GamesService_list; its layout
 * comes from the symbols header (count at 0x4, element stride at 0x10,
 * capacity 0x14, comparator 0x24, owns_entries 0x28, struct 0x2c), which
 * leaves the entries pointer at 0x0. */
static int row_of(const char *id, uint32_t *out_row)
{
    scan_note[0] = 0;
    uint8_t *svc = GamesService_Get();
    if (!svc) {
        memcpy(scan_note, "svc-null", 9);
        return 0;
    }
    if (!GamesService_BuildList(svc)) {
        memcpy(scan_note, "build-failed", 13);
        return 0;
    }
    uint8_t *list = svc + GamesService_list;
    uint32_t count = RV_FIELD(list, GameList_count, uint32_t);
    uint32_t stride = RV_FIELD(list, GameList_element_bytes, uint32_t);
    uint8_t *entries = *(uint8_t **)(void *)list;
    memcpy(scan_note, "list ", 5);
    rv_format_int(scan_note + strlen(scan_note), 12, (int)count, " s");
    rv_format_int(scan_note + strlen(scan_note), 12, (int)stride, "");
    /* A shape the reader does not understand is left alone, never
     * dereferenced: the rows are compact records (observed stride 44) that
     * still carry the identifier at 0x14. */
    if (!entries || !count || count > 512 || stride < 0x18 || stride > 0x100)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *entry = entries + (size_t)i * stride;
        char *name = NativeString_GetUtf8((struct NativeString *)(void *)(entry + GameListEntry_identifier));
        if (i < 6) {
            memcpy(scan_note + strlen(scan_note), "|", 1);
            uint32_t room = (uint32_t)(sizeof scan_note - strlen(scan_note) - 1);
            uint32_t n = name ? strlen(name) : 0;
            if (n > room)
                n = room;
            memcpy(scan_note + strlen(scan_note), name ? name : "null", n);
            scan_note[strlen(scan_note)] = 0;
        }
        if (name && strcmp(name, id) == 0) {
            *out_row = i;
            return 1;
        }
    }
    return 0;
}

/* One launch attempt: 1 when the OS accepted it. */
static int attempt_launch(void)
{
    uint32_t row = 0;
    if (!row_of(pending_id, &row))
        return 0;
    uint8_t *svc = GamesService_Get();
    if (!svc)
        return 0;
    RV_FIELD(svc, GamesService_selected_index, uint32_t) = row;
    GamesService_RequestSelectedGameLaunch(svc);
    char line[24];
    memcpy(line, "launch row ", 11);
    rv_format_int(line + 11, 8, (int)row, "");
    note(line);
    pending_id[0] = 0;
    return 1;
}

static void arm_launch(const char *id)
{
    unsigned n = strlen(id);
    if (n >= sizeof pending_id)
        n = sizeof pending_id - 1;
    memcpy(pending_id, id, n);
    pending_id[n] = 0;
}

/* Read the request, if any, and arm the launch. The request is consumed on
 * read: its disappearance is the observable proof the module reached it. */
static void read_request(void)
{
    struct rv_file *file;
    if (rv_file_open(self, REQUEST_NAME, RV_FILE_READ, &file) != RV_OK)
        return;
    char id[ID_BYTES];
    uint32_t got = 0;
    rv_file_read(self, file, id, sizeof id - 1, &got);
    rv_file_close(self, file);
    rv_file_delete(self, REQUEST_NAME);
    id[got < sizeof id ? got : sizeof id - 1] = 0;
    char *end = id;
    while (*end && *end != '\n' && *end != '\r')
        end++;
    *end = 0;
    char *start = id;
    while (*start == ' ' || *start == '\t')
        start++;
    if (!*start || *start == '.' || *start == '/' || *start == '\\')
        return;
    note("read");
    arm_launch(start);
}

/* GamesService builds its list when the OS first needs it; building through
 * the hook chain keeps every other extension's scan in place, so the row this
 * launch looks for is the row the user would see. */
static uint32_t on_build_list(void *games, const void *next)
{
    uint32_t result = rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
    if (pending_id[0])
        attempt_launch();
    return result;
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_GamesService_BuildList_entry, on_build_list),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    read_request();
    return &extension;
}
