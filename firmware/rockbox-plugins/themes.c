/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Get Themes: native Rockbox 4.0 (ipod6g) add-on for iPod Classic themes.
 *
 * Plugins > Applications > Get Themes lists the theme site's iPod Classic
 * themes (50 at a time), shows each theme's picture, name, author, licence,
 * version and description, and installs it under /.rockbox. A theme never
 * replaces a different file that is already there; an identical file is left
 * as it is. After install it can make the theme the one Rockbox loads at the
 * next start (the previous config is kept as config.cfg.before-iridium-theme).
 *
 * Every screen is drawn with Rockbox's own colours and current font, so the
 * add-on follows the owner's theme. The Linux side does the network work:
 * /usr/bin/iridium-themes over hypercall 0x101 operations 42..45
 * (themes_model.c, docs/ROCKBOX-THEMES.md). */

#include "rb_api.h"
#include "rb_radio.h"
#include "themes_model.h"

#define THEME_SPLASH_TICKS (RB_HZ * 2)
#define THEME_ROW_MAX      128

static struct theme_model g_model;
static struct theme_info g_info;
static struct theme_file g_file;
static struct theme_install_result g_res;
static uint8_t g_preview[THEME_PREVIEW_BYTES];
static int g_have_preview;

/* One list page: optional Previous row, themes, optional Next row. */
static int page_prev, page_next;

static int row_count(void)
{
    return (page_prev ? 1 : 0) + (int)g_model.count + (page_next ? 1 : 0);
}

static int theme_at(int row)
{
    int idx = row - (page_prev ? 1 : 0);

    if (idx < 0 || (uint32_t)idx >= g_model.count)
        return -1;
    return idx;
}

static const char *row_name(int selected_item, void *data,
                            char *buffer, size_t buffer_len)
{
    int idx;

    (void)data;
    if (page_prev && selected_item == 0)
        return "Previous 50 themes";
    if (page_next && selected_item == row_count() - 1)
        return "More themes (next 50)";
    idx = theme_at(selected_item);
    if (idx < 0)
        return "";
    if (g_model.items[idx].author[0])
        rb->snprintf(buffer, buffer_len, "%s - %s",
                     g_model.items[idx].name, g_model.items[idx].author);
    else
        rb->snprintf(buffer, buffer_len, "%s", g_model.items[idx].name);
    return buffer;
}

static enum rb_themable_icons row_icon(int selected_item, void *data)
{
    (void)data;
    if ((page_prev && selected_item == 0) ||
        (page_next && selected_item == row_count() - 1))
        return RB_ICON_SUBMENU;
    return RB_ICON_PLUGIN;
}

/* Show how far a host job is, for a fifth of a second. Returns 0 after
 * Cancel (the model then stops the job); updates *status on USB/power. */
static int show_job(const struct rb_radio_job *job, void *ctx)
{
    enum rb_plugin_status *status = ctx;
    int percent = job->percent > 0 ? job->percent : 0, action;

    if (job->left > 0)
        rb->splash_progress(percent, 100, "%d s left", job->left);
    else
        rb->splash_progress(percent, 100, "%s",
                            job->text[0] ? job->text : "Getting ready");
    action = rb->get_action(RB_CONTEXT_STD, RB_HZ / 5);
    *status = rb_check_sys_event(action);
    return *status == RB_PLUGIN_OK && action != RB_ACTION_STD_CANCEL;
}

/* Runs of set bits in one row of the 1-bit picture, drawn in `fg`.
 * `shift` is 0 for the full 320x240 picture, 2 for an 80x60 thumbnail:
 * one sample every (1 << shift) pixels, without a runtime division. */
static void draw_preview(const uint8_t *bits, int x0, int y0, int shift)
{
    int dw = THEME_PREVIEW_W >> shift, dh = THEME_PREVIEW_H >> shift;
    int dx, dy;

    for (dy = 0; dy < dh; dy++) {
        int sy = dy << shift, run = -1;

        for (dx = 0; dx <= dw; dx++) {
            int on = 0;

            if (dx < dw) {
                int bit = sy * THEME_PREVIEW_W + (dx << shift);
                on = (bits[bit >> 3] >> (7 - (bit & 7))) & 1;
            }
            if (on && run < 0)
                run = dx;
            else if (!on && run >= 0) {
                rb->lcd_fillrect(x0 + run, y0 + dy, dx - run, 1);
                run = -1;
            }
        }
    }
}

/* Greedy word wrap into `lines` (each at most `cap`-1 chars), measured in
 * the current Rockbox font against `width` pixels. Returns the line count. */
static char wrap_buf[12][52];
static int wrap_count;

