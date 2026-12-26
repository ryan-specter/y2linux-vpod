/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Native Rockbox 4.0 (ipod6g) YouTube Music plugin.
 *
 * Renders through Rockbox's themed UI primitives
 * (gui_synclist_*, do_menu, splash/splashf, gui_syncyesno_run) and the
 * theme-decorated Better Keyboard tray for searches, so every screen adopts
 * the owner's active theme.
 *
 * All network access, OAuth state (/data/iridium/youtube-auth.json) and
 * downloads execute on the Linux host over hypercall 0x101 operations 19..27
 * via ytm_model.c. Rockbox has the drive while it runs, so the plugin itself
 * writes what the host has fetched. */

#include "rb_api.h"
#include "rb_radio.h"
#include "ytm_model.h"
#include "better_keyboard.h"

/* Splash duration for user-readable notices and confirmations (2 seconds). */
#define YTM_SPLASH_TICKS (RB_HZ * 2)

/* Main menu row indices. */
enum main_row {
    MAIN_ROW_ACCOUNT   = 0,
    MAIN_ROW_LIKED     = 1,
    MAIN_ROW_PLAYLISTS = 2,
    MAIN_ROW_SEARCH    = 3,
    MAIN_ROW_COUNT     = 4,
};

/* Device-code sign-in screen row indices. */
enum auth_row {
    AUTH_ROW_CODE  = 0,
    AUTH_ROW_URL   = 1,
    AUTH_ROW_CHECK = 2,
    AUTH_ROW_NEW   = 3,
    AUTH_ROW_COUNT = 4,
};

/* Active YouTube Music model in .bss to keep the plugin stack small. */
static struct ytm_model g_ytm;

/* Cached playlist list in .bss so opening a playlist's tracks does not
 * overwrite the Playlists screen when the owner navigates back. */
static struct ytm_item g_playlists[YTM_MAX_ITEMS];
static uint32_t g_playlist_count;

/* Return 1 when `s` is NULL, empty, or contains only ASCII whitespace. */
static int is_blank(const char *s)
{
    uint32_t i = 0;

    if (!s)
        return 1;
    while (s[i]) {
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n')
            return 0;
        i++;
    }
    return 1;
}

/* Format one row of the main YouTube Music list for Rockbox's synclist. */
static const char *main_get_name(int selected_item, void *data,
                                 char *buffer, size_t buffer_len)
{
    (void)data;
    switch (selected_item) {
    case MAIN_ROW_ACCOUNT:
        if (g_ytm.signed_in)
            rb->snprintf(buffer, buffer_len, "Account: %s",
                         g_ytm.who[0] ? g_ytm.who : "YouTube Music");
        else
            rb->snprintf(buffer, buffer_len, "Account: Sign in");
        return buffer;
    case MAIN_ROW_LIKED:
        return g_ytm.signed_in ? "Liked Music" : "Liked Music (Sign in first)";
    case MAIN_ROW_PLAYLISTS:
        return g_ytm.signed_in ? "Playlists" : "Playlists (Sign in first)";
    case MAIN_ROW_SEARCH:
        return "Search";
    default:
        return "";
    }
}

/* Supply theme icons for each row of the main YouTube Music list. */
static enum rb_themable_icons main_get_icon(int selected_item, void *data)
{
    (void)data;
    switch (selected_item) {
    case MAIN_ROW_ACCOUNT:
        return RB_ICON_CONFIG;
    case MAIN_ROW_LIKED:
        return RB_ICON_AUDIO;
    case MAIN_ROW_PLAYLISTS:
        return RB_ICON_PLAYLIST;
    case MAIN_ROW_SEARCH:
        return RB_ICON_SUBMENU;
    default:
        return RB_ICON_NOICON;
    }
}

/* Format one row of the device-code Sign in list. */
static const char *auth_get_name(int selected_item, void *data,
                                 char *buffer, size_t buffer_len)
{
    (void)data;
    switch (selected_item) {
    case AUTH_ROW_CODE:
        rb->snprintf(buffer, buffer_len, "Code: %s",
                     g_ytm.code[0] ? g_ytm.code : "-");
        return buffer;
    case AUTH_ROW_URL:
        rb->snprintf(buffer, buffer_len, "Go to: %s",
                     g_ytm.verify_url[0] ? g_ytm.verify_url : "google.com/device");
        return buffer;
    case AUTH_ROW_CHECK:
        if (g_ytm.notice[0]) {
            rb->snprintf(buffer, buffer_len, "Check sign-in (%s)", g_ytm.notice);
            return buffer;
        }
        return "Check sign-in";
    case AUTH_ROW_NEW:
        return "New code";
    default:
        return "";
    }
}

