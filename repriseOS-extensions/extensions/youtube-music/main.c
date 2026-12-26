/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > YouTube Music. Linux on the Y2 has the account, searches and
 * downloads (iridium-youtube-ctl, which Iridium's own YouTube Music uses too),
 * and the iPod runs on while it works. These pages ask for that work, show how
 * far it is, and write a finished song, or a whole playlist one song after the
 * other, to the iPod's drive (library.c). New songs come into Music all at once,
 * when the person leaves YouTube Music.
 * docs/IRIDIUM-REPRISE-BRIDGE.md explains the way between the two. */

#include "keyboard.h"
#include "library.h"
#include "online.h"
#include "osos-2.0.5.h"
#include "playlist.h"
#include "rv_api.h"
#include "rv_libc.h"
#include "rv_media.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "working.h"
#include "ytm_state.h"

#define T(key) rv_text(self, RV_TEXT(key))

enum {
    TURN_MS = 20,         /* between two turns of work, for the wheel and the screen */
    TURN_US = 80000,      /* how long one turn may take */
    DRIVE_WAIT_MS = 60000, /* how long a song waits for a drive that is in use */
    REFUSED_MAX = 3,      /* songs in a row that fail before a playlist gives up */
    ASK_MS = 500,         /* how often the sign-in page looks */
};

static rv_extension_handle self;
static struct ytm ytm;
static struct kb kb;
static char heading[96]; /* the title of the list of songs */
static const struct ytm_playlist *from; /* the playlist these are of; NULL after a search */

static int same_text(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* ---- A dialog with one thing to say --------------------------------------- */

static char say_title[96], say_text[400];
static const char *say_more;

/* The first sentence of `text` in bold, and the others under it. */
static void say(const char *title, const char *text)
{
    rv_copy_utf8(say_title, sizeof say_title, title);
    rv_copy_utf8(say_text, sizeof say_text, text);
    say_more = "";
    for (char *at = say_text; *at; at++)
        if (at[0] == '.' && at[1] == ' ') {
            at[1] = 0;
            say_more = at + 2;
            break;
        }
    rv_ui_push(self, "ytm-say", NULL);
}

static const char *said_title(const struct rv_context *ctx) { (void)ctx; return say_title; }
static const char *said_text(const struct rv_context *ctx) { (void)ctx; return say_text; }
static const char *said_more(const struct rv_context *ctx) { (void)ctx; return say_more; }

/* ---- New songs into Music -------------------------------------------------- */

static uint8_t new_songs; /* some were written since the last update */
static struct rv_timer *updater;

static void update(void *arg)
{
    (void)arg;
    updater = NULL;
    if (library_ready()) /* else a computer has the drive: Iridium adds them at the next start */
        library_update(self, "ytm-update", &new_songs);
}

/* The iPod is still changing pages now, so a turn later. */
static void update_soon(void)
{
    if (!updater)
        updater = rv_timer_start(self, TURN_MS, 0, update, NULL);
}

static int add_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button)
        update_soon();
    return 1;
}

/* The iPod stops playing to load its library, so ask someone who is listening. */
static void ask_to_update(void *arg)
{
    updater = NULL;
    if (rv_player_playing())
        rv_ui_push(self, "ytm-add", NULL);
    else
        update(arg);
}

/* The first page has gone, so the person is leaving. */
static void main_closed(const struct rv_context *ctx)
{
    (void)ctx;
    if (new_songs && !updater)
        updater = rv_timer_start(self, TURN_MS, 0, ask_to_update, NULL);
}

/* ---- A song to the drive --------------------------------------------------- */

static char song_file[128]; /* its name in the folder SONGS */
static uint32_t song_bytes, copied, drive_wait;
static uint8_t *piece;
static struct rv_timer *copier;
static struct walk *walk; /* the playlist that is under way */

static void walk_goes_on(const char *why, int over);

/* A song is on the drive, or `why` says what kept it off. `over`: the next one
 * would fare no better. */