static void wrap_text(const char *text, int width, int max_lines)
{
    char word[52], cur[52];
    int cur_len = 0, word_len = 0, n = 0, i;
    const char *p = text ? text : "";

    wrap_count = 0;
    for (;;) {
        int w = 0, cw = 0, h = 0;
        char cand[110];

        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p || *p == '\n') {
            if (cur_len) {
                for (i = 0; i < cur_len && i < 51; i++)
                    wrap_buf[n][i] = cur[i];
                wrap_buf[n][cur_len < 51 ? cur_len : 51] = 0;
                n++;
            }
            cur_len = word_len = 0;
            if (!*p)
                break;
            p++;
            if (n >= max_lines)
                break;
            continue;
        }
        word_len = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') {
            if (word_len < 51)
                word[word_len++] = *p;
            p++;
        }
        word[word_len] = 0;
        if (word_len == 0)
            continue;
        cand[0] = 0;
        if (cur_len) {
            for (i = 0; i < cur_len; i++)
                cand[cw++] = cur[i];
            cand[cw++] = ' ';
        }
        for (i = 0; i < word_len; i++)
            cand[cw++] = word[i];
        cand[cw] = 0;
        rb->lcd_getstringsize((const unsigned char *)cand, &w, &h);
        if (cur_len && w > width) {
            for (i = 0; i < cur_len && i < 51; i++)
                wrap_buf[n][i] = cur[i];
            wrap_buf[n][cur_len < 51 ? cur_len : 51] = 0;
            n++;
            if (n >= max_lines)
                break;
            cur_len = 0;
        }
        for (i = 0; i < word_len && i < 51; i++)
            cur[i] = word[i];
        cur_len = word_len;
        cur[word_len < 51 ? word_len : 51] = 0;
    }
    if (cur_len && n < max_lines) {
        for (i = 0; i < cur_len && i < 51; i++)
            wrap_buf[n][i] = cur[i];
        wrap_buf[n][cur_len < 51 ? cur_len : 51] = 0;
        n++;
    }
    wrap_count = n;
}

/* Draw the details page: theme text on the theme's colours and font, a
 * thumbnail when the picture is there, or the full picture when pic_mode. */
static void draw_details(int pic_mode)
{
    unsigned fg = rb->lcd_get_foreground(), bg = rb->lcd_get_background();
    char line[160];
    int tw = 0, th = 0, y, i;

    rb->lcd_clear_display();
    if (pic_mode && g_have_preview) {
        rb->lcd_set_foreground(fg);
        draw_preview(g_preview, 0, 0, 0);
        rb->lcd_set_foreground(fg);
        rb->lcd_set_background(bg);
        return;
    }

    rb->lcd_getstringsize((const unsigned char *)"Ag", &tw, &th);
    if (th < 4)
        th = 8;
    y = 4;
    rb->lcd_putsxy(6, y, (const unsigned char *)(g_info.name[0] ? g_info.name : "Theme"));
    y += th + 2;
    rb->snprintf(line, sizeof line, "by %s", g_info.author[0] ? g_info.author : "Unknown");
    rb->lcd_putsxy(6, y, (const unsigned char *)line);
    y += th + 1;
    line[0] = 0;
    if (g_info.licence[0] && g_info.licence[0] != '-') {
        rb_str_copy(line, (uint32_t)sizeof line, g_info.licence);
        rb_str_add(line, (uint32_t)sizeof line, "  ");
    }
    if (g_info.version[0] && g_info.version[0] != '-')
        rb_str_add(line, (uint32_t)sizeof line, g_info.version);
    if (g_info.size_text[0]) {
        rb_str_add(line, (uint32_t)sizeof line, "  ");
        rb_str_add(line, (uint32_t)sizeof line, g_info.size_text);
        rb_str_add(line, (uint32_t)sizeof line, " B");
    }
    if (line[0])
        rb->lcd_putsxy(6, y, (const unsigned char *)line);
    y += th + 4;

    if (g_have_preview) {
        int px = 320 - 82, py = 4;
        rb->lcd_fillrect(px - 1, py - 1, 82, 62);
        rb->lcd_set_foreground(bg);
        rb->lcd_fillrect(px, py, 80, 60);
        rb->lcd_set_foreground(fg);
        draw_preview(g_preview, px, py, 2);
        rb->lcd_set_foreground(fg);
        rb->lcd_set_background(bg);
    }

    {
        int lh = th + 1, max_lines = 0, yy;

        for (yy = y; yy + th <= 226 && max_lines < 12; yy += lh)
            max_lines++;
        if (max_lines < 1)
            max_lines = 1;
        wrap_text(g_info.description, 320 - 12, max_lines);
        for (i = 0; i < wrap_count; i++) {
            rb->lcd_putsxy(6, y + i * lh, (const unsigned char *)wrap_buf[i]);
        }
    }

    rb->snprintf(line, sizeof line, "%s", g_have_preview
                 ? "OK Install  Next Picture  Menu Back"
                 : "OK Install  Menu Back");
    rb->lcd_getstringsize((const unsigned char *)line, &tw, &th);
    if (tw > 310)
        rb_str_copy(line, (uint32_t)sizeof line, g_have_preview ? "OK  Next  Menu" : "OK  Menu");
    rb->lcd_putsxy(6, 228, (const unsigned char *)line);
    rb->lcd_update();
    rb->lcd_set_foreground(fg);
    rb->lcd_set_background(bg);
}

