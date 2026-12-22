/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > YouTube Music, beside the Apps row. Sign in with Google's device
 * code, then browse the account's Liked Music or playlists. Choosing a track
 * queues it on the host; the library shows it after the next start, because
 * the iPod database owns its file while the firmware runs. */

#include "keyboard.h"
#include "radio.h"
#include "ytm_state.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

static rv_extension_handle self;
static struct ytm_model model;
static char queued_title[160];
static struct kb kb;

static const char *account_label(const struct rv_context *ctx);

/* The account is the player's, not this screen's: a sign-in made in Iridium's
 * YouTube Music counts here and the other way round. Ask each time the screen
 * opens, because it may have changed since. */
static void main_opened(const struct rv_context *ctx)
{
    (void)ctx;
    ytm_refresh_account(&model);
    rv_ui_refresh(self, NULL);
}

static void account_opened(const struct rv_context *ctx)
{
    (void)ctx;
    ytm_refresh_account(&model);
    rv_ui_refresh(self, "ytm-account");
}

static void auth_opened(const struct rv_context *ctx)
{
    (void)ctx;
    ytm_auth_begin(&model);
    rv_ui_refresh(self, "ytm-auth");
}

static void playlists_opened(const struct rv_context *ctx)
{
    (void)ctx;
    ytm_load_playlists(&model);
    rv_ui_refresh(self, "ytm-playlists");
}

static void tracks_opened(const struct rv_context *ctx)
{
    (void)ctx;
    rv_ui_refresh(self, "ytm-tracks");
}

static uint32_t main_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 4;
}

static const char *main_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    switch (index) {
    case 0:
        *detail = model.signed_in ? model.who : "Sign in";
        return "Account";
    case 1:
        /* Liked Music is the account's own list, so it needs a sign-in, as
         * Playlists does; a detail that repeats the label says nothing. */
        *detail = model.signed_in ? NULL : "Sign in first";
        return "Liked Music";
    case 2:
        *detail = model.signed_in ? NULL : "Sign in first";
        return "Playlists";
    case 3:
        *detail = NULL;
        return "Search";
    default:
        *detail = NULL;
        return "";
    }
}

static int main_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index == 0) {
        rv_ui_push(self, model.signed_in ? "ytm-account" : "ytm-auth", NULL);
        return 1;
    }
    if (index == 1) {
        ytm_load_liked(&model);
        rv_ui_push(self, "ytm-tracks", NULL);
        return 1;
    }
    if (index == 2) {
        rv_ui_push(self, "ytm-playlists", NULL);
        return 1;
    }
    if (index == 3) {
        kb_reset(&kb, 0);
        rv_ui_push(self, "ytm-search", NULL);
        return 1;
    }
    return 1;
}

static uint32_t account_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 2;
}

static const char *account_row(const struct rv_context *ctx, uint32_t index,
                               const char **detail)
{
    (void)ctx;
    if (index == 0) {
        *detail = model.who;
        return "Signed in";
    }
    *detail = NULL;
    return "Sign out";
}

static void sign_out(const struct rv_context *ctx)
{
    (void)ctx;
    ytm_logout(&model);
    rv_ui_pop(self);
    rv_ui_refresh(self, "youtube-music");
}

static int account_select(const struct rv_context *ctx, uint32_t index)
{
    if (index == 1)
        sign_out(ctx);
    return 1;
}

static uint32_t auth_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 2;
}

static const char *auth_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    if (index == 0) {
        *detail = model.verify_url;
        return model.code[0] ? model.code : "Starting...";
    }
    *detail = model.notice;
    return "Check sign-in";
}

static int auth_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index == 1) {
        ytm_auth_poll(&model);
        if (model.signed_in) {
            rv_ui_pop(self);
            rv_ui_refresh(self, "youtube-music");
            return 0;
        }
        rv_ui_refresh(self, "ytm-auth");
    }
    return 1;
}

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return model.count;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    if (index >= model.count) {
        *detail = NULL;
        return "";
    }
    *detail = model.items[index].detail;
    return model.items[index].title;
}