static void song_done(const char *why, int over)
{
    if (walk) {
        walk_goes_on(why, over);
        return;
    }
    working_close();
    if (why)
        say(working_title(NULL), why);
}

/* A turn of writing the song Linux has fetched to the iPod's drive. */
static void copy(void *arg)
{
    uint32_t start = Clock_GetMicroseconds();
    int read = 1, written = 1;
    char path[160];

    (void)arg;
    if (!working_open())
        song_bytes = 0; /* given up; the next page that opens is for another song */
    if (!library_ready()) {
        /* A computer has the drive: hands off until it is back. */
        if (song_bytes && (drive_wait += TURN_MS) >= DRIVE_WAIT_MS)
            song_done(T(drive_busy), 1);
        return;
    }
    if (song_bytes && !copied) {
        rv_format(path, sizeof path, "%s%s", SONGS, song_file);
        written = library_begin(path);
    }
    while (read && written && copied < song_bytes && Clock_GetMicroseconds() - start < TURN_US) {
        uint32_t bytes = song_bytes - copied < LIBRARY_PIECE ? song_bytes - copied : LIBRARY_PIECE;

        read = job_read(working_job(), copied, piece, bytes);
        written = read && library_write(piece, bytes);
        copied += bytes;
    }
    if (read && written && copied < song_bytes) {
        /* A playlist's page keeps its full bar for this last second of a song. */
        working_show(T(adding_song), walk ? song_bytes : copied, song_bytes);
        return;
    }
    rv_timer_cancel(self, &copier);
    rv_free(self, piece);
    piece = NULL;
    written = library_end(song_bytes && written);
    if (written)
        new_songs = 1;
    if (song_bytes)
        song_done(written ? NULL : read ? T(drive_full) : T(download_failed), read && !written);
}

/* The end of a download: the song's file waits with Linux, or `text` says why not. */
static void song_came(int ok, char *text)
{
    if (!ok) {
        song_done(text, 0);
    } else if (copier) { /* an earlier song still waits for the drive */
        song_done(T(drive_busy), 1);
    } else if (ytm_read_file(text, song_file, sizeof song_file, &song_bytes) &&
               (piece = rv_alloc(self, LIBRARY_PIECE)) != NULL) {
        copied = drive_wait = 0;
        working_show(T(adding_song), walk ? song_bytes : 0, song_bytes);
        copier = rv_timer_start(self, TURN_MS, 1, copy, NULL);
    } else {
        song_done(T(download_failed), 0);
    }
}

static void download(const char *page, const char *title, const struct ytm_song *song)
{
    char request[200];

    ytm_song_request(song, request, sizeof request);
    working_start(self, page, title, T(getting_ready), RADIO_OP_YTM_DOWNLOAD, request, song_came);
}

/* ---- A whole playlist ------------------------------------------------------ */

/* One song after the other, in the playlist's order. A song that is here from
 * an earlier time is passed over, so the same row also fetches what is new. */
struct walk {
    char rows[8192];   /* the piece of the list under way, as YouTube Music gave it */
    const char *next;  /* the next line of it; NULL at its end */
    char file[160];    /* the playlist file's name */
    char *list;        /* its text */
    struct ytm_song song;
    uint32_t seen;     /* songs of the list so far, this one too */
    uint32_t here;     /* of these, on the drive */
    uint32_t added;    /* of these, new */
    uint32_t refused;  /* failed in a row */
    char why[200];     /* the last failure */
    struct rv_timer *timer;
    void (*offline)(void (*again)(void)); /* working_offline, for afterwards */
};

/* Forget the walk. What it brought stays. */
static void walk_drop(void)
{
    if (!walk)
        return;
    working_offline = walk->offline;
    rv_timer_cancel(self, &walk->timer);
    rv_free(self, walk->list);
    rv_free(self, walk);
    walk = NULL;
}

/* The walk is over, and the playlist's page is up again. Say how it went, unless
 * all songs came. `all`: how many the playlist has, 0 when that is not known.
 * `why`: what ended the walk early, or NULL. */
