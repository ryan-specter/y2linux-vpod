/* SPDX-License-Identifier: GPL-3.0-only */

#include "app.h"
#include "host.h"
#include "library.h"
#include "reprise.h"
#include "rv_libc.h"
#include "rv_ui.h"

#define APP_ID "get-more"
#define APPS_FOLDER "/Reprise/Apps/" APP_ID "/"
#define GAMES_FOLDER "/Reprise/Games/" APP_ID "/"

enum { TRY_AGAIN_MS = 500 };

static rv_extension_handle self;

int extras_app_list_there(void)
{
    struct reprise_extension other;

    for (uint32_t i = 0; RV_OPTIONAL(reprise_extension, 0, i, &other); i++)
        if (!strcmp(other.id, "homebrew"))
            return other.state == REPRISE_EXTENSION_RUNNING;
    return 0;
}

/* Write one of the package files. Returns 1 when the drive has it. */
static int put(const char *path, const char *name)
{
    uint32_t bytes;
    void *data = rv_asset_load(self, name, &bytes);
    int ok;

    if (!data)
        return 0;
    ok = library_begin(path) && library_write(data, bytes);
    ok = library_end(ok);
    rv_free(self, data);
    return ok;
}

static int put_folder(const char *folder)
{
    char path[96];

    rv_format(path, sizeof path, "%sicon.raw.lcd5", folder);
    if (!put(path, "app-icon"))
        return 0;
    rv_format(path, sizeof path, "%sget-more.eapp", folder);
    if (!put(path, "app-program"))
        return 0;
    /* The manifest goes last: with it, the list shows the package. */
    rv_format(path, sizeof path, "%sManifest.plist", folder);
    return put(path, "app-manifest");
}

/* Retry until the drive is free, then write the package into both roots. A
 * single write failure makes the timer start again. */
static void put_package(void *arg)
{
    (void)arg;
    if (!library_ready() ||
        !put_folder(APPS_FOLDER) || !put_folder(GAMES_FOLDER))
        rv_timer_start(self, TRY_AGAIN_MS, 0, put_package, NULL);
}

void extras_app_start(rv_extension_handle handle)
{
    self = handle;
    if (!host_here())
        return;
    rv_timer_start(self, TRY_AGAIN_MS, 0, put_package, NULL);
}

