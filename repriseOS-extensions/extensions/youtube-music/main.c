/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > YouTube Music. Linux on the Y2 has the account, searches and
 * downloads (iridium-youtube-ctl, which Iridium's own YouTube Music uses too),
 * and the iPod runs on while it works. These pages ask for that work, show how
 * far it is, write a finished song to the iPod's drive (library.c) and have
 * Folder Sync add it to the library.
 * docs/IRIDIUM-REPRISE-BRIDGE.md explains the way between the two. */

#include "keyboard.h"
#include "library.h"
#include "online.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_libc.h"
#include "rv_media.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "working.h"
#include "ytm_state.h"

#define T(key) rv_text(self, RV_TEXT(key))

enum {
    SLICE = 32 * 1024,   /* of a song, for one write */
    COPY_MS = 20,        /* between two turns of writing, for the wheel and the screen */
    COPY_TURN_US = 80000, /* how long one turn may take */
    ASK_MS = 500,        /* how often the sign-in page looks */
};

static rv_extension_handle self;
static struct ytm ytm;
static struct kb kb;
static char heading[96]; /* the title of the list of songs */

/* ---- A dialog with one thing to say --------------------------------------- */

static char say_title[96], say_text[200];
static const char *say_more;

/* The first sentence of `text` in bold, and what to do about it under it. */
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

/* ---- Into the library ----------------------------------------------------- */

static char song_file[128];
static uint32_t song_bytes, copied;
static uint8_t *slice;
static struct rv_timer *copier;

/* Folder Sync stops the music, so ask first when some plays. */
static void add_songs(int asked)
{
    if (!library_ready()) {
        working_close();
        say(T(youtube_music), T(drive_busy));
    } else if (!asked && rv_player_playing()) {
        working_close();
        rv_ui_push(self, "ytm-add", NULL);
    } else if (!library_add_songs(self)) {
        working_close();
        rv_ui_push(self, "ytm-restart", NULL);
    }
    /* Else Folder Sync's page is over this one, and both go when it is done. */
}

static int add_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (!button)
        return 1;
    add_songs(1);
    return 0;
}

static int restart_chosen(const struct rv_context *ctx, uint32_t button)
{
    char reply[16];

    (void)ctx;
    if (button)
        radio_call((enum radio_op)JOB_OP_RESTART, NULL, reply, sizeof reply);
    return !button;
}

/* A turn of writing the song Linux has fetched to the iPod's drive. */
static void copy(void *arg)
{
    uint32_t start = Clock_GetMicroseconds();
    int written = 1, read = 1;

    (void)arg;
    if (working_open() && !library_ready())
        return; /* a computer has the drive: go on when it gives it back */
    if (!copied)
        written = working_open() && library_begin(song_file);
    while (written && read && copied < song_bytes && Clock_GetMicroseconds() - start < COPY_TURN_US) {
        uint32_t bytes = song_bytes - copied < SLICE ? song_bytes - copied : SLICE;

        read = job_read(working_job(), copied, slice, bytes);
        written = read && library_write(slice, bytes);
        copied += bytes;
    }
    if (written && copied < song_bytes && working_open()) {
        working_show(T(adding_song), copied, song_bytes);
        return;
    }
    rv_timer_cancel(self, &copier);
    library_end(written && copied >= song_bytes);
    rv_free(self, slice);
    slice = NULL;
    if (!working_open())
        return;
    if (written) {
        add_songs(0);
    } else {
        working_close();
        say(working_title(NULL), read ? T(drive_full) : T(download_failed));
    }
}

static void song_came(int ok, char *text)
{
    copied = 0;
    if (ok && ytm_read_file(text, song_file, sizeof song_file, &song_bytes) && !copier &&
        (slice = rv_alloc(self, SLICE)) != NULL) {
        working_show(T(adding_song), 0, song_bytes);
        copier = rv_timer_start(self, COPY_MS, 1, copy, NULL);
        return;
    }
    working_close();
    say(working_title(NULL), ok ? T(download_failed) : text);
}

/* ---- Lists ---------------------------------------------------------------- */

static uint32_t song_count(const struct rv_context *ctx) { (void)ctx; return ytm.song_count; }
static uint32_t playlist_count(const struct rv_context *ctx) { (void)ctx; return ytm.playlist_count; }
static const char *songs_title(const struct rv_context *ctx) { (void)ctx; return heading; }

static const char *song_row(const struct rv_context *ctx, uint32_t index, const char **detail)
{
    (void)ctx;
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
    char request[200];

    (void)ctx;
    if (index < ytm.song_count) {
        ytm_song_request(&ytm.songs[index], request, sizeof request);
        working_start(self, "ytm-working", ytm.songs[index].title, T(getting_ready),
                      RADIO_OP_YTM_DOWNLOAD, request, song_came);
    }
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
        rv_copy_utf8(heading, sizeof heading, ytm.playlists[index].name);
        working_start(self, "ytm-working", heading, T(loading_songs), RADIO_OP_YTM_PLAYLIST,
                      ytm.playlists[index].id, songs_came);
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

static int same_text(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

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
    default: add_songs(0);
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
static const rv_text_id add_buttons[] = {RV_TEXT_STOCK(later), RV_TEXT(add_now)};
static const rv_text_id restart_buttons[] = {RV_TEXT_STOCK(later), RV_TEXT(restart)};
static const rv_text_id sign_out_buttons[] = {RV_TEXT_STOCK(cancel), RV_TEXT(sign_out)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("youtube-music", RV_TEXT(youtube_music), main_count, main_row,
                           .dynamic.select = main_select, .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL, .opened = main_opened),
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
    RV_SCREEN_DIALOG("ytm-say", RV_TEXT(youtube_music), 0, 0, ok_only, NULL,
                     .title_text = said_title, .dialog.message_text = said_text,
                     .dialog.detail_text = said_more),
    RV_SCREEN_DIALOG("ytm-add", RV_TEXT(update_library), RV_TEXT(add_question), RV_TEXT(add_detail),
                     add_buttons, add_chosen, .dialog.initial = 1),
    RV_SCREEN_DIALOG("ytm-restart", RV_TEXT(update_library), RV_TEXT(restart_question),
                     RV_TEXT(restart_detail), restart_buttons, restart_chosen),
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
