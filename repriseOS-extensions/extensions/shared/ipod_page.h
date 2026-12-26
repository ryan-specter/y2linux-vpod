/* SPDX-License-Identifier: GPL-3.0-only */

/* What the iPod's own pages have and a canvas screen lacks: the silver title bar with the
 * title on its left, and the bold type of their rows. */

#ifndef IPOD_PAGE_H
#define IPOD_PAGE_H
#include "rv_api.h"

/* Opens the canvas screen `name` under the silver bar, in place of a canvas's black one. */
void page_push(rv_extension_handle self, const char *name);

/* The page on top has another title now: its .title_text is asked again. */
void page_retitle(void);

/* The bold type of the rows' titles, and the larger one of the letter tray. */
enum page_type { PAGE_TITLE, PAGE_KEY, PAGE_TYPES };

/* Text in such a type, inside the draw callback of a screen that page_push opened: as
 * rv_gfx_text, rv_gfx_measure and rv_gfx_line_height, which have no name for these sizes. */
void page_text(enum page_type type, int x, int y, rv_color color, const char *text);
int page_measure(enum page_type type, const char *text);
int page_line_height(enum page_type type);

/* How many rows or letters a turn of the wheel moves, for RV_INPUT_WHEEL. The core counts a
 * step for every 4 of the wheel's 96 places, the iPod's lists for every 8, so a page would
 * jump by one or by two: here a slow turn moves one at a time, as in those lists. */
int page_steps(const struct rv_input *input);

/* The iPod draws only letters that it has made pictures of, and it makes them from the
 * texts it knows: its own, the library's and each extension's translations. A text from
 * elsewhere loses all others, "[Live]" its brackets for a start. So name every such text
 * before a page shows it, then call once with NULL: that makes what is missing. */
void page_letters(const char *text);

#endif