static void walk_end(uint32_t all, const char *why)
{
    char text[400], reason[200];
    uint32_t here = walk->here, added = walk->added;

    rv_copy_utf8(reason, sizeof reason, why ? why : walk->why);
    walk_drop();
    working_close();
    if (all > here && here) {
        rv_format(text, sizeof text, T(some_added), here, all, reason);
        say(from->name, text);
    } else if (reason[0]) {
        say(from->name, reason);
    } else if (!added) {
        say(from->name, T(nothing_new));
    }
}

/* 1 when the playlist file has the song and the song's file is on the drive. */
static int walk_has_song(void)
{
    const char *path = walk->list;

    while ((path = playlist_find(path, walk->song.id)) != NULL)
        if (library_has(path))
            return 1;
    return 0;
}

static void rows_came(int ok, char *text);

/* Ask for the songs from the one after `seen` on. */
static void walk_load(void)
{
    char request[64];

    rv_format(request, sizeof request, "%s\t%lu", from->id, (unsigned long)(walk ? walk->seen : 0));
    working_start(self, "ytm-walk", from->name, T(loading_songs), RADIO_OP_YTM_PLAYLIST, request,
                  rows_came);
}

/* On to the next song that is not here. A turn at a time: a long playlist that
 * is here already takes a while to look through. */
static void walk_on(void *arg)
{
    uint32_t start = Clock_GetMicroseconds(), all = ytm_count(from->songs);
    char title[40];

    (void)arg;
    while (walk->next && Clock_GetMicroseconds() - start < TURN_US) {
        const char *line = walk->next;

        walk->next = radio_line(line, 1);
        if (!ytm_read_song(&walk->song, line))
            continue;
        walk->seen++;
        if (walk_has_song()) {
            walk->here++;
            continue;
        }
        rv_timer_cancel(self, &walk->timer);
        rv_format(title, sizeof title, walk->seen > all ? T(song_number) : T(song_number_of),
                  (unsigned)walk->seen, (unsigned)all);
        download("ytm-walk", title, &walk->song);
        rv_ui_redraw(self); /* the title of a page that is open already */
        return;
    }
    if (!walk->next) {
        rv_timer_cancel(self, &walk->timer);
        walk_load();
    }
}

static void walk_wait(void)
{
    if (!walk->timer)
        walk->timer = rv_timer_start(self, TURN_MS, 1, walk_on, NULL);
}

/* Write the playlist file again, with the song that has just come. */
static int walk_note_song(void)
{
    uint32_t room = radio_strlen(walk->list) + PLAYLIST_ENTRY;
    char *text;

    if (walk_has_song())
        return 1; /* its entry was there, only the file was missing */
    text = rv_alloc(self, room);
    if (!text)
        return 0;
    playlist_add(walk->list, from->name, &walk->song, song_file, text, room);
    if (!library_write_list(walk->file, text)) {
        library_write_list(walk->file, walk->list);
        rv_free(self, text);
        return 0;
    }
    rv_free(self, walk->list);
    walk->list = text;
    return 1;
}

static void walk_goes_on(const char *why, int over)
{
    if (!why) {
        walk->here++;
        walk->added++;
        walk->refused = 0;
        if (!walk_note_song()) {
            why = T(drive_full);
            over = 1;
        }
    } else {
        walk->refused++;
        rv_copy_utf8(walk->why, sizeof walk->why, why);
    }
    if (over || walk->refused == REFUSED_MAX)
        walk_end(ytm_count(from->songs), why);
    else
        walk_wait();
}

/* A piece of the list. No songs in it, or the same ones again from an Iridium
 * that cannot count on: that was all. */