/* Supply theme icons for each row of the Sign in list. */
static enum rb_themable_icons auth_get_icon(int selected_item, void *data)
{
    (void)data;
    switch (selected_item) {
    case AUTH_ROW_CHECK:
    case AUTH_ROW_NEW:
        return RB_ICON_CONFIG;
    default:
        return RB_ICON_NOICON;
    }
}

/* Format one row of the Playlists list as "<title> (<count>)" or "<title>". */
static const char *playlist_get_name(int selected_item, void *data,
                                     char *buffer, size_t buffer_len)
{
    (void)data;
    if (selected_item < 0 || (uint32_t)selected_item >= g_playlist_count)
        return "";
    ytm_format_playlist(&g_playlists[selected_item], buffer, (uint32_t)buffer_len);
    return buffer;
}

/* Supply the playlist theme icon for every row in the Playlists list. */
static enum rb_themable_icons playlist_get_icon(int selected_item, void *data)
{
    (void)selected_item;
    (void)data;
    return RB_ICON_PLAYLIST;
}

/* Format one row of the Track List as "<title> - <artist>" or "<title>". */
static const char *track_get_name(int selected_item, void *data,
                                  char *buffer, size_t buffer_len)
{
    (void)data;
    if (selected_item < 0 || (uint32_t)selected_item >= g_ytm.count)
        return "";
    ytm_format_track(&g_ytm.items[selected_item], buffer, (uint32_t)buffer_len);
    return buffer;
}

/* Supply the audio theme icon for every row in the Track List. */
static enum rb_themable_icons track_get_icon(int selected_item, void *data)
{
    (void)selected_item;
    (void)data;
    return RB_ICON_AUDIO;
}

/* Where downloaded songs go, in every firmware. */
#define SONG_FOLDER "/Music/YTMusic"

static struct ytm_song g_song;
static uint8_t g_slice[32768];

/* Show how far the host is, for a fifth of a second. Menu stops it, and so
 * does a computer on the USB port: that status goes to `ctx`. */
static int show_download(const struct rb_radio_job *job, void *ctx)
{
    enum rb_plugin_status *status = ctx;
    int percent = job->percent > 0 ? job->percent : 0, action;

    if (job->left > 0)
        rb->splash_progress(percent, 100, "Downloading: %d s left", job->left);
    else
        rb->splash_progress(percent, 100, "%s",
                            job->text[0] ? job->text : "Getting ready");
    action = rb->get_action(RB_CONTEXT_STD, RB_HZ / 5);
    *status = rb_check_sys_event(action);
    return *status == RB_PLUGIN_OK && action != RB_ACTION_STD_CANCEL;
}

/* Write the fetched song to the drive. One that is not whole is removed. */
static int save_song(const struct ytm_song *song)
{
    char path[sizeof SONG_FOLDER + sizeof song->name];
    uint32_t at = 0, part;
    int fd, ok;

    rb->mkdir("/Music"); /* an error when it is there already */
    rb->mkdir(SONG_FOLDER);
    rb->snprintf(path, sizeof path, SONG_FOLDER "/%s", song->name);
    rb->remove(path); /* a shorter song would keep the older one's end */
    fd = rb->creat(path, 0666);
    if (fd < 0)
        return 0;
    for (; at < song->bytes; at += part) {
        rb->splash_progress((int)(at >> 10), (int)(song->bytes >> 10),
                            "Adding to your iPod");
        part = song->bytes - at < sizeof g_slice ? song->bytes - at
                                                 : (uint32_t)sizeof g_slice;
        if (!rb_radio_job_read(&song->job, at, g_slice, part) ||
            rb->write(fd, g_slice, part) != (long)part)
            break;
    }
    ok = rb->close(fd) == 0 && at == song->bytes;
    if (!ok)
        rb->remove(path);
    rb->reload_directory();
    return ok;
}

