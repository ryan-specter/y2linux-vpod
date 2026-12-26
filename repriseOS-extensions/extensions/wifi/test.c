/* SPDX-License-Identifier: GPL-3.0-only */
#define RADIO_HOST_TEST 1
#define KEYBOARD_HOST_TEST 1
#include "wifi_state.c"
#include "../shared/radio.c"
#include "../shared/keyboard.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct {
    uint32_t act_op;
    char act_req[196];
    int next_ret;
    const char *state_reply;
    const char *saved_reply;
    const char *scan_reply;
    const char *act_reply;
    uint32_t asked_text; /* RADIO_OP_ASK_TEXT calls: the host is never asked */
    uint32_t menu_page;  /* the Iridium page a handoff asked for */
    uint32_t joins;
} mock;

struct test_block {
    uint32_t op;
    uintptr_t req;
    uint32_t req_len;
    uintptr_t reply;
    uint32_t reply_size;
    uint32_t ticket;
};

int radio_menu_trap(uint32_t page)
{
    mock.menu_page = page;
    return 0;
}

int radio_trap(uintptr_t addr)
{
    struct test_block *b = (struct test_block *)addr;
    const char *ans = "error\tunknown";
    size_t n;

    if (b->op == RADIO_OP_ASK_TEXT)
        mock.asked_text++;
    if (b->op == RADIO_OP_WIFI_JOIN)
        mock.joins++;
    if (b->op == RADIO_OP_WIFI_JOIN || b->op == RADIO_OP_WIFI_FORGET ||
        b->op == RADIO_OP_WIFI_POWER) {
        mock.act_op = b->op;
        if (b->req && b->req_len && b->req_len < sizeof mock.act_req) {
            memcpy(mock.act_req, (const void *)(uintptr_t)b->req, b->req_len);
            mock.act_req[b->req_len] = 0;
        } else {
            mock.act_req[0] = 0;
        }
    }
    if (mock.next_ret < 0) {
        int r = mock.next_ret;
        mock.next_ret = 0;
        return r;
    }
    switch (b->op) {
    case RADIO_OP_WIFI_STATE: ans = mock.state_reply; break;
    case RADIO_OP_WIFI_SAVED: ans = mock.saved_reply; break;
    case RADIO_OP_WIFI_SCAN: ans = mock.scan_reply; break;
    case RADIO_OP_WIFI_JOIN:
    case RADIO_OP_WIFI_FORGET:
    case RADIO_OP_WIFI_POWER: ans = mock.act_reply; break;
    default: return -1;
    }
    n = strlen(ans);
    if (n >= b->reply_size)
        n = b->reply_size - 1;
    memcpy((void *)(uintptr_t)b->reply, ans, n);
    ((char *)(uintptr_t)b->reply)[n] = 0;
    return (int)n;
}

/* The iPod's side of ipod_page.h: a click of the wheel is what the test says. */
int page_steps(const struct rv_input *input) { return input->delta; }