/* Install the selected theme from a finished theme_get job and offer to make
 * it the theme Rockbox starts with. Returns USB/power status or OK. */
static enum rb_plugin_status finish_install(const char *id)
{
    enum rb_plugin_status status = RB_PLUGIN_OK;
    char line0[THEME_NAME_LEN + 24u];
    const char *lines[2];
    struct rb_text_message msg;
    enum rb_yesno_res yn;
    int installed;

    if (!theme_install(&g_model, id, &g_file, &g_res)) {
        rb->splash(THEME_SPLASH_TICKS, g_model.notice[0] ? g_model.notice
                                                        : "Some files could not be saved.");
        rb_radio_job_stop(&g_file.job);
        return RB_PLUGIN_OK;
    }
    if (g_res.kept)
        rb->splashf(THEME_SPLASH_TICKS + RB_HZ,
                    "Installed %s. Kept %d existing file(s).",
                    g_info.name[0] ? g_info.name : "the theme", (int)g_res.kept);
    else
        rb->splashf(THEME_SPLASH_TICKS + RB_HZ,
                    "Installed %s.", g_info.name[0] ? g_info.name : "the theme");

    if (g_res.have_cfg) {
        rb->snprintf(line0, sizeof line0, "Make %s your theme?",
                     g_info.name[0] ? g_info.name : "this theme");
        lines[0] = line0;
        lines[1] = "It loads when Rockbox starts again.";
        msg.message_lines = lines;
        msg.nb_lines = 2;
        yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
        if (yn == RB_YESNO_USB) {
            rb_radio_job_stop(&g_file.job);
            return RB_PLUGIN_USB_CONNECTED;
        }
        if (yn == RB_YESNO_YES) {
            if (theme_use_config(&g_file, &g_res))
                rb->splash(THEME_SPLASH_TICKS + RB_HZ,
                           "Theme set. Restart Rockbox to use it.");
            else
                rb->splash(THEME_SPLASH_TICKS, "The theme settings could not be saved.");
        }
    }
    rb_radio_job_stop(&g_file.job);

    /* Mark the row installed without another host call. */
    for (installed = 0; (uint32_t)installed < g_model.count; installed++) {
        if (rb_str_eq(g_model.items[installed].id, id)) {
            g_model.items[installed].installed = 1;
            break;
        }
    }
    (void)status;
    return RB_PLUGIN_OK;
}

/* The theme's details page loop. */
static enum rb_plugin_status run_details(const char *id, int *changed)
{
    enum rb_plugin_status status = RB_PLUGIN_OK;
    int pic_mode = 0;

    rb->splashf(0, "Loading theme...");
    if (!theme_info(&g_model, id, &g_info)) {
        rb->splash(THEME_SPLASH_TICKS,
                   g_model.notice[0] ? g_model.notice : "The theme could not be loaded.");
        return RB_PLUGIN_OK;
    }
    g_have_preview = 0;
    if (theme_preview(&g_model, id, &g_file, show_job, &status)) {
        if (theme_read_preview(&g_file, g_preview)) {
            g_have_preview = 1;
        }
        rb_radio_job_stop(&g_file.job);
    }
    if (status != RB_PLUGIN_OK)
        return status;
    /* A failed preview is not an error: the description still opens. */
    g_model.notice[0] = 0;

