/* SPDX-License-Identifier: GPL-3.0-only */

/* Host unit tests for y2-tvout item-ID filtering. */

#include "../tvout_filter.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    size_t count = 0;
    const uint32_t *ids = y2_tvout_hidden_ids(&count);

    assert(ids != NULL);
    assert(count == 5);
    assert(y2_tvout_hidden_ids(NULL) == ids);

    /* All 5 TV-out rows across Videos > Settings and Photos > Settings are hidden. */
    assert(y2_tvout_should_hide(0x0dad0827u) == 1); /* Videos > TV Out */
    assert(y2_tvout_should_hide(0x0dad0828u) == 1); /* Videos > TV Signal */
    assert(y2_tvout_should_hide(0x0dad0829u) == 1); /* Videos > TV Screen (WideScreenTV) */
    assert(y2_tvout_should_hide(0x0dad0a4du) == 1); /* Photos > TV Out */
    assert(y2_tvout_should_hide(0x0dad0a4eu) == 1); /* Photos > TV Signal */

    /* Non-TV rows in Videos > Settings and Photos > Settings stay visible. */
    assert(y2_tvout_should_hide(0x0dad082au) == 0); /* Videos > Fit to Screen (WideScreen) */
    assert(y2_tvout_should_hide(0x0dad082bu) == 0); /* Videos > Alternate Audio */
    assert(y2_tvout_should_hide(0x0dad082cu) == 0); /* Videos > Captions */
    assert(y2_tvout_should_hide(0x0dad082du) == 0); /* Videos > Subtitles */
    assert(y2_tvout_should_hide(0x0dad0a48u) == 0); /* Photos > Time Per Slide */
    assert(y2_tvout_should_hide(0x0dad0a49u) == 0); /* Photos > Transitions */
    assert(y2_tvout_should_hide(0x0dad0a4au) == 0); /* Photos > Repeat */
    assert(y2_tvout_should_hide(0x0dad0a4bu) == 0); /* Photos > Shuffle Photos */
    assert(y2_tvout_should_hide(0x0dad0a4cu) == 0); /* Photos > Transitions/other */
    assert(y2_tvout_should_hide(0x00000000u) == 0);
    assert(y2_tvout_should_hide(0xffffffffu) == 0);

    /* Filter semantics: clamped to 0 when enabled, pass-through when disabled. */
    for (size_t i = 0; i < count; i++) {
        assert(y2_tvout_filter_visible(ids[i], 0u, 1) == 0u);
        assert(y2_tvout_filter_visible(ids[i], 1u, 1) == 0u);
        assert(y2_tvout_filter_visible(ids[i], 42u, 1) == 0u);
        assert(y2_tvout_filter_visible(ids[i], 1u, 0) == 1u);
        assert(y2_tvout_filter_visible(ids[i], 0u, 0) == 0u);
    }

    /* Non-TV items normalize truthy values to 1 and preserve 0. */
    assert(y2_tvout_filter_visible(0x0dad082au, 1u, 1) == 1u);
    assert(y2_tvout_filter_visible(0x0dad082au, 5u, 1) == 1u);
    assert(y2_tvout_filter_visible(0x0dad082au, 0u, 1) == 0u);
    assert(y2_tvout_filter_visible(0x0dad082bu, 1u, 1) == 1u);
    assert(y2_tvout_filter_visible(0x0dad082cu, 1u, 1) == 1u);
    assert(y2_tvout_filter_visible(0x0dad082du, 1u, 1) == 1u);

    puts("test_tvout_filter: ok");
    return 0;
}
