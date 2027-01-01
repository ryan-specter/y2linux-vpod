/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's launch path. At boot (main module, trigger "always") this reads
 * the request file the vPod Play host staged in this extension's data folder
 * (/Reprise/Data/Extensions/play-launcher/request, one line: the game id as
 * the Games list spells it). When the OS builds the Games list, the hook only
 * marks that the list is live; a timer on the UI task then asks the OS to
 * launch the requested row from outside the BuildList call chain. Launching
 * inside that hook re-entered the Games app while it was still building its
 * list, which is what panicked the guest on Asphalt and other games.
 *
 * When the guest leaves a game the OS calls GamesService_ResetAfterGame; the
 * hook writes "exit" to the status file so the vPod Play host can stop the
 * guest and return to its own window.
 *
 * With no request file — any full vPod build, or a Play build that only
 * browses — the extension does nothing: the capability gate is the staged
 * request, never a firmware or build name.
 *
 * The request is consumed when it is read; every step is reported in the
 * status file, and the host re-stages a request whenever it wants one. */

#include "rv_api.h"
#include "rv_libc.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include "osos-2.0.5.h"
#include <stddef.h>

#define REQUEST_NAME "request"
#define ID_BYTES 96

static rv_extension_handle self;

/* One status line per step into the data folder; the host reads it from the
 * drive to see how far the launch got. */
static void note(const char *text)
{
    char line[96];
    memcpy(line, "v7 ", 3);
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

/* The Games list was built since the request was read. */
static int build_seen;

/* Attempts made so far (the list can still be filling when the first fires). */
static unsigned tries;

/* The Games list is embedded in the service at GamesService_list: a GameList
 * whose head is its vtable (+0x0), count at +0x4 and storage at +0x8. The
 * storage is an array of 4-byte pointers, one per GameListEntry, and an entry
 * carries its identifier NativeString at GameListEntry_identifier (0x14).
 * Read live on a RepriseOS 0.5.5 guest for a drive with two installed games:
 * Asphalt4/22020, Doom/reprise-doom, iPod Quiz/11004, Klondike/11010,
 * Vortex/12347 — the identifier is the folder or bundle id, the key the host
 * stages in the request file. */
static int row_of(const char *id, uint32_t *out_row)
{
    scan_note[0] = 0;
    uint8_t *svc = GamesService_Get();
    if (!svc) {
        memcpy(scan_note, "svc-null", 9);
        return 0;
    }
    uint8_t *list = svc + GamesService_list;
    uint32_t count = RV_FIELD(list, GameList_count, uint32_t);
    uint32_t stride = RV_FIELD(list, GameList_element_bytes, uint32_t);
    if (!count || !stride) {
        if (!GamesService_BuildList(svc)) {
            memcpy(scan_note, "build-failed", 13);
            return 0;
        }
        list = svc + GamesService_list;
        count = RV_FIELD(list, GameList_count, uint32_t);
        stride = RV_FIELD(list, GameList_element_bytes, uint32_t);
    }
    uint8_t *entries = *(uint8_t **)(void *)(list + GameList_storage);
    memcpy(scan_note, "list ", 5);
    scan_note[5] = 0;
    rv_format_int(scan_note + strlen(scan_note), 12, (int)count, " s");
    /* A shape the reader does not understand is left alone, never
     * dereferenced: the storage is a pointer array, one pointer per row. */
    if (!entries || !count || count > 512)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *entry = *(uint8_t **)(void *)(entries + (size_t)i * 4);
        if (!entry)
            continue;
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
    build_seen = 0;
    tries = 0;
    return 1;
}

static void launch_tick(void *arg)
{
    (void)arg;
    if (!pending_id[0] || !build_seen)
        return;
    tries++;
    if (attempt_launch())
        return;
    /* Row not there yet: try again a few times, still off the BuildList
     * call chain. The list scan note goes out so the host can see why. */
    note(scan_note[0] ? scan_note : "no-row");
    if (tries < 10)
        rv_timer_start(self, 400, 0, launch_tick, NULL);
}

static void arm_launch(const char *id)
{
    unsigned n = strlen(id);
    if (n >= sizeof pending_id)
        n = sizeof pending_id - 1;
    memcpy(pending_id, id, n);
    pending_id[n] = 0;
    build_seen = 0;
    tries = 0;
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

/* The Games list is live. Do not launch from inside BuildList: hand off to a
 * one-shot timer on the UI task, which runs after the Games app has finished
 * building and is safe to ask for a launch. */
static uint32_t on_build_list(void *games, const void *next)
{
    uint32_t result = rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
    if (pending_id[0] && !build_seen) {
        build_seen = 1;
        tries = 0;
        note("build");
        rv_timer_start(self, 120, 0, launch_tick, NULL);
    }
    return result;
}

/* The guest left a game: tell the host so it can stop the guest and return to
 * its own window. */
static uint32_t on_reset_after_game(void *games, const void *next)
{
    uint32_t result = rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
    note("exit");
    return result;
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_GamesService_BuildList_entry, on_build_list),
    RV_HOOK_FILTER(RV_SITE_GamesService_ResetAfterGame_entry, on_reset_after_game),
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