    draw_details(pic_mode);
    for (;;) {
        int action = rb->get_action(RB_CONTEXT_STD, RB_TIMEOUT_BLOCK);

        if (action == RB_ACTION_STD_CANCEL || action == RB_ACTION_STD_MENU)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_REDRAW) {
            draw_details(pic_mode);
            continue;
        }
        if ((action == RB_ACTION_STD_NEXT || action == RB_ACTION_STD_NEXTREPEAT ||
             action == RB_ACTION_STD_PREV || action == RB_ACTION_STD_PREVREPEAT) &&
            g_have_preview) {
            pic_mode = !pic_mode;
            draw_details(pic_mode);
            continue;
        }
        if (action == RB_ACTION_STD_OK && !pic_mode) {
            char line0[THEME_NAME_LEN + 24u];
            const char *lines[2];
            struct rb_text_message msg;
            enum rb_yesno_res yn;

            rb->snprintf(line0, sizeof line0, "Install %s?",
                         g_info.name[0] ? g_info.name : "this theme");
            lines[0] = line0;
            lines[1] = "The files go in .rockbox.";
            msg.message_lines = lines;
            msg.nb_lines = 2;
            yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
            if (yn == RB_YESNO_USB)
                return RB_PLUGIN_USB_CONNECTED;
            if (yn == RB_YESNO_YES) {
                if (!theme_get(&g_model, id, &g_file, show_job, &status)) {
                    if (g_model.notice[0])
                        rb->splash(THEME_SPLASH_TICKS, g_model.notice);
                    if (status != RB_PLUGIN_OK)
                        return status;
                } else {
                    status = finish_install(id);
                    if (status != RB_PLUGIN_OK)
                        return status;
                    g_info.installed = 1;
                    if (changed)
                        *changed = 1;
                    draw_details(pic_mode);
                }
            }
            continue;
        }
        if (action == RB_ACTION_STD_OK && pic_mode) {
            /* Center on the picture goes back to the text page. */
            pic_mode = 0;
            draw_details(pic_mode);
            continue;
        }
        status = rb_check_sys_event(action);
        if (status != RB_PLUGIN_OK)
            return status;
    }
}

/* Load a page of themes into g_model and run the list until Menu. */
static enum rb_plugin_status run_list(void)
{
    struct rb_gui_synclist list;
    enum rb_plugin_status status = RB_PLUGIN_OK;
    int selected = 0;

    if (!theme_list(&g_model, 0)) {
        rb->splash(THEME_SPLASH_TICKS,
                   g_model.notice[0] ? g_model.notice : "The themes could not be loaded.");
        return RB_PLUGIN_OK;
    }
    for (;;) {
        const char *title = "Get Themes";

        page_prev = g_model.offset > 0;
        page_next = g_model.offset + g_model.count < g_model.total &&
                    g_model.count == THEME_PAGE;
        rb->gui_synclist_init(&list, row_name, NULL, true, 1, NULL);
        rb->gui_synclist_set_title(&list, title, RB_ICON_PLUGIN);
        rb->gui_synclist_set_icon_callback(&list, row_icon);
        rb->gui_synclist_set_nb_items(&list, row_count());
        if (selected >= row_count())
            selected = row_count() - 1;
        if (selected < 0)
            selected = 0;
        rb->gui_synclist_select_item(&list, selected);
        rb->gui_synclist_draw(&list);

        for (;;) {
            int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
            int sel, idx;

            if (rb->gui_synclist_do_button(&list, &action))
                continue;
            if (action == RB_ACTION_STD_CANCEL || action == RB_ACTION_STD_MENU)
                return RB_PLUGIN_OK;
            if (action == RB_ACTION_STD_OK) {
                int changed = 0;
                sel = rb->gui_synclist_get_sel_pos(&list);
                if (sel < 0 || sel >= row_count())
                    continue;
                if (page_prev && sel == 0) {
                    uint32_t off = g_model.offset > THEME_PAGE ? g_model.offset - THEME_PAGE : 0;
                    if (!theme_list(&g_model, off))
                        rb->splash(THEME_SPLASH_TICKS, g_model.notice);
                    selected = row_count() - 1;
                    break;
                }
                if (page_next && sel == row_count() - 1) {
                    if (!theme_list(&g_model, g_model.offset + THEME_PAGE))
                        rb->splash(THEME_SPLASH_TICKS, g_model.notice);
                    selected = page_prev ? 1 : 0;
                    break;
                }
                idx = theme_at(sel);
                if (idx >= 0) {
                    selected = sel;
                    status = run_details(g_model.items[idx].id, &changed);
                    if (status != RB_PLUGIN_OK)
                        return status;
                    if (changed) {
                        /* Refresh installed marks on this page. */
                        uint32_t off = g_model.offset;
                        if (!theme_list(&g_model, off))
                            break;
                    }
                    break;
                }
                continue;
            }
            status = rb_check_sys_event(action);
            if (status != RB_PLUGIN_OK)
                return status;
        }
    }
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    (void)parameter;
    theme_model_init(&g_model);
    g_have_preview = 0;
    return run_list();
}