static void rows_came(int ok, char *text)
{
    struct ytm_song first;

    if (!walk) {
        if (ok && library_ready() && (walk = rv_alloc(self, sizeof *walk)) != NULL) {
            walk->offline = working_offline;
            working_offline = NULL; /* from here on, no network is a reason to stop */
            playlist_name(from->name, walk->file, sizeof walk->file);
            walk->list = library_read_list(self, walk->file);
        }
        if (!walk || !walk->list) {
            walk_drop();
            working_close();
            say(from->name, ok ? T(drive_busy) : text);
            return;
        }
    } else if (!ok) {
        walk_end(ytm_count(from->songs), text);
        return;
    }
    if (!ytm_read_song(&first, text) || same_text(walk->rows, text)) {
        walk_end(walk->seen, NULL);
        return;
    }
    radio_copy(walk->rows, sizeof walk->rows, text);
    walk->next = walk->rows;
    walk_wait();
}

/* The song's name in the page's one line. */
static const char *walk_message(const struct rv_context *ctx)
{
    (void)ctx;
    return walk && walk->song.title[0] ? walk->song.title : T(loading_songs);
}

/* Menu: stop here. The song under way is dropped, those before it stay. */
static int walk_cancel(const struct rv_context *ctx)
{
    if (!walk)
        return working_cancel(ctx);
    walk_drop();
    working_close();
    return 0;
}

/* Something else closed the page, such as a computer on the USB port. */
static void walk_closed(const struct rv_context *ctx)
{
    int was_open = working_open();

    working_closed(ctx);
    if (was_open && !working_open())
        walk_drop();
}

/* ---- Lists ---------------------------------------------------------------- */

/* The songs of a playlist come after a row that fetches them all. */
static uint32_t song_count(const struct rv_context *ctx) { (void)ctx; return ytm.song_count + !!from; }
static uint32_t playlist_count(const struct rv_context *ctx) { (void)ctx; return ytm.playlist_count; }
static const char *songs_title(const struct rv_context *ctx) { (void)ctx; return heading; }

static const char *song_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    if (from && !index--) {
        *detail = from->songs;
        return T(download_playlist);
    }
    *detail = ytm.songs[index].artist;
    return ytm.songs[index].title;
}

static const char *playlist_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    *detail = ytm.playlists[index].songs;
    return ytm.playlists[index].name;
}

static int song_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (from && !index--)
        walk_load();
    else if (index < ytm.song_count)
        download("ytm-working", ytm.songs[index].title, &ytm.songs[index]);
    return 0;
}

static void songs_came(int ok, char *text)
{
    working_close();
    if (ok)
        ytm_read_songs(&ytm, text);
    if (ok && ytm.song_count)
        rv_ui_push(self, "ytm-songs", NULL);
    else
        say(working_title(NULL), ok ? T(no_songs) : text);
}

static int playlist_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index < ytm.playlist_count) {
        from = &ytm.playlists[index];
        rv_copy_utf8(heading, sizeof heading, from->name);
        working_start(self, "ytm-working", heading, T(loading_songs), RADIO_OP_YTM_PLAYLIST,
                      from->id, songs_came);
    }
    return 0;
}

static void playlists_came(int ok, char *text)
{
    working_close();
    if (ok) {
        ytm_read_playlists(&ytm, text);
        rv_ui_push(self, "ytm-playlists", NULL);
    } else {
        say(working_title(NULL), text);
    }
}

static void load_playlists(void)
{
    working_start(self, "ytm-working", T(playlists), T(loading_playlists), RADIO_OP_YTM_PLAYLISTS,
                  "", playlists_came);
}

/* ---- Search (iPod-Classic-style live results + dismissible tray) --------- */

static uint8_t tray_open;
static uint32_t result_sel;
static char searched_query[KB_MAX + 1];
static struct job live_search;
static struct rv_timer *live_debounce;
static struct rv_timer *live_poll;
static struct rv_timer *kb_slide;
static uint8_t live_busy;

static void live_stop(void)
{
    rv_timer_cancel(self, &live_debounce);
    rv_timer_cancel(self, &live_poll);
    job_stop(&live_search);
    live_busy = 0;
}

