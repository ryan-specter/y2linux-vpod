/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's launch and stop channel inside the RepriseOS guest.
 *
 * The host stages two signals in this extension's data folder
 * (/Reprise/Data/Extensions/play-launcher/):
 *
 *   request  one line: the game id as the Games list spells it. Read at boot
 *            (main module, trigger "always"); the host's own automation opens
 *            Extras > Games and picks the row.
 *   stop     written when the user leaves or changes the game; a timer on the
 *            UI task polls for it and stops the running title the way the
 *            Games app's own Quit does.
 *
 * Everything the guest does about a game is reported in `status` so the host
 * can follow: `requested <id>` when the signal was read, `stopped` after a
 * host stop, `exit` when the guest left a game (GamesService_ResetAfterGame).
 * With no request file — any full vPod build, or a Play build that only
 * browses — the module does nothing: the capability gate is the staged
 * signal, never a firmware or build name.
 *
 * The extension does not call RequestSelectedGameLaunch itself: measured on a
 * headless RepriseOS 0.5.5 guest it maps the game window, reports GAME_LIFE 1
 * and then falls back to the menu without a frame, because the Games screen
 * that owns the launch is not open. The host drives the menus instead. */

#include "rv_api.h"
#include "rv_libc.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include "osos-2.0.5.h"
#include <stddef.h>

#define REQUEST_NAME "request"
#define STOP_NAME "stop"
#define ID_BYTES 96

static rv_extension_handle self;

/* One status line per step into the data folder; the host reads it from the
 * drive to follow the guest. */
static void note(const char *text)
{
    char line[96];
    memcpy(line, "v8 ", 3);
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

/* Read the request, if any: the host's launch signal for this boot. The
 * request is consumed on read, so its disappearance is proof the module saw
 * it. */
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
    note("requested");
}

/* The host's stop signal: vPod Play writes `stop` when the user leaves the
 * game; the running title is stopped the way the Games app's Quit does, and
 * the guest then reports the exit through ResetAfterGame. */
static void stop_tick(void *arg)
{
    (void)arg;
    struct rv_file *file;
    if (rv_file_open(self, STOP_NAME, RV_FILE_READ, &file) != RV_OK)
        return;
    rv_file_close(self, file);
    rv_file_delete(self, STOP_NAME);
    uint8_t *svc = GamesService_Get();
    if (svc)
        GamesService_StopGame(svc);
    note("stopped");
}

/* The Games list is live. */
static uint32_t on_build_list(void *games, const void *next)
{
    return rv_hook_next(next, (uint32_t)games, 0, 0, 0, 0, 0);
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
    /* Armed here rather than from a hook: a timer started inside a hook
     * never fired (measured), the same call from module entry does. */
    rv_timer_start(self, 750, 1, stop_tick, NULL);
    return &extension;
}
