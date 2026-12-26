/* SPDX-License-Identifier: GPL-3.0-only */

/* A list with the tall rows of the iPod's own Search results, for a canvas screen: a
 * 55 x 55 picture, a bold line and a grey one under it. The chosen row is blue from the
 * picture on, with the white arrow; a title too long for it slides past, and one in
 * another row ends in "...".
 *
 *     static struct tall_list list;
 *     open:   page_push(self, "songs");   (ipod_page.h)
 *     opened: tall_open(&list, self);
 *     draw:   tall_draw(&list, count, row, width, height);
 *     input:  if (tall_wheel(&list, count, input)) return 1;
 *     closed: tall_close(&list);
 */

#ifndef TALL_LIST_H
#define TALL_LIST_H
#include "rv_api.h"

/* The iPod's tiles for a row (osos 2.0.5), by picture id. */
enum { TALL_SEARCH = 0x0dad0728, TALL_SONG = 0x0dad0721, TALL_PLAYLIST = 0x0dad0726 };

struct tall_row {
    uint32_t picture;
    const char *title;
    const char *line;
    int done; /* a tick at the end instead of the arrow */
};

/* What row `index` shows. Called while drawing; the texts have to last until the next
 * call. */
typedef void (*tall_row_fn)(uint32_t index, struct tall_row *row);

struct tall_list {
    rv_extension_handle self;
    uint32_t row;    /* the chosen one */
    uint32_t first;  /* the one at the top */
    uint8_t covered; /* no row is chosen, as while the letter tray is open */
    struct rv_timer *slide;
    int16_t at, wide, wait;
};

/* The first row is chosen, at the top. */
void tall_open(struct tall_list *l, rv_extension_handle self);
void tall_close(struct tall_list *l);

/* Choose `row`, bring it into view and draw the canvas again. */
void tall_choose(struct tall_list *l, uint32_t row);

/* The wheel moves the choice, stopping at both ends. 1 when `input` was the wheel. */
int tall_wheel(struct tall_list *l, uint32_t count, const struct rv_input *input);

void tall_draw(struct tall_list *l, uint32_t count, tall_row_fn row, int width, int height);

#endif