/* Ask the owner to confirm, fetch `item` with its progress on screen, and put
 * it on the drive. Returns RB_PLUGIN_USB_CONNECTED if USB attaches meanwhile,
 * otherwise RB_PLUGIN_OK. */
static enum rb_plugin_status confirm_and_download(const struct ytm_item *item)
{
    char line0[YTM_TITLE_LEN + 24u];
    const char *lines[2];
    struct rb_text_message msg;
    enum rb_yesno_res yn;
    enum rb_plugin_status status = RB_PLUGIN_OK;

    rb->snprintf(line0, sizeof line0, "Download %s?", item->title);
    lines[0] = line0;
    lines[1] = "It goes to Music/YTMusic.";
    msg.message_lines = lines;
    msg.nb_lines = 2;

    yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
    if (yn == RB_YESNO_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (yn != RB_YESNO_YES)
        return RB_PLUGIN_OK;

    if (ytm_download(&g_ytm, item, &g_song, show_download, &status)) {
        int saved = save_song(&g_song);

        rb_radio_job_stop(&g_song.job);
        if (saved)
            rb->splashf(YTM_SPLASH_TICKS + RB_HZ, "%s is in Music/YTMusic.",
                        item->title);
        else
            rb->splash(YTM_SPLASH_TICKS, "There is not enough space for this song.");
    } else if (g_ytm.notice[0]) {
        rb->splash(YTM_SPLASH_TICKS + RB_HZ, g_ytm.notice);
    }
    return status;
}

/* Run the themed Track List screen over `g_ytm.items[0..g_ytm.count-1]`.
 * Selecting a track prompts to download it; Cancel returns to the
 * previous screen. Propagates USB and poweroff system events immediately. */
static enum rb_plugin_status run_tracks_screen(const char *title)
{
    struct rb_gui_synclist list;

    rb->gui_synclist_init(&list, track_get_name, NULL, false, 1, NULL);
    rb->gui_synclist_set_title(&list, (title && title[0]) ? title : "Search Results",
                               RB_ICON_AUDIO);
    rb->gui_synclist_set_icon_callback(&list, track_get_icon);
    rb->gui_synclist_set_nb_items(&list, (int)g_ytm.count);
    rb->gui_synclist_select_item(&list, 0);
    rb->gui_synclist_draw(&list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        enum rb_plugin_status st;

        if (rb->gui_synclist_do_button(&list, &action))
            continue;
        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_STD_OK) {
            int sel = rb->gui_synclist_get_sel_pos(&list);
            if (sel >= 0 && (uint32_t)sel < g_ytm.count) {
                st = confirm_and_download(&g_ytm.items[sel]);
                if (st != RB_PLUGIN_OK)
                    return st;
                rb->gui_synclist_draw(&list);
            }
            continue;
        }
        st = rb_check_sys_event(action);
        if (st != RB_PLUGIN_OK)
            return st;
    }
}

/* Run the signed-in Account menu via rb->do_menu with Refresh, Sign out
 * (behind a yes/no confirmation) and Back. */
static enum rb_plugin_status run_account_menu(void)
{
    int sel = 0;

    for (;;) {
        char header[YTM_WHO_LEN + 16u];
        const char *items[3];
        struct rb_menu_item_ex menu;
        struct rb_menu_callback_with_desc desc;
        int rc;

        rb->snprintf(header, sizeof header, "Signed in: %s",
                     g_ytm.who[0] ? g_ytm.who : "YouTube Music");
        items[0] = header;
        items[1] = "Sign out";
        items[2] = "Back";
        rb_init_stringlist_menu(&menu, &desc, "Account", items, 3u);

        rc = rb->do_menu(&menu, &sel, NULL, false);
        if (rc == RB_MENU_ATTACHED_USB)
            return RB_PLUGIN_USB_CONNECTED;
        if (rc < 0 || rc == 2)
            return RB_PLUGIN_OK;
        if (rc == 0) {
            rb->splashf(0, "Refreshing account...");
            if (!ytm_refresh_account(&g_ytm) && g_ytm.notice[0])
                rb->splash(YTM_SPLASH_TICKS, g_ytm.notice);
            if (!g_ytm.signed_in)
                return RB_PLUGIN_OK;
            continue;
        }
        if (rc == 1) {
            const char *lines[1];
            struct rb_text_message msg;
            enum rb_yesno_res yn;

            lines[0] = "Sign out of YouTube Music?";
            msg.message_lines = lines;
            msg.nb_lines = 1;
            yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
            if (yn == RB_YESNO_USB)
                return RB_PLUGIN_USB_CONNECTED;
            if (yn != RB_YESNO_YES)
                continue;

            rb->splashf(0, "Signing out...");
            if (ytm_logout(&g_ytm)) {
                rb->splash(YTM_SPLASH_TICKS, "Signed out");
                return RB_PLUGIN_OK;
            }
            rb->splash(YTM_SPLASH_TICKS,
                       g_ytm.notice[0] ? g_ytm.notice : "Sign-out failed");
        }
    }
}

