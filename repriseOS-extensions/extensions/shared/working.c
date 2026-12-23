/* SPDX-License-Identifier: GPL-3.0-only */

#include "working.h"

enum { LOOK_MS = 250 }; /* the rate at which the page asks for its bar */

static rv_extension_handle owner;
static struct job job;
static struct rv_timer *timer;  /* looks at the job; NULL when none runs */
static void (*finished)(int ok, char *text);
static const char *where;       /* the page's id */
static char title[96], line[160];
static const char *doing;       /* the page's line while the job says nothing */
static uint32_t at, total;      /* the bar for the extension's own work */
/* Which opening of the page is up, 0 for none. The page's `closed` comes after
 * it has slid out, when the next one may be up already. */
static uintptr_t page, last_page;
/* A list of songs fills this. Static: an extension's stack is small. */
static char reply[8192];

static void end_job(void)
{
    rv_timer_cancel(owner, &timer);
    job_stop(&job);
}

/* The job has ended, or never started: `reply` says how. */
static void finish(void)
{
    int failed = radio_error_detail(reply, line, sizeof line);

    if (failed)
        radio_copy(reply, sizeof reply, line);
    finished(!failed, reply);
}

static void look(void *arg)
{
    (void)arg;
    if (job_look(&job, reply, sizeof reply)) {
        rv_ui_refresh(owner, where);
        return;
    }
    rv_timer_cancel(owner, &timer);
    finish();
}

void working_start(rv_extension_handle self, const char *screen, const char *page_title,
                   const char *text, int op, const char *request,
                   void (*done)(int ok, char *text))
{
    owner = self;
    where = screen;
    end_job();
    radio_copy(title, sizeof title, page_title);
    doing = text;
    finished = done;
    at = total = 0;
    if (!job_start(&job, op, request, reply, sizeof reply)) {
        finish();
        return;
    }
    timer = rv_timer_start(self, LOOK_MS, 1, look, NULL);
    if (page)
        return;
    page = ++last_page;
    if (rv_ui_push(self, screen, (void *)page) != RV_OK) {
        page = 0;
        end_job();
    }
}

void working_show(const char *text, uint32_t value, uint32_t maximum)
{
    doing = text;
    at = value;
    total = maximum;
    rv_ui_refresh(owner, where);
}

void working_close(void)
{
    end_job();
    if (page)
        rv_ui_pop(owner);
    page = 0;
}

int working_open(void)
{
    return page != 0;
}

const struct job *working_job(void)
{
    return &job;
}

const char *working_title(const struct rv_context *ctx)
{
    (void)ctx;
    return title;
}

const char *working_message(const struct rv_context *ctx)
{
    (void)ctx;
    if (!timer)
        return doing;
    job_line(&job, doing, line, sizeof line);
    return line;
}

/* In kilobytes, so that the page's own arithmetic has room for any size. */
void working_bar(const struct rv_context *ctx, uint32_t *value, uint32_t *maximum)
{
    (void)ctx;
    if (!timer) {
        *value = at >> 10;
        *maximum = total >> 10;
    } else if (job.total) {
        *value = job.done >> 10;
        *maximum = job.total >> 10;
    } else {
        *value = job.percent > 0 ? (uint32_t)job.percent : 0;
        *maximum = job.percent >= 0 ? 100 : 0;
    }
}

int working_cancel(const struct rv_context *ctx)
{
    (void)ctx;
    if (!timer)
        return 0;
    end_job();
    page = 0;
    return 1;
}

/* Something else closed the page, such as a computer on the USB port. */
void working_closed(const struct rv_context *ctx)
{
    if (!page || (uintptr_t)ctx->arg != page)
        return;
    end_job();
    page = 0;
}
