/* SPDX-License-Identifier: GPL-3.0-only */

/* Pure matching logic for hiding OSOS 2.0.5 TV-out settings rows. */

#include "tvout_filter.h"

static const uint32_t hidden_ids[] = {
    Y2_TVOUT_ITEM_VIDEO_TV_OUT,
    Y2_TVOUT_ITEM_VIDEO_TV_SIGNAL,
    Y2_TVOUT_ITEM_VIDEO_TV_SCREEN,
    Y2_TVOUT_ITEM_PHOTOS_TV_OUT,
    Y2_TVOUT_ITEM_PHOTOS_TV_SIGNAL,
};

const uint32_t *y2_tvout_hidden_ids(size_t *count)
{
    if (count)
        *count = sizeof hidden_ids / sizeof hidden_ids[0];
    return hidden_ids;
}

int y2_tvout_should_hide(uint32_t item_id)
{
    size_t n = sizeof hidden_ids / sizeof hidden_ids[0];
    for (size_t i = 0; i < n; i++) {
        if (hidden_ids[i] == item_id)
            return 1;
    }
    return 0;
}

uint32_t y2_tvout_filter_visible(uint32_t item_id, uint32_t requested, int enabled)
{
    if (enabled && y2_tvout_should_hide(item_id))
        return 0;
    return requested != 0 ? 1u : 0u;
}