static void live_poll_tick(void *arg)
{
    static char reply[8192];

    (void)arg;
    if (!live_search.id[0]) {
        rv_timer_cancel(self, &live_poll);
        live_busy = 0;
        return;
    }
    if (job_look(&live_search, reply, sizeof reply))
        return;
    live_search.id[0] = 0;
    live_busy = 0;
    rv_timer_cancel(self, &live_poll);
    if (!radio_error_detail(reply, NULL, 0))
        ytm_read_songs(&ytm, reply);
    else
        ytm.song_count = 0;
    rv_ui_invalidate(self, NULL);
}

static void live_debounce_tick(void *arg)
{
    static char reply[256];

    (void)arg;
    rv_timer_cancel(self, &live_debounce);
    if (!kb.text[0]) {
        ytm.song_count = 0;
        searched_query[0] = 0;
        live_busy = 0;
        rv_ui_invalidate(self, NULL);
        return;
    }
    rv_copy_utf8(searched_query, sizeof searched_query, kb.text);
    if (job_start(&live_search, RADIO_OP_YTM_SEARCH, kb.text, reply, sizeof reply)) {
        live_busy = 1;
        rv_timer_cancel(self, &live_poll);
        live_poll = rv_timer_start(self, 200, 1, live_poll_tick, NULL);
    } else {
        live_busy = 0;
    }
    rv_ui_invalidate(self, NULL);
}

static void live_schedule(void)
{
    rv_timer_cancel(self, &live_debounce);
    rv_timer_cancel(self, &live_poll);
    job_stop(&live_search);
    if (!kb.text[0]) {
        ytm.song_count = 0;
        searched_query[0] = 0;
        live_busy = 0;
        return;
    }
    live_busy = 1;
    live_debounce = rv_timer_start(self, 450, 0, live_debounce_tick, NULL);
}

/* The tray's pop-up: kb_draw_tray slides it up while the frames last. */
static void kb_slide_tick(void *arg)
{
    (void)arg;
    kb_anim_advance(&kb);
    rv_ui_invalidate(self, NULL);
    if (!kb_animating(&kb))
        rv_timer_cancel(self, &kb_slide);
}

static void kb_slide_start(void)
{
    rv_timer_cancel(self, &kb_slide);
    kb_slide = rv_timer_start(self, KB_ANIM_STEP, 1, kb_slide_tick, NULL);
}

static void search_opened(const struct rv_context *ctx)
{
    (void)ctx;
    live_stop();
    kb_reset(&kb, 0);
    from = NULL;
    ytm.song_count = 0;
    searched_query[0] = 0;
    tray_open = 1;
    result_sel = 0;
    kb_slide_start();
}

static void search_closed(const struct rv_context *ctx)
{
    (void)ctx;
    rv_timer_cancel(self, &kb_slide);
    live_stop();
    kb_wipe(&kb);
}

static void open_search(void) { rv_ui_push(self, "ytm-search", NULL); }

static void search_draw(const struct rv_context *ctx, int width, int height)
{
    struct rv_rect all = { 0, 0, (int16_t)width, (int16_t)height };

    (void)ctx;
    rv_gfx_fill(&all, rv_gfx_color(RV_COLOR_BACKGROUND));
    if (tray_open) {
        const char *status = live_busy ? T(searching)
                           : !kb.text[0] ? T(search_prompt)
                           : ytm.song_count ? "{BACK}: browse results"
                           : T(no_songs);
        kb_head(KB_TILE_SEARCH, kb.text[0] ? kb.text : T(youtube_music), status, width);
        int y = 55;
        int limit = height - 80;
        for (uint32_t i = 0; i < ytm.song_count && y + RV_GFX_ROW_HEIGHT <= limit + 8; i++) {
            rv_gfx_row(y, width, ytm.songs[i].title, ytm.songs[i].artist, 0);
            y += RV_GFX_ROW_HEIGHT;
        }
        kb_draw_tray(&kb, width, height);
    } else {
        uint32_t total = 1u + ytm.song_count;
        uint32_t visible = (uint32_t)(height / RV_GFX_ROW_HEIGHT);
        uint32_t first = 0;
        char head[112];

        if (result_sel >= total) result_sel = total - 1u;
        if (result_sel >= visible) first = result_sel - visible + 1u;
        rv_format(head, sizeof head, "%s: %s", T(search), kb.text[0] ? kb.text : "...");
        for (uint32_t i = first; i < total && i < first + visible; i++) {
            int y = (int)(i - first) * RV_GFX_ROW_HEIGHT;
            int sel = i == result_sel;
            if (i == 0)
                rv_gfx_row(y, width, head, "Edit", sel);
            else
                rv_gfx_row(y, width, ytm.songs[i - 1u].title, ytm.songs[i - 1u].artist, sel);
        }
    }
}