/* Run the signed-out Device Auth screen: requests a user code via
 * RB_OP_YTM_AUTH_BEGIN, shows Code / Go to / Check sign-in / New code, and
 * polls RB_OP_YTM_AUTH_POLL until signed in or cancelled. */
static enum rb_plugin_status run_auth_screen(void)
{
    struct rb_gui_synclist list;

    rb->splashf(0, "Starting sign-in...");
    if (!ytm_auth_begin(&g_ytm) && g_ytm.notice[0])
        rb->splash(YTM_SPLASH_TICKS, g_ytm.notice);

    /* Enable scroll_all so long verification URLs remain readable on narrow
     * themes while selection rests on the primary action ("Check sign-in"). */
    rb->gui_synclist_init(&list, auth_get_name, NULL, true, 1, NULL);
    rb->gui_synclist_set_title(&list, "Sign in", RB_ICON_CONFIG);
    rb->gui_synclist_set_icon_callback(&list, auth_get_icon);
    rb->gui_synclist_set_nb_items(&list, AUTH_ROW_COUNT);
    rb->gui_synclist_select_item(&list, AUTH_ROW_CHECK);
    rb->gui_synclist_draw(&list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        enum rb_plugin_status st;

        if (rb->gui_synclist_do_button(&list, &action))
            continue;
        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_STD_OK) {
            int sel = rb->gui_synclist_get_sel_pos(&list);
            if (sel == AUTH_ROW_CHECK) {
                rb->splashf(0, "Checking sign-in...");
                if (ytm_auth_poll(&g_ytm)) {
                    rb->splashf(YTM_SPLASH_TICKS, "Signed in as %s", g_ytm.who);
                    return RB_PLUGIN_OK;
                }
                rb->gui_synclist_draw(&list);
            } else if (sel == AUTH_ROW_NEW) {
                rb->splashf(0, "Starting sign-in...");
                if (!ytm_auth_begin(&g_ytm) && g_ytm.notice[0])
                    rb->splash(YTM_SPLASH_TICKS, g_ytm.notice);
                rb->gui_synclist_select_item(&list, AUTH_ROW_CHECK);
                rb->gui_synclist_draw(&list);
            }
            continue;
        }
        st = rb_check_sys_event(action);
        if (st != RB_PLUGIN_OK)
            return st;
    }
}

/* Load and run the Playlists screen. Saves the playlist list into static
 * storage so opening a playlist's Track List preserves the playlists and the
 * cursor position on return. */
static enum rb_plugin_status run_playlists_screen(void)
{
    struct rb_gui_synclist list;

    rb->splashf(0, "Loading playlists...");
    ytm_load_playlists(&g_ytm);
    if (!g_ytm.count) {
        rb->splash(YTM_SPLASH_TICKS,
                   g_ytm.notice[0] ? g_ytm.notice : "No playlists");
        return RB_PLUGIN_OK;
    }

    g_playlist_count = g_ytm.count;
    rb->memcpy(g_playlists, g_ytm.items,
               (size_t)g_playlist_count * sizeof g_playlists[0]);