static int playlist_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index >= model.count)
        return 1;
    ytm_load_playlist(&model, model.items[index].id);
    rv_ui_push(self, "ytm-tracks", NULL);
    return 1;
}

static int track_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index >= model.count)
        return 1;
    if (ytm_download(&model, &model.items[index])) {
        radio_copy(queued_title, sizeof queued_title, model.items[index].title);
        rv_ui_push(self, "ytm-queued", NULL);
    } else {
        queued_title[0] = 0;
        rv_ui_push(self, "ytm-error", NULL);
    }
    return 1;
}

static void search_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    kb_draw(&kb, "Search YouTube Music", width, height);
}

static void search_done(void)
{
    char query[KB_MAX + 1];

    radio_copy(query, sizeof query, kb.text);
    kb_wipe(&kb);
    if (!query[0])
        return;
    ytm_search(&model, query);
    rv_ui_push(self, "ytm-tracks", NULL);
}

static int search_input(const struct rv_context *ctx, const struct rv_input *input)
{
    int r = kb_input(&kb, input);

    (void)ctx;
    if (r == KB_DONE) {
        rv_ui_pop(self);
        search_done();
        return 1;
    }
    if (r == KB_CHANGED)
        rv_ui_invalidate(self, NULL);
    return r != KB_IGNORED;
}

static void search_closed(const struct rv_context *ctx)
{
    (void)ctx;
    kb_wipe(&kb);
}

static int dialog_ok(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    (void)button;
    return 1;
}

/* The queued dialog names the track just queued, known only at run time. */
static const char *queued_detail(const struct rv_context *ctx)
{
    (void)ctx;
    return queued_title;
}

static const rv_text_id one_ok[] = {RV_TEXT(ok)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("youtube-music", RV_TEXT(youtube_music), main_count, main_row,
                           .dynamic.select = main_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL,
                           .opened = main_opened),
    RV_SCREEN_DYNAMIC_LIST("ytm-account", RV_TEXT(youtube_music), account_count, account_row,
                           .dynamic.select = account_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .opened = account_opened),
    RV_SCREEN_DYNAMIC_LIST("ytm-auth", RV_TEXT(sign_in), auth_count, auth_row,
                           .dynamic.select = auth_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .opened = auth_opened),
    RV_SCREEN_DYNAMIC_LIST("ytm-playlists", RV_TEXT(playlists), list_count, list_row,
                           .dynamic.select = playlist_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(no_playlists),
                           .opened = playlists_opened),
    RV_SCREEN_CANVAS("ytm-search", RV_TEXT(search), search_draw, search_input,
                     .closed = search_closed),
    RV_SCREEN_DYNAMIC_LIST("ytm-tracks", RV_TEXT(tracks), list_count, list_row,
                           .dynamic.select = track_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(no_tracks),
                           .opened = tracks_opened),
    RV_SCREEN_DIALOG("ytm-queued", RV_TEXT(youtube_music), RV_TEXT(download_queued), 0,
                     one_ok, dialog_ok, .dialog.detail_text = queued_detail),
    RV_SCREEN_DIALOG("ytm-error", RV_TEXT(youtube_music), RV_TEXT(download_failed), RV_TEXT(check_wifi),
                     one_ok, dialog_ok),
};

static const struct rv_menu_entry entries[] = {
    /* Apps is Apple's Games screen listing /Reprise/Apps packages; an
     * extension cannot add a row inside it, so the app sits directly under
     * Apps in Extras and never under Music. */
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES,
                  RV_ROW_PUSH(RV_TEXT(youtube_music), "youtube-music"),
                  .pane = RV_PANE(.caption_text = account_label,
                                  .bitmap = RV_BITMAP("apps"))),
};

static const char *account_label(const struct rv_context *ctx)
{
    (void)ctx;
    return model.signed_in ? model.who : "Not signed in";
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    ytm_init(&model);
    return &extension;
}
