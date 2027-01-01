/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's launch path, from VPOD-33's request-file contract (vPod Play
 * Reborn variation, VPOD-66). The host stages one line in this extension's
 * data folder (/Reprise/Data/Extensions/play-launcher/request):
 *
 *   - a game id, as the Games list spells it: the game is launched at the
 *     first idle turn of the UI, exactly as if the user had selected it on
 *     Extras > Games;
 *   - "@games": the stock Games screen opens at boot, which the vPod Play
 *     host locks the user to;
 *   - no request file: nothing happens. The same extension image is inert in
 *     a full vPod.
 *
 * The request is one shot: it is read and deleted before anything is launched,
 * so a stale request can never re-launch on later boots, and a list build
 * triggered by the launch itself finds nothing left to consume. When the game
 * is missing from the list the guest simply stays where it is and the vPod
 * Play host notices its game never started. */

#include "rv_api.h"
#include "osos-2.0.5.h"
#include "rv_sites.h"
#include "rv_libc.h"
#include "rv_ui.h"

#define REQUEST_NAME "request"
#define ID_BYTES 96

static rv_extension_handle self;
static int idle_bound;
static int pending_games;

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
    uint8_t **entries = *(uint8_t ***)list;
    /* A shape the reader does not understand is left alone, never dereferenced. */
    if (!entries || !count || count > 512 || !stride || stride > 0x100)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *entry = (uint8_t *)entries + (size_t)i * stride;
        char *name = NativeString_GetUtf8((struct NativeString *)(void *)(entry + GameListEntry_identifier));
        if (name && strcmp(name, id) == 0) {
            *out_row = i;
            return 1;
        }
    }
    return 0;
}

/* Reads and spends the request file: a game id launches that game; "@games"
 * asks for the stock Games screen on the next idle UI turn. Called from the
 * BuildList hook and from the UI idle hook; whichever runs first spends the
 * request, the other finds none. */
static void consume_request(void)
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
    /* Spend it before acting: a list build during the launch must not see it. */
    rv_file_delete(self, REQUEST_NAME);
    if (start[0] == '@') {
        if (strcmp(start, "@games") == 0)
            pending_games = 1;
        return;
    }

    uint32_t row = 0;
    if (row_of(start, &row)) {
        uint8_t *svc = GamesService_Get();
        RV_FIELD(svc, GamesService_selected_index, uint32_t) = row;
        GamesService_RequestSelectedGameLaunch(svc);
    }
}

/* GamesService builds its list when the OS first needs it; building through
 * the hook chain keeps every other extension's scan in place, so the row this
 * launch looks for is the row the user would see. */
static uint32_t on_build_list(void *games, const void *next)
{
    uint32_t result = rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
    consume_request();
    return result;
}

static uint32_t on_idle(uint32_t wait, uint32_t quit, const void *next);
static const struct rv_hook idle_hook =
    RV_HOOK_FILTER(RV_SITE_UI_ProcessMessage_call, on_idle);

/* First idle turn of the UI message loop: the UI is up, so a request that no
 * list build has spent yet is honoured now (the game launches, or the Games
 * screen opens). One turn only: the hook unbinds itself. */
static uint32_t on_idle(uint32_t wait, uint32_t quit, const void *next)
{
    uint32_t handled = rv_hook_next(next, wait, quit, 0, 0, 0, 0);
    if (handled || !idle_bound)
        return handled;
    idle_bound = 0;
    rv_hook_unbind(self, &idle_hook);
    if (!pending_games)
        consume_request();
    if (pending_games) {
        pending_games = 0;
        rv_ui_push(self, "games", NULL);
    }
    return handled;
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_GamesService_BuildList_entry, on_build_list),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_STOCK("games", RV_TEXT(games), RV_STOCK_SCREEN_GAMES),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
    RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    pending_games = 0;
    idle_bound = rv_hook_bind(self, &idle_hook) == RV_OK;
    return &extension;
}