/* Menu dismisses the keyboard tray into results browsing while the tray is
 * open and a query or results exist; a second Menu exits Search. */
static int search_input(const struct rv_context *ctx, const struct rv_input *input)
{
    (void)ctx;
    if (tray_open) {
        if (input->button == RV_BUTTON_MENU && input->kind == RV_INPUT_PRESS &&
            (kb.len > 0 || ytm.song_count > 0 || live_busy)) {
            tray_open = 0;
            rv_timer_cancel(self, &kb_slide);
            result_sel = ytm.song_count ? 1u : 0u;
            rv_ui_invalidate(self, NULL);
            return 1;
        }
        int prev_len = kb.len;
        int result = kb_input(&kb, input);
        if (result == KB_DONE && kb.text[0]) {
            live_stop();
            rv_copy_utf8(heading, sizeof heading, kb.text);
            if (!same_text(kb.text, searched_query) || !ytm.song_count) {
                working_start(self, "ytm-working", T(search), T(searching),
                              RADIO_OP_YTM_SEARCH, kb.text, songs_came);
            } else {
                tray_open = 0;
                result_sel = ytm.song_count ? 1u : 0u;
                rv_ui_invalidate(self, NULL);
            }
        } else if (result == KB_CHANGED) {
            if (kb.len != prev_len)
                live_schedule();
            rv_ui_invalidate(self, NULL);
        }
        return result != KB_IGNORED;
    }

    if (input->kind == RV_INPUT_WHEEL) {
        int32_t next = (int32_t)result_sel + input->delta;
        int32_t last = (int32_t)ytm.song_count;
        if (next < 0) next = 0;
        if (next > last) next = last;
        if ((uint32_t)next != result_sel) {
            result_sel = (uint32_t)next;
            rv_ui_invalidate(self, NULL);
        }
        return 1;
    }
    if (input->button == RV_BUTTON_CENTER && input->kind == RV_INPUT_PRESS) {
        if (result_sel == 0) {
            tray_open = 1;
            kb_appear(&kb);
            kb_slide_start();
            rv_ui_invalidate(self, NULL);
        } else if (result_sel - 1u < ytm.song_count) {
            song_select(ctx, result_sel - 1u);
        }
        return 1;
    }
    if (input->button == RV_BUTTON_MENU)
        return 0; /* pop back to YouTube Music menu */
    return 1;
}

/* ---- The account ---------------------------------------------------------- */

static struct job asking; /* asks Google whether the code was typed in */
static struct rv_timer *asker;
static uint32_t waited;
static uint8_t want_playlists; /* what to go on with once signed in */

/* The account belongs to the player: a sign-in made in Iridium counts here. */
static void read_account(void)
{
    char reply[256];

    radio_call(RADIO_OP_YTM_STATE, NULL, reply, sizeof reply);
    ytm_read_account(&ytm, reply);
}

