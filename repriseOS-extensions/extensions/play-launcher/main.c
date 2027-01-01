/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's launch path. At boot (main module, trigger "always") this reads
 * the request file the vPod Play host staged in this extension's data folder
 * (/Reprise/Data/Extensions/play-launcher/request, one line: the game id as
 * the Games list spells it), finds that game in the built Games list, and
 * asks the OS to launch it exactly as if the user had selected it on the
 * Extras > Games screen. With no request file — any full vPod build, or a
 * Play build that only browses — the extension does nothing: the capability
 * gate is the staged request, never a firmware or build name.
 *
 * One shot: the request is deleted after the attempt, whichever way it went,
 * so a stale request can never re-launch on later boots. When the game is
 * missing from the list the guest simply stays where it is and the vPod Play
 * host notices its game never started. */

#include "rv_api.h"
#include "osos-2.0.5.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include <string.h>

#define REQUEST_NAME "request"
#define ID_BYTES 96

static rv_extension_handle self;

/* The Games list is embedded in the service at GamesService_list; its layout
 * comes from the symbols header (count at 0x4, element stride at 0x10,
 * capacity 0x14, comparator 0x24, owns_entries 0x28, struct 0x2c), which
 * leaves the entries pointer at 0x0. */
static int row_of(const char *id, uint32_t *out_row)
{
    uint8_t *svc = GamesService_Get();
    if (!svc)
        return 0;
    if (!RV_FIELD(svc, GamesService_list_built, uint32_t))
        if (!GamesService_BuildList(svc))
            return 0;
    uint8_t *list = svc + GamesService_list;
    uint32_t count = RV_FIELD(list, GameList_count, uint32_t);
    uint32_t stride = RV_FIELD(list, GameList_element_bytes, uint32_t);
    uint8_t *entries = *(uint8_t ***)list;
    /* A shape the reader does not understand is left alone, never dereferenced:
     * one GameListEntry is at least its last named field plus a word. */
    if (!entries || !count || count > 512 || stride < 0x30 || stride > 0x100)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *entry = entries + (size_t)i * stride;
        char *name = NativeString_GetUtf8((struct NativeString *)(void *)(entry + GameListEntry_identifier));
        if (name && strcmp(name, id) == 0) {
            *out_row = i;
            return 1;
        }
    }
    return 0;
}

static void launch_requested(void)
{
    struct rv_file *file;
    if (rv_file_open(self, REQUEST_NAME, RV_FILE_READ, &file) != RV_OK)
        return;
    char id[ID_BYTES];
    uint32_t got = 0;
    rv_file_read(self, file, id, sizeof id - 1, &got);
    rv_file_close(self, file);
    id[got < sizeof id ? got : sizeof id - 1] = 0;
    /* One line: trim the white space and stop at the first newline. */
    char *end = id;
    while (*end && *end != '\n' && *end != '\r')
        end++;
    *end = 0;
    char *start = id;
    while (*start == ' ' || *start == '\t')
        start++;
    if (!*start || *start == '.' || *start == '/' || *start == '\\') {
        rv_file_delete(self, REQUEST_NAME);
        return;
    }

    uint32_t row = 0;
    if (row_of(start, &row)) {
        uint8_t *svc = GamesService_Get();
        RV_FIELD(svc, GamesService_selected_index, uint32_t) = row;
        GamesService_RequestSelectedGameLaunch(svc);
    }
    /* Whatever happened, the request is spent: never re-launch on a later boot. */
    rv_file_delete(self, REQUEST_NAME);
}

/* GamesService builds its list when the OS first needs it; building through
 * the hook chain keeps every other extension's scan in place, so the row this
 * launch looks for is the row the user would see. */
static uint32_t on_build_list(void *games, const void *next)
{
    uint32_t result = rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
    launch_requested();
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
    return &extension;
}
