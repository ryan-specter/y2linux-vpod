/* SPDX-License-Identifier: GPL-3.0-only */

/* The iPod's own progress page, the one it shows while it syncs, around a job
 * (job.h): sync arrows that turn, one line of text, and a bar as soon as there
 * is a measure. Menu cancels. One page per extension is enough: declare it with
 * WORKING_PAGE among the screens and start work on it with working_start(). */

#ifndef WORKING_H
#define WORKING_H

#include "job.h"
#include "rv_api.h"

/* `cancel_text` is the small line under the first one until the bar takes its
 * place: RV_TEXT of "Press Menu to cancel." */
#define WORKING_PAGE(id_, cancel_text)                                                          \
    RV_SCREEN_PROGRESS(id_, RV_TEXT_MANIFEST_NAME, 0, cancel_text, working_bar,                 \
                       .title_text = working_title, .progress.message_text = working_message,   \
                       .progress.cancel = working_cancel, .closed = working_closed)

/* Open page `screen` titled `title`, and have Linux do `op` with `request`.
 * `doing` is the page's line until the program says what it does. When it has
 * ended, `done` gets 1 and the program's lines, or 0 and a sentence for the
 * owner. The page is still up then: done() closes it with working_close(), or
 * goes on with working_show(). It is not called after Menu. */
void working_start(rv_extension_handle self, const char *screen, const char *title,
                   const char *doing, int op, const char *request,
                   void (*done)(int ok, char *text));

/* What to do when the answer is that there is no internet: it leads the owner to
 * Wi-Fi and calls `again`, which does the same work once more. online_init()
 * sets it; without it, done() gets the sentence like any other. */
extern void (*working_offline)(void (*again)(void));

/* The page for work the extension does itself: its line, and how much of
 * `total` is done (0: no bar). Menu does nothing until working_close(). */
void working_show(const char *doing, uint32_t at, uint32_t total);

/* Close the page, and drop the job with what it fetched. */
void working_close(void);

/* 1 while the page is up. Something else can close it: a computer that was
 * connected and ejected ends every page. */
int working_open(void);

/* The job whose file a done() may read; it lives until the next start or
 * working_close(). */
const struct job *working_job(void);

/* What WORKING_PAGE hands to the page. */
const char *working_title(const struct rv_context *ctx);
const char *working_message(const struct rv_context *ctx);
void working_bar(const struct rv_context *ctx, uint32_t *value, uint32_t *maximum);
int working_cancel(const struct rv_context *ctx);
void working_closed(const struct rv_context *ctx);

#endif