static void ask(void *arg)
{
    static char reply[256];
    char text[200];

    (void)arg;
    if (!asking.id[0]) {
        waited += ASK_MS;
        if (waited >= ytm.wait_ms) {
            waited = 0;
            job_start(&asking, RADIO_OP_YTM_AUTH_POLL, "", reply, sizeof reply);
        }
        return;
    }
    if (job_look(&asking, reply, sizeof reply))
        return;
    asking.id[0] = 0;
    int state = ytm_read_poll(&ytm, reply);
    if (!state)
        return;
    rv_timer_cancel(self, &asker);
    rv_ui_pop(self);
    if (state > 0 && want_playlists) {
        load_playlists();
        return;
    }
    if (state > 0)
        rv_format(text, sizeof text, "%s %s", T(signed_in), ytm.who);
    else
        radio_error_detail(reply, text, sizeof text);
    rv_ui_refresh(self, NULL);
    say(T(sign_in), text);
}

static void sign_in_opened(const struct rv_context *ctx)
{
    (void)ctx;
    waited = 0;
    asker = rv_timer_start(self, ASK_MS, 1, ask, NULL);
}

static void sign_in_closed(const struct rv_context *ctx)
{
    (void)ctx;
    rv_timer_cancel(self, &asker);
    job_stop(&asking);
}

/* The code large in the middle, as a thing to copy; around it what to do. */
static void sign_in_draw(const struct rv_context *ctx, int width, int height)
{
    /* White, as every text on the About background. */
    rv_color white = rv_gfx_stock_text(0xffffffffu);
    struct rv_rect line = {.x = 0, .y = height / 2 - 78, .width = width, .height = 20};

    (void)ctx;
    rv_gfx_text_in(&line, RV_FONT_TEXT, white, T(sign_in_go_to), RV_ALIGN_CENTER);
    line.y += 22;
    rv_gfx_text_in(&line, RV_FONT_TITLE, white, ytm.address, RV_ALIGN_CENTER);
    line.y += 26;
    rv_gfx_text_in(&line, RV_FONT_TEXT, white, T(sign_in_type), RV_ALIGN_CENTER);
    line.y += 26;
    line.height = 34;
    rv_gfx_text_in(&line, RV_FONT_LARGE, white, ytm.code, RV_ALIGN_CENTER);
    line.y += 48;
    line.height = 20;
    rv_gfx_text_in(&line, RV_FONT_TEXT, white, T(sign_in_waiting), RV_ALIGN_CENTER);
}

static int sign_in_input(const struct rv_context *ctx, const struct rv_input *input)
{
    (void)ctx;
    (void)input;
    return 0;
}

static void code_came(int ok, char *text)
{
    working_close();
    if (ok && ytm_read_code(&ytm, text))
        rv_ui_push(self, "ytm-sign-in", NULL);
    else
        say(T(sign_in), ok ? T(no_code) : text);
}

static void sign_in(int playlists)
{
    want_playlists = (uint8_t)playlists;
    working_start(self, "ytm-working", T(sign_in), T(getting_code), RADIO_OP_YTM_AUTH_BEGIN, "",
                  code_came);
}

static int sign_out_chosen(const struct rv_context *ctx, uint32_t button)
{
    char reply[64];

    (void)ctx;
    if (button) {
        radio_call(RADIO_OP_YTM_LOGOUT, NULL, reply, sizeof reply);
        read_account();
        rv_ui_refresh(self, NULL);
    }
    return 1;
}

/* ---- The menu ------------------------------------------------------------- */

/* The rows of Iridium's YouTube Music, in its order. */
enum { SIGN_IN, SEARCH, PLAYLISTS, SIGN_OUT, UPDATE_LIBRARY };
static const uint8_t rows[2][4] = {
    {SIGN_IN, SEARCH, PLAYLISTS, UPDATE_LIBRARY},
    {SEARCH, PLAYLISTS, SIGN_OUT, UPDATE_LIBRARY},
};

static void main_opened(const struct rv_context *ctx)
{
    (void)ctx;
    read_account();
    rv_ui_refresh(self, NULL);
}

static uint32_t main_count(const struct rv_context *ctx) { (void)ctx; return RV_COUNT(rows[0]); }