int main(void)
{
    struct wifi_model m;

    wifi_model_init(&m);
    assert(strcmp(wifi_model_pane_caption(&m), "Wi-Fi Networks") == 0);

    mock.state_reply = "COMPLETED\tHome\t192.0.2.7\n";
    mock.saved_reply = "0\tHome\t[CURRENT]\n";
    mock.scan_reply =
        "aa:bb:cc:dd:ee:01\t-48\t1\tHome\n"
        "aa:bb:cc:dd:ee:02\t-65\t0\tCafeGuest\n"
        "aa:bb:cc:dd:ee:03\t-72\t1\tLockedNet\n";
    mock.act_reply = "ok\n";

    wifi_model_scan(&m);
    assert(m.powered == 1);
    assert(strcmp(m.status_detail, "Home (192.0.2.7)") == 0);
    assert(strcmp(wifi_model_pane_caption(&m), "Home") == 0);
    assert(m.net_count == 3);
    assert(strcmp(m.nets[0].ssid, "Home") == 0);
    assert(m.nets[0].connected == 1);
    assert(strcmp(m.nets[0].detail, "Connected") == 0);
    assert(strcmp(m.nets[1].detail, "Open") == 0);
    assert(strcmp(m.nets[2].detail, "Password") == 0);

    /* A secured network nobody saved needs the password from the caller. */
    assert(wifi_model_needs_password(&m, 2));
    assert(!wifi_model_needs_password(&m, 1));
    wifi_model_connect(&m, 2, NULL);
    assert(mock.joins == 0);
    assert(strcmp(m.status_detail, "Password needed") == 0);
    wifi_model_connect(&m, 2, "short");
    assert(mock.joins == 0);
    assert(strcmp(m.notice, "Passwords are 8 to 63 characters") == 0);

    wifi_model_connect(&m, 2, "secret123");
    assert(mock.joins == 1);
    assert(mock.act_op == RADIO_OP_WIFI_JOIN);
    assert(strcmp(mock.act_req, "LockedNet\tsecret123") == 0);
    assert(mock.asked_text == 0);

    /* An open network joins with an empty second field. */
    wifi_model_connect(&m, 1, NULL);
    assert(strcmp(mock.act_req, "CafeGuest\t") == 0);

    /* The host's reason for a failed join survives the rescan after it. */
    mock.act_reply = "error\tcould not join: check the password\n";
    wifi_model_connect(&m, 2, "wrongpass");
    assert(strcmp(m.status_detail, "could not join: check the password") == 0);
    mock.act_reply = "ok\n";

    wifi_model_forget(&m, 0);
    assert(mock.act_op == RADIO_OP_WIFI_FORGET);
    assert(strcmp(mock.act_req, "0") == 0);

    mock.state_reply = "OFF\t\t\n";
    mock.scan_reply = "error\tWi-Fi is off\n";
    wifi_model_scan(&m);
    assert(m.powered == 0);
    assert(strcmp(m.notice, "Wi-Fi is off") == 0);

    mock.next_ret = RADIO_TIMED_OUT;
    wifi_model_refresh(&m);
    assert(m.status_err == 1);
    assert(strcmp(m.notice, "Radio control timed out") == 0);
    assert(strcmp(wifi_model_pane_caption(&m), "Unavailable") == 0);

    /* The keyboard: the Better Keyboard sets (abc, ABC, 123), lowercase
     * space/delete/Done specials, wheel clamps at both ends, and secret fields
     * show only the newest character. */
    {
        struct kb k;
        struct rv_input ev;
        char buf[2], shown[KB_MAX + 1];
        uint32_t i;

        kb_reset(&k, 1);
        assert(kb_char_count(&k) == 26 && kb_key_count(&k) == 29);
        assert(kb_wheel(&k, -3) == KB_UNCHANGED && k.key == 0);
        assert(kb_press(&k) == KB_CHANGED && strcmp(k.text, "a") == 0);
        kb_display(&k, shown, sizeof shown);
        assert(strcmp(shown, "a") == 0);
        kb_wheel(&k, 2);
        kb_press(&k);
        kb_display(&k, shown, sizeof shown);
        assert(strcmp(k.text, "ac") == 0 && strcmp(shown, "*c") == 0);
        kb_wheel(&k, 1);
        kb_display(&k, shown, sizeof shown);
        assert(strcmp(shown, "**") == 0);

        /* Last three keys are space, delete, Done. */
        assert(kb_wheel(&k, 100) == KB_CHANGED && k.key == 28);
        assert(strcmp(kb_key_label(&k, 26, buf), "space") == 0);
        assert(strcmp(kb_key_label(&k, 27, buf), "delete") == 0);
        assert(strcmp(kb_key_label(&k, 28, buf), "Done") == 0);

        /* Play/Pause cycles abc -> ABC -> 123 -> abc and consumes all
         * press/long-press/release events so media playback never sees them. */
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_PLAY};
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_UPPER && k.key == 0);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_PLAY};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);
        ev = (struct rv_input){.kind = RV_INPUT_LONG_PRESS, .button = RV_BUTTON_PLAY};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);
        kb_press(&k);
        assert(strcmp(k.text, "acA") == 0);
        assert(k.page == KB_LOWER); /* a capital returns the strip to abc */

        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_PLAY};
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_UPPER && k.key == 0);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_DIGITS && k.key == 0);
        assert(kb_char_count(&k) == 42 && strcmp(kb_key_label(&k, 0, buf), "1") == 0);
        assert(strcmp(kb_key_label(&k, 9, buf), "0") == 0);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_LOWER && k.key == 0);
        assert(kb_char_count(&k) == 26 && strcmp(kb_key_label(&k, 0, buf), "a") == 0);

        /* On-screen space and delete keys; field stops at 63 characters. */
        k.key = (uint16_t)(kb_char_count(&k) + KB_SPACE);
        assert(kb_press(&k) == KB_CHANGED && strcmp(k.text, "acA ") == 0);
        k.key = (uint16_t)(kb_char_count(&k) + KB_DELETE);
        assert(kb_press(&k) == KB_CHANGED && strcmp(k.text, "acA") == 0);

        /* Enter arms on press and fires KB_DONE on release (no leaked ButtonUp). */
        k.key = (uint16_t)(kb_char_count(&k) + KB_ENTER);
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_CENTER};
        assert(kb_input(&k, &ev) == KB_UNCHANGED && k.confirm_armed == 1);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_CENTER};
        assert(kb_input(&k, &ev) == KB_DONE && k.confirm_armed == 0);

        /* Next arms on press, fires KB_DONE on release; long-press cancels confirm. */
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_NEXT};
        assert(kb_input(&k, &ev) == KB_UNCHANGED && k.confirm_armed == 1);
        ev = (struct rv_input){.kind = RV_INPUT_LONG_PRESS, .button = RV_BUTTON_NEXT};
        assert(kb_input(&k, &ev) == KB_UNCHANGED && k.confirm_armed == 0);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_NEXT};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_NEXT};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_NEXT};
        assert(kb_input(&k, &ev) == KB_DONE);

        /* Previous deletes, long-press clears, empty delete is still consumed. */
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_PREVIOUS};
        assert(kb_input(&k, &ev) == KB_CHANGED && strcmp(k.text, "ac") == 0);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_PREVIOUS};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);
        ev = (struct rv_input){.kind = RV_INPUT_LONG_PRESS, .button = RV_BUTTON_PREVIOUS};
        assert(kb_input(&k, &ev) == KB_CHANGED && k.len == 0);
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_PREVIOUS};
        assert(kb_input(&k, &ev) == KB_UNCHANGED);

        /* Menu is left to the system on press, long-press and release. */
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_MENU};
        assert(kb_input(&k, &ev) == KB_IGNORED);
        ev = (struct rv_input){.kind = RV_INPUT_LONG_PRESS, .button = RV_BUTTON_MENU};
        assert(kb_input(&k, &ev) == KB_IGNORED);
        ev = (struct rv_input){.kind = RV_INPUT_RELEASE, .button = RV_BUTTON_MENU};
        assert(kb_input(&k, &ev) == KB_IGNORED);

        /* Wrap back to abc. */
        assert(k.page == KB_LOWER);
        ev = (struct rv_input){.kind = RV_INPUT_PRESS, .button = RV_BUTTON_PLAY};
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_UPPER);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_DIGITS);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_LOWER);
        kb_reset(&k, 0);
        assert(k.page == KB_LOWER);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_UPPER);

        for (i = 0; i < 80; i++)
            kb_type(&k, 'x');
        assert(k.len == KB_MAX && k.text[KB_MAX] == 0);

        /* Wiping leaves no byte of the entry behind. */
        kb_wipe(&k);
        for (i = 0; i < sizeof k.text; i++)
            assert(k.text[i] == 0);
        assert(kb_clear(&k) == KB_UNCHANGED && kb_delete(&k) == KB_UNCHANGED);
        /* Only printable ASCII is typed. */
        assert(kb_type(&k, '\n') == KB_UNCHANGED && k.len == 0);
    }

    /* A search: the iPod's own tray. */
    {
        struct kb k;
        struct rv_input ev = {.kind = RV_INPUT_PRESS, .button = RV_BUTTON_NEXT};
        char buf[4];

        kb_reset(&k, KB_FIND);
        assert(k.appear == 0); /* it comes with its page */
        assert(k.page == KB_UPPER);
        assert(kb_key_count(&k) == 27 && strcmp(kb_key_label(&k, 0, buf), "A") == 0);
        assert(strcmp(kb_key_label(&k, 26, buf), "space") == 0);
        kb_press(&k);
        assert(strcmp(k.text, "a") == 0); /* small letters */
        assert(kb_input(&k, &ev) == KB_CHANGED && strcmp(k.text, "a ") == 0);
        assert(kb_wheel(&k, 100) == KB_CHANGED && k.key == 26);
        kb_press(&k);
        assert(strcmp(k.text, "a  ") == 0); /* the last search key is space */
        ev.button = RV_BUTTON_PREVIOUS;
        assert(kb_input(&k, &ev) == KB_CHANGED && strcmp(k.text, "a ") == 0);
        ev.button = RV_BUTTON_PLAY;
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_DIGITS && k.key == 0);
        assert(kb_key_count(&k) == 43); /* signs + space; no delete or Done keys */
        assert(strcmp(kb_key_label(&k, 0, buf), "1") == 0);
        kb_press(&k);
        assert(strcmp(k.text, "a 1") == 0);
        assert(kb_input(&k, &ev) == KB_CHANGED && k.page == KB_UPPER);
        ev.button = RV_BUTTON_MENU;
        assert(kb_input(&k, &ev) == KB_IGNORED); /* the page puts the tray away */
    }

    puts("wifi unit tests passed");
    return 0;
}
