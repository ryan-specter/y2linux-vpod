/* SPDX-License-Identifier: GPL-3.0-only */

/* Hide TV Out, TV Signal, and TV Screen rows under Videos > Settings and
 * Photos > Settings using only chained named core sites (zero raw slots).
 *
 * At RV_SITE_UI_LoadLayoutEvents_call (0x78bc5114), the MenuItem RB-tree at
 * [0x08ae03a0 + 0x10] has already been populated from every ITEM resource by
 * UI task startup, and MenuList_SetItemTable (0x08194d1c) has not yet built
 * the screen's visible list. Calling MenuItem_SetVisible(id, 0) there clears
 * MenuRow_visible (+0x64) in place, and RV_SITE_MenuItem_SetVisible_branch
 * (0x9c27e8b1) keeps any subsequent MenuItem_SetVisible call from showing
 * those five rows again. */

#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include "tvout_filter.h"

static uint8_t applied;
static uint8_t applying;
static uint8_t unloading;

/* Hide all five TV-out rows via MenuItem_SetVisible once the lookup tree is
 * populated. Guarded against re-entrancy because MenuItem_SetVisible emits
 * Property_ItemChanged notifications. */
static void apply_hide_once(void)
{
    size_t count = 0;
    const uint32_t *ids;
    int all_ok = 1;

    if (applied || applying || unloading)
        return;

    applying = 1;
    ids = y2_tvout_hidden_ids(&count);
    for (size_t i = 0; i < count; i++) {
        if (!MenuItem_SetVisible(ids[i], 0))
            all_ok = 0;
    }
    if (all_ok)
        applied = 1;
    applying = 0;
}

/* Chained filter on UI_LoadLayoutEvents_call (0x081d63f8). Runs Apple's event
 * loader first, then hides the TV-out rows before MenuList_SetItemTable runs. */
static uint32_t on_load_layout_events(void *layout, const void *next)
{
    uint32_t ret = rv_hook_next(next, (uint32_t)layout, 0, 0, 0, 0, 0);
    apply_hide_once();
    return ret;
}

/* Chained filter on MenuItem_SetVisible_branch (0x0827e3a8). Clamps visibility
 * to 0 for the five TV-out rows while passing all other items through. */
static uint32_t on_set_visible(uint32_t item_id, uint32_t visible, const void *next)
{
    uint32_t filtered = y2_tvout_filter_visible(item_id, visible, !unloading);
    return rv_hook_next(next, item_id, filtered, 0, 0, 0, 0);
}

/* Restore row visibility if the extension is unloaded at run time. */
static void on_unload(void)
{
    if (!applied)
        return;

    unloading = 1;
    size_t count = 0;
    const uint32_t *ids = y2_tvout_hidden_ids(&count);
    for (size_t i = 0; i < count; i++)
        MenuItem_SetVisible(ids[i], 1);
    applied = 0;
    unloading = 0;
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_UI_LoadLayoutEvents_call, on_load_layout_events),
    RV_HOOK_FILTER(RV_SITE_MenuItem_SetVisible_branch, on_set_visible),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
    .unload = on_unload,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    (void)handle;
    applied = 0;
    applying = 0;
    unloading = 0;
    return &extension;
}
