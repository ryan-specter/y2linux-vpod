/* SPDX-License-Identifier: GPL-3.0-only */

#include "app.h"
#include "apps_list.h"
#include "host.h"
#include "library.h"
#include "osos-2.0.5.h"
#include "reprise.h"
#include "rv_libc.h"
#include "rv_ui.h"

#define APP_ID "youtube-music" /* the package's folder, and the list screen it opens */
#define APP_FOLDER "/Reprise/Apps/" APP_ID "/"

enum { TRY_AGAIN_MS = 500 };
/* Writes the name that the iPod's tables of actions have for an event of a page
 * (name, controller, event); the name is a CppString. */
#define EVENT_NAME ((void (*)(char **, void *, void *))0x08291974)
/* An entry of Apple's list of games (list, index); NULL past the end. */
#define GAME_AT ((void *(*)(void *, int))0x083ccbe4)
/* Adds one to how often the game with this identifier was played (counts, identifier). */
#define COUNT_OPENING ((void (*)(void *, void *))0x081b2058)

/* GamesMenuController vtable slot for ScreenController_DispatchNamedEvent
 * (OSOS 2.0.5): swapped directly in DRAM so RepriseOS 0.5.5's 8 shared raw
 * hook slots stay free for other extensions and YouTube Music + Get More never
 * fall through to Apple's stock eApp loader when raw slots are saturated. */
#define GAMES_LIST_EVENT_SLOT 0x0899c8a8u
#define GAMES_LIST_EVENT_EXPECTED 0x0812a070u

static rv_extension_handle self;
static uint32_t (*orig_list_event)(void *, void *);
static uint32_t orig_list_word;
static int list_hook_installed;

int app_list_there(void)
{
    struct reprise_extension other;

    for (uint32_t i = 0; RV_OPTIONAL(reprise_extension, 0, i, &other); i++)
        if (!strcmp(other.id, "homebrew"))
            return other.state == REPRISE_EXTENSION_RUNNING;
    return 0;
}

/* Copy the asset `name` to the file `path`, unless it is there. 1 when it is. */
static int put(const char *path, const char *name)
{
    uint32_t bytes;
    void *data;
    int ok;

    if (library_has(path))
        return 1;
    data = rv_asset_load(self, name, &bytes);
    if (!data)
        return 0;
    ok = library_begin(path) && library_write(data, bytes);
    ok = library_end(ok);
    rv_free(self, data);
    return ok;
}

/* The manifest goes last: with it, the list shows the package. */
static void put_package(void *arg)
{
    (void)arg;
    if (!library_ready() || !put(APP_FOLDER "icon.raw.lcd5", "app-icon") ||
        !put(APP_FOLDER "youtube-music.eapp", "app-program") ||
        !put(APP_FOLDER "Manifest.plist", "app-manifest"))
        rv_timer_start(self, TRY_AGAIN_MS, 0, put_package, NULL);
}

void app_start(rv_extension_handle handle)
{
    self = handle;
    if (!host_here())
        return;
    rv_timer_start(self, TRY_AGAIN_MS, 0, put_package, NULL);
}

/* The identifier of the row that the list has chosen when this extension's
 * hook owns it (YouTube Music or Get More), else NULL. */
static void *chosen(const char **app_id)
{
    uint8_t *games = GamesService_Get();
    void *model = UI_GetSelectionModel(), *entry;
    const char *id;
    int row = (*(int (**)(void *))(*(uint8_t **)model + SelectionModel_current_index_method))(model);

    entry = row < 0 ? NULL : GAME_AT(games + GamesService_list, row);
    if (!entry)
        return NULL;
    id = NativeString_GetUtf8((struct NativeString *)((uint8_t *)entry +
                                                      GameListEntry_identifier));
    if (strcmp(id, APP_ID) && strcmp(id, APPS_LIST_ID_GET_MORE))
        return NULL;
    *app_id = id;
    return (uint8_t *)entry + GameListEntry_identifier;
}

static uint32_t app_on_list_event_impl(void *controller, void *event)
{
    const struct apps_list_service *service;
    const char *app_id = NULL;
    void *identifier;
    char *name;

    EVENT_NAME(&name, controller, event);
    identifier = strcmp(name, "list.chosen") ? NULL : chosen(&app_id);
    CppString_Destroy(&name);
    /* Apple's page for a game would come next, so the event ends here for this app. */
    if (!identifier)
        return orig_list_event ? orig_list_event(controller, event) : 0;
    if (!strcmp(app_id, APPS_LIST_ID_GET_MORE)) {
        service = rv_extension_service("extension-manager");
        if (service && service->open_get_more)
            service->open_get_more();
        return RV_OK;
    }
    if (!host_here())
        return rv_ui_push(self, "ytm-y2-only", NULL) == RV_OK;
    COUNT_OPENING((uint8_t *)GamesService_Get() + GamesService_play_counts, identifier);
    return rv_ui_push(self, APP_ID, NULL) == RV_OK;
}

/* ARM-mode vtable trampoline matching OSOS 2.0.5's ARM ScreenController ABI
 * (bit 0 clear like stock 0x0812a070), delegating to Thumb app_on_list_event_impl. */
__attribute__((target("arm"), noinline))
static uint32_t app_on_list_event_arm(void *controller, void *event)
{
    return app_on_list_event_impl(controller, event);
}

void app_install_list_hook(rv_extension_handle handle)
{
    volatile uint32_t *slot = (volatile uint32_t *)(uintptr_t)GAMES_LIST_EVENT_SLOT;
    uint32_t current;

    self = handle;
    if (list_hook_installed)
        return;
    __asm__ volatile("" : "+r"(slot));
    current = *slot;
    /* Guard against non-2.0.5 firmware: accept stock ScreenController_DispatchNamedEvent
     * or an already-chained DRAM handler/trampoline so an older extension cannot block us. */
    if (current != GAMES_LIST_EVENT_EXPECTED &&
        (current < 0x08000000u || current >= 0x10000000u || (current & 2u)))
        return;
    orig_list_word = current;
    orig_list_event = (uint32_t (*)(void *, void *))(uintptr_t)current;
    *slot = (uint32_t)(uintptr_t)&app_on_list_event_arm;
    list_hook_installed = 1;
}

void app_remove_list_hook(void)
{
    volatile uint32_t *slot = (volatile uint32_t *)(uintptr_t)GAMES_LIST_EVENT_SLOT;

    if (!list_hook_installed)
        return;
    __asm__ volatile("" : "+r"(slot));
    if (*slot == (uint32_t)(uintptr_t)&app_on_list_event_arm)
        *slot = orig_list_word;
    list_hook_installed = 0;
    orig_list_event = NULL;
    orig_list_word = 0;
}