static const char *main_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
    *detail = NULL;
    switch (rows[ytm.signed_in][index]) {
    case SIGN_IN: return T(sign_in);
    case SEARCH: return T(search);
    case PLAYLISTS: return T(playlists);
    case SIGN_OUT: *detail = ytm.who; return T(sign_out);
    default: return T(update_library);
    }
}

static int main_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    switch (rows[ytm.signed_in][index]) {
    case SIGN_IN: sign_in(0); break;
    case SEARCH: online_first(open_search); break;
    case PLAYLISTS:
        if (ytm.signed_in)
            load_playlists();
        else
            sign_in(1);
        break;
    case SIGN_OUT: rv_ui_push(self, "ytm-sign-out", NULL); break;
    default: ask_to_update(NULL);
    }
    return 0;
}

/* Beside the row in Extras. Asked for the first time when it is shown, not at
 * start-up, when the host may still be busy. */
static const char *account_caption(const struct rv_context *ctx)
{
    static uint8_t asked;

    (void)ctx;
    if (!asked) {
        asked = 1;
        read_account();
    }
    return ytm.signed_in ? ytm.who : T(not_signed_in);
}

static const rv_text_id ok_only[] = {RV_TEXT(ok)};
static const rv_text_id sign_out_buttons[] = {RV_TEXT_STOCK(cancel), RV_TEXT(sign_out)};
static const rv_text_id add_buttons[] = {RV_TEXT(later), RV_TEXT(add_now)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("youtube-music", RV_TEXT(youtube_music), main_count, main_row,
                           .dynamic.select = main_select, .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL, .opened = main_opened,
                           .closed = main_closed),
    RV_SCREEN_CANVAS("ytm-search", RV_TEXT(search), search_draw, search_input,
                     .opened = search_opened, .closed = search_closed),
    RV_SCREEN_DYNAMIC_LIST("ytm-playlists", RV_TEXT(playlists), playlist_count, playlist_row,
                           .dynamic.select = playlist_select, .dynamic.detail = RV_DETAIL_BESIDE),
    RV_SCREEN_DYNAMIC_LIST("ytm-songs", 0, song_count, song_row, .title_text = songs_title,
                           .dynamic.select = song_select, .dynamic.detail = RV_DETAIL_BELOW),
    RV_SCREEN_CANVAS("ytm-sign-in", RV_TEXT(sign_in), sign_in_draw, sign_in_input,
                     .canvas.background = RV_BACKGROUND_ABOUT, .opened = sign_in_opened,
                     .closed = sign_in_closed),
    WORKING_PAGE("ytm-working", RV_TEXT(menu_cancels)),
    RV_SCREEN_PROGRESS("ytm-walk", RV_TEXT_MANIFEST_NAME, 0, RV_TEXT(menu_stops), working_bar,
                       .title_text = working_title, .progress.message_text = walk_message,
                       .progress.cancel = walk_cancel, .closed = walk_closed),
    RV_SCREEN_DIALOG("ytm-say", RV_TEXT(youtube_music), 0, 0, ok_only, NULL,
                     .title_text = said_title, .dialog.message_text = said_text,
                     .dialog.detail_text = said_more),
    WORKING_PAGE("ytm-update", RV_TEXT(menu_cancels)),
    RV_SCREEN_DIALOG("ytm-add", RV_TEXT(youtube_music), RV_TEXT(add_question),
                     RV_TEXT(add_detail), add_buttons, add_chosen, .dialog.initial = 1),
    RV_SCREEN_DIALOG("ytm-sign-out", RV_TEXT(youtube_music), RV_TEXT(sign_out_question),
                     RV_TEXT(sign_out_detail), sign_out_buttons, sign_out_chosen),
    ONLINE_PAGES,
};

static const struct rv_menu_entry entries[] = {
    /* Apps is Apple's own Games screen, which takes no row of an extension, so
     * this goes under it in Extras. */
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(youtube_music), "youtube-music"),
                  .pane = RV_PANE(.caption_text = account_caption)),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    online_init(self);
    return &extension;
}