    rb->gui_synclist_init(&list, playlist_get_name, NULL, false, 1, NULL);
    rb->gui_synclist_set_title(&list, "Playlists", RB_ICON_PLAYLIST);
    rb->gui_synclist_set_icon_callback(&list, playlist_get_icon);
    rb->gui_synclist_set_nb_items(&list, (int)g_playlist_count);
    rb->gui_synclist_select_item(&list, 0);
    rb->gui_synclist_draw(&list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        enum rb_plugin_status st;

        if (rb->gui_synclist_do_button(&list, &action))
            continue;
        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_STD_OK) {
            int sel = rb->gui_synclist_get_sel_pos(&list);
            if (sel >= 0 && (uint32_t)sel < g_playlist_count) {
                rb->splashf(0, "Loading %s...", g_playlists[sel].title);
                ytm_load_playlist(&g_ytm, g_playlists[sel].id);
                if (!g_ytm.count) {
                    rb->splash(YTM_SPLASH_TICKS,
                               g_ytm.notice[0] ? g_ytm.notice : "Playlist is empty");
                } else {
                    st = run_tracks_screen(g_playlists[sel].title);
                    if (st != RB_PLUGIN_OK)
                        return st;
                }
                rb->gui_synclist_draw(&list);
            }
            continue;
        }
        st = rb_check_sys_event(action);
        if (st != RB_PLUGIN_OK)
            return st;
    }
}

/* Load Liked Music via RB_OP_YTM_LIKED and open the Track List screen. */
static enum rb_plugin_status run_liked_flow(void)
{
    rb->splashf(0, "Loading Liked Music...");
    ytm_load_liked(&g_ytm);
    if (!g_ytm.count) {
        rb->splash(YTM_SPLASH_TICKS,
                   g_ytm.notice[0] ? g_ytm.notice : "Liked Music is empty");
        return RB_PLUGIN_OK;
    }
    return run_tracks_screen("Liked Music");
}

/* Open Better Keyboard, run RB_OP_YTM_SEARCH on the entered query, and open
 * the Track List screen titled with the query. */
static enum rb_plugin_status run_search_flow(void)
{
    char query[128];

    query[0] = 0;
    if (bk_input(query, (int)sizeof query, NULL) < 0)
        return RB_PLUGIN_OK;
    if (is_blank(query))
        return RB_PLUGIN_OK;

    rb->splashf(0, "Searching...");
    ytm_search(&g_ytm, query);
    if (!g_ytm.count) {
        rb->splash(YTM_SPLASH_TICKS,
                   g_ytm.notice[0] ? g_ytm.notice : "No results");
        return RB_PLUGIN_OK;
    }
    return run_tracks_screen(query);
}

/* Plugin entry point called by rb_crt0.c after .bss zeroing and dcache flush.
 * Refreshes the shared host auth state so sign-ins from any front end apply
 * immediately, then runs the main themed YouTube Music screen. */
enum rb_plugin_status plugin_start(const void *parameter)
{
    struct rb_gui_synclist list;

    (void)parameter;
    ytm_init(&g_ytm);
    g_playlist_count = 0;

    if (!ytm_refresh_account(&g_ytm) && g_ytm.notice[0])
        rb->splash(YTM_SPLASH_TICKS, g_ytm.notice);

    rb->gui_synclist_init(&list, main_get_name, NULL, false, 1, NULL);
    rb->gui_synclist_set_title(&list, "YouTube Music", RB_ICON_AUDIO);
    rb->gui_synclist_set_icon_callback(&list, main_get_icon);
    rb->gui_synclist_set_nb_items(&list, MAIN_ROW_COUNT);
    rb->gui_synclist_select_item(&list, 0);
    rb->gui_synclist_draw(&list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        enum rb_plugin_status st;

        if (rb->gui_synclist_do_button(&list, &action))
            continue;
        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_STD_OK) {
            int sel = rb->gui_synclist_get_sel_pos(&list);
            if (sel == MAIN_ROW_ACCOUNT)
                st = g_ytm.signed_in ? run_account_menu() : run_auth_screen();
            else if (sel == MAIN_ROW_LIKED)
                st = run_liked_flow();
            else if (sel == MAIN_ROW_PLAYLISTS)
                st = run_playlists_screen();
            else if (sel == MAIN_ROW_SEARCH)
                st = run_search_flow();
            else
                st = RB_PLUGIN_OK;

            if (st != RB_PLUGIN_OK)
                return st;
            rb->gui_synclist_draw(&list);
            continue;
        }
        st = rb_check_sys_event(action);
        if (st != RB_PLUGIN_OK)
            return st;
    }
}
