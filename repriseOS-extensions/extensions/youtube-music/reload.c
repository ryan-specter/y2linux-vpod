/* SPDX-License-Identifier: GPL-3.0-only */

/* New songs into Music while the iPod runs on. Linux looks at the songs on the
 * card and makes the new library, with covers and playlists, as one file
 * (iridium-library beside). Only the iPod may write its drive now, so it puts
 * the parts in place here and then loads its library again, as after a sync.
 * Every part is written under a name of its own first, and the old files go when
 * all new ones are whole: a cable or an empty battery before that leaves the
 * library as it was, and Iridium adds the songs at the next start. */

#include "library.h"
#include "osos-2.0.5.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_libc.h"
#include "rv_ui.h"
#include "working.h"
#include "ytm_state.h"

enum {
    TURN_MS = 20,      /* between two turns of writing, for the screen */
    TURN_US = 80000,   /* how long one turn may take */
    LIST_BYTES = 4096, /* the text that opens Linux's file: a line for each part */
};

/* A line of that text: where the part goes, where it begins in Linux's file, and
 * its length. They come in the order pictures, their list, play counts, library. */
struct part {
    char path[96];
    uint32_t offset, bytes;
};

static rv_extension_handle self;
static uint8_t *news;        /* the caller's note that there are songs to add */
static struct rv_timer *writer;
static char *list;           /* the text, and after it room for LIBRARY_PIECE */
static const char *line;     /* the part under way; NULL when all are written */
static uint32_t copied, done, total; /* bytes: of this part, of all, in all */

static int read_part(struct part *part, const char *text)
{
    char number[12];

    if (!radio_field(text, 0, part->path, sizeof part->path) || part->path[0] != '/' ||
        !radio_field(text, 1, number, sizeof number))
        return 0;
    part->offset = ytm_count(number);
    if (part->offset < LIST_BYTES || !radio_field(text, 2, number, sizeof number))
        return 0;
    part->bytes = ytm_count(number);
    return part->bytes != 0;
}

/* The name under which `part` waits until all are whole. Pictures go into new
 * files always, NAME.ithmb, so they have theirs from the start. */
static const char *waiting(const struct part *part, char *path, uint32_t capacity)
{
    uint32_t end = radio_strlen(part->path);
    int picture = end > 6 && !memcmp(part->path + end - 6, ".ithmb", 6);

    rv_format(path, capacity, picture ? "%s" : "%s.new", part->path);
    return picture ? NULL : path;
}

static void stop(void)
{
    rv_timer_cancel(self, &writer);
    library_end(0);
    rv_free(self, list);
    list = NULL;
    line = NULL;
}

/* The way that always works: Iridium stops the iPod, adds the songs behind its
 * own page and starts it again. This page is up until then, with a full bar in
 * place of "Press Menu to cancel": there is nothing left to cancel. */
static void restart(void)
{
    char reply[16];

    stop();
    *news = 0;
    working_show(rv_text(self, RV_TEXT(update_restarts)), 1 << 10, 1 << 10); /* the bar counts KB */
    radio_call((enum radio_op)JOB_OP_RESTART, NULL, reply, sizeof reply);
}

/* All parts are on the card. The new files take the places of the old ones, and
 * the iPod loads its library, behind a page of its own that ends on the main
 * menu. What it counted is in the new files, so it must not write it again. */
static void put_in_place(void)
{
    char path[112];
    struct part part;

    for (const char *at = list; at; at = radio_line(at, 1))
        if (read_part(&part, at) && waiting(&part, path, sizeof path) &&
            !library_replace(path, part.path)) {
            restart();
            return;
        }
    stop();
    *news = 0;
    Preferences_ClearPlayCountsDirty(
        RV_FIELD(RV_FIELD(App, App_browser, void *), MediaBrowser_preferences, void *));
    if (rv_media_library_reload(self) != RV_OK)
        restart();
}

/* A turn of writing. */
static void write_on(void *arg)
{
    uint32_t start = Clock_GetMicroseconds();
    uint8_t *piece = (uint8_t *)list + LIST_BYTES;
    char path[112];
    struct part part;

    (void)arg;
    if (!working_open() || !library_ready()) {
        stop(); /* a computer has the drive, and may bring a library of its own */
        return;
    }
    while (line && Clock_GetMicroseconds() - start < TURN_US) {
        int ok = read_part(&part, line);

        if (ok && !copied) {
            waiting(&part, path, sizeof path);
            ok = library_begin(path);
        }
        uint32_t bytes = part.bytes - copied < LIBRARY_PIECE ? part.bytes - copied : LIBRARY_PIECE;
        ok = ok && job_read(working_job(), part.offset + copied, piece, bytes) &&
             library_write(piece, bytes);
        copied += bytes;
        done += bytes;
        if (ok && copied == part.bytes) {
            ok = library_end(1);
            copied = 0;
            line = radio_line(line, 1);
        }
        if (!ok) {
            restart();
            return;
        }
    }
    working_show(rv_text(self, RV_TEXT(updating_library)), done, total);
    if (!line)
        put_in_place();
}

/* Linux is ready. `text` names its file, or no file when nothing is to be added. */
static void made(int ok, char *text)
{
    char name[32];

    if (ok && !ytm_read_file(text, name, sizeof name, &total)) {
        working_close();
        *news = 0;
        return;
    }
    list = ok ? rv_alloc(self, LIST_BYTES + LIBRARY_PIECE) : NULL;
    if (!list || !job_read(working_job(), 0, list, LIST_BYTES)) {
        restart();
        return;
    }
    list[LIST_BYTES - 1] = 0;
    line = list;
    copied = done = 0;
    total -= LIST_BYTES;
    working_show(rv_text(self, RV_TEXT(updating_library)), 0, total);
    writer = rv_timer_start(self, TURN_MS, 1, write_on, NULL);
}

void library_update(rv_extension_handle handle, const char *page, uint8_t *songs)
{
    self = handle;
    news = songs;
    stop();
    /* What the iPod counted since the last time has to be on the card. (Closing a
     * file that was written puts all of the drive's cache there. FileVolume_Flush
     * is not for that: it waits until no file is open, and unmounts the drive.) */
    MediaPlayer_Stop(MediaPlayer_GetInstance());
    System_SaveAll(RV_FIELD(App, App_browser, void *));
    working_start(self, page, rv_text(self, RV_TEXT(update_library)),
                  rv_text(self, RV_TEXT(updating_library)), JOB_OP_LIBRARY, "", made);
}
