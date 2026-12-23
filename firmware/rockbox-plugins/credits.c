/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Credits rockbox plugin: the built-in donor list from licenses/donors.csv
 * (generated into credits_data.h), the open source projects we donate to, the
 * project attributions and the ko-fi link. Scroll with the wheel; Menu exits.
 */
#include "rb_api.h"
#include "credits_data.h"

#define CREDITS_MAX_LINES 420
#define CREDITS_WRAP 38

struct credits_model {
    const char *lines[CREDITS_MAX_LINES];
    char text[CREDITS_MAX_LINES][48];
    int count;
};

static struct credits_model model;

static int credits_len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

/* Word-wrap raw into text[] lines of at most CREDITS_WRAP characters. */
static void credits_wrap_add(const char *raw)
{
    const char *s = raw;
    while (*s && model.count < CREDITS_MAX_LINES) {
        const char *end = s;
        while (*end && *end != '\n')
            end++;
        while (s < end && model.count < CREDITS_MAX_LINES) {
            while (s < end && *s == ' ')
                s++;
            if (s >= end)
                break;
            int take = (int)(end - s);
            if (take > CREDITS_WRAP) {
                take = CREDITS_WRAP;
                int cut = take;
                while (cut > 0 && s[cut] != ' ')
                    cut--;
                if (cut > 0)
                    take = cut;
            }
            int n = take;
            while (n > 0 && s[n - 1] == ' ')
                n--;
            if (n > 47)
                n = 47;
            for (int i = 0; i < n; i++)
                model.text[model.count][i] = s[i];
            model.text[model.count][n] = 0;
            model.lines[model.count] = model.text[model.count];
            model.count++;
            s += take;
        }
        if (*end == '\n')
            end++;
        s = end;
    }
    if (model.count < CREDITS_MAX_LINES) {
        model.text[model.count][0] = 0;
        model.lines[model.count] = model.text[model.count];
        model.count++;
    }
}

static void credits_model_init(void)
{
    static char joined[512];
    if (model.count)
        return;
    for (int i = 0; i < CREDITS_STATIC_COUNT; i++)
        credits_wrap_add(CREDITS_STATIC[i]);
    credits_wrap_add("Open source projects we have donated to:");
    int j = 0;
    for (int i = 0; i < CREDITS_PROJECTS_COUNT; i++) {
        if (j && j + 2 < (int)sizeof joined) {
            joined[j++] = ',';
            joined[j++] = ' ';
        }
        int l = credits_len(CREDITS_PROJECTS[i]);
        for (int k = 0; k < l && j + 1 < (int)sizeof joined; k++)
            joined[j++] = CREDITS_PROJECTS[i][k];
    }
    joined[j] = 0;
    credits_wrap_add(joined);
    credits_wrap_add("Donors:");
    for (int i = 0; i < CREDITS_DONOR_COUNT; i++)
        credits_wrap_add(CREDITS_DONORS[i]);
}

static const char *credits_get_name(int selected_item, void *data,
                                    char *buffer, size_t buffer_len)
{
    const struct credits_model *m = (const struct credits_model *)data;
    (void)buffer;
    (void)buffer_len;
    if (selected_item < 0 || selected_item >= m->count)
        return "";
    return m->lines[selected_item];
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    (void)parameter;
    static struct rb_gui_synclist list;

    credits_model_init();
    rb->gui_synclist_init(&list, credits_get_name, &model, false, 1, NULL);
    rb->gui_synclist_set_nb_items(&list, model.count);
    rb->gui_synclist_draw(&list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        if (rb->gui_synclist_do_button(&list, &action))
            continue;
        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_REDRAW) {
            rb->gui_synclist_draw(&list);
            continue;
        }
        enum rb_plugin_status status = rb_check_sys_event(action);
        if (status != RB_PLUGIN_OK)
            return status;
    }
}
