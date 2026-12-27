/* SPDX-License-Identifier: GPL-2.0-or-later */

/* USB Connect: Plugins > Applications. Shows the Charge or Connect question
 * while a computer is connected and Alternative USB mode is preferred. The
 * RepriseOS extension asks the same question in the iPod's own option bar;
 * this plugin draws the buttons in Rockbox and says Connect where the other
 * says Sync. Select answers the highlighted button; Menu answers Charge.
 * The screen polls host operation 49 every half second, so opening it before
 * the cable goes in is enough. */

#include "rb_api.h"
#include "rb_radio.h"
#include "usb_model.h"

#define PROMPT_W 320
#define PROMPT_H 240
#define POLL_TICKS (RB_HZ / 2)

static void draw_button(int index, int selected, int y, int w, int h)
{
    static const char *const labels[] = { "Charge", "Connect" };
    unsigned fg = rb->lcd_get_foreground(), bg = rb->lcd_get_background();
    int x = index ? PROMPT_W / 2 + 4 : 12;
    int tw = 0, th = 0;

    if (selected) {
        rb->lcd_set_foreground(fg);
        rb->lcd_fillrect(x, y, w, h);
    } else {
        rb->lcd_set_foreground(fg);
        rb->lcd_fillrect(x, y, w, 1);
        rb->lcd_fillrect(x, y + h - 1, w, 1);
        rb->lcd_fillrect(x, y, 1, h);
        rb->lcd_fillrect(x + w - 1, y, 1, h);
    }
    rb->lcd_setfont(RB_FONT_UI);
    rb->lcd_getstringsize((const unsigned char *)labels[index], &tw, &th);
    rb->lcd_set_foreground(selected ? bg : fg);
    rb->lcd_putsxy(x + (w - tw) / 2, y + (h - th) / 2, (const unsigned char *)labels[index]);
    rb->lcd_set_foreground(fg);
}

static void draw_waiting(void)
{
    static const char *const text[] = {
        "USB",
        "Waiting for a computer",
        "Plug in the cable while Alternative",
        "USB mode is selected.",
        "Menu closes this screen.",
    };
    unsigned fg = rb->lcd_get_foreground(), bg = rb->lcd_get_background();
    int tw = 0, th = 0;

    rb->lcd_clear_display();
    rb->lcd_setfont(RB_FONT_UI);
    rb->lcd_set_foreground(fg);
    for (int i = 0; i < 5; i++) {
        rb->lcd_getstringsize((const unsigned char *)text[i], &tw, &th);
        rb->lcd_putsxy((PROMPT_W - tw) / 2, 24 + i * 30 + (i ? 6 : 0),
                       (const unsigned char *)text[i]);
    }
    rb->lcd_update();
    rb->lcd_set_foreground(fg);
    rb->lcd_set_background(bg);
}

static void draw_prompt(int selected)
{
    static const char *const title = "USB";
    static const char *const line1 = "Charge only, or connect this";
    static const char *const line2 = "iPod to the computer?";
    unsigned fg = rb->lcd_get_foreground(), bg = rb->lcd_get_background();
    int tw = 0, th = 0;

    rb->lcd_clear_display();
    rb->lcd_setfont(RB_FONT_UI);
    rb->lcd_set_foreground(fg);
    rb->lcd_getstringsize((const unsigned char *)title, &tw, &th);
    rb->lcd_putsxy((PROMPT_W - tw) / 2, 14, (const unsigned char *)title);
    rb->lcd_getstringsize((const unsigned char *)line1, &tw, &th);
    rb->lcd_putsxy((PROMPT_W - tw) / 2, 76, (const unsigned char *)line1);
    rb->lcd_getstringsize((const unsigned char *)line2, &tw, &th);
    rb->lcd_putsxy((PROMPT_W - tw) / 2, 76 + th + 6, (const unsigned char *)line2);
    draw_button(USB_PROMPT_CHARGE, selected == USB_PROMPT_CHARGE, 184, PROMPT_W / 2 - 18, 34);
    draw_button(USB_PROMPT_CONNECT, selected == USB_PROMPT_CONNECT, 184, PROMPT_W / 2 - 18, 34);
    rb->lcd_update();
    rb->lcd_set_foreground(fg);
    rb->lcd_set_background(bg);
}

/* Send one word to host operation 50. Returns 1 when the host accepted it. */
static int send_word(const char *word)
{
    char reply[32] = "";
    int rc = rb_radio_call(RB_OP_USB_CABLE_ANSWER, word, reply, (uint32_t)sizeof reply);

    return rc == RB_RADIO_ANSWERED && rb_radio_is_ok(reply);
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    int selected = USB_PROMPT_CHARGE, prompting = 0, shown = 0;
    char reply[160];

    (void)parameter;
    draw_waiting();
    for (;;) {
        struct usb_prompt_state st = { 0, 0, 0 };
        int rc = rb_radio_call(RB_OP_USB_CABLE_STATE, NULL, reply, (uint32_t)sizeof reply);
        int wanted = 0;

        if (rc == RB_RADIO_ANSWERED && usb_prompt_parse(reply, &st))
            wanted = usb_prompt_wanted(&st);
        if (wanted && !prompting) {
            selected = USB_PROMPT_CHARGE;
            prompting = 1;
            shown = send_word("shown");
            draw_prompt(selected);
        } else if (!wanted && prompting) {
            prompting = 0;
            shown = 0;
            draw_waiting();
        } else if (!wanted && st.ask == 0) {
            shown = 0;
        }
        int action = rb->get_action(RB_CONTEXT_STD, POLL_TICKS);
        if (!action || action == RB_ACTION_NONE || action == RB_ACTION_UNKNOWN)
            continue;
        if (action == RB_ACTION_REDRAW) {
            if (prompting)
                draw_prompt(selected);
            else
                draw_waiting();
            continue;
        }
        if (action == RB_ACTION_STD_CANCEL || action == RB_ACTION_STD_MENU) {
            (void)shown;
            if (prompting)
                (void)send_word("charge");
            return RB_PLUGIN_OK;
        }
        if (!prompting) {
            enum rb_plugin_status status = rb_check_sys_event(action);
            if (status != RB_PLUGIN_OK)
                return status;
            continue;
        }
        if (action == RB_ACTION_STD_PREV || action == RB_ACTION_STD_PREVREPEAT) {
            selected = usb_prompt_move(selected, 0);
            draw_prompt(selected);
        } else if (action == RB_ACTION_STD_NEXT || action == RB_ACTION_STD_NEXTREPEAT) {
            selected = usb_prompt_move(selected, 1);
            draw_prompt(selected);
        } else if (action == RB_ACTION_STD_OK) {
            if (!send_word(usb_prompt_answer(selected)))
                rb->splash(2 * RB_HZ, "The Y2 did not answer");
            return RB_PLUGIN_OK;
        } else {
            enum rb_plugin_status status = rb_check_sys_event(action);
            if (status != RB_PLUGIN_OK)
                return status;
        }
    }
}
