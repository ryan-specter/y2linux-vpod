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

int main(void)
{
    struct wifi_model m;

    wifi_model_init(&m);
    assert(strcmp(wifi_model_pane_caption(&m), "Wi-Fi Networks") == 0);

    mock.state_reply = "COMPLETED\tNo. 46\t192.168.1.229\n";
    mock.saved_reply = "0\tNo. 46\t[CURRENT]\n";
    mock.scan_reply =
        "aa:bb:cc:dd:ee:01\t-48\t1\tNo. 46\n"
        "aa:bb:cc:dd:ee:02\t-65\t0\tCafeGuest\n"
        "aa:bb:cc:dd:ee:03\t-72\t1\tLockedNet\n";
    mock.act_reply = "ok\n";

    wifi_model_scan(&m);
    assert(m.powered == 1);
    assert(strcmp(m.status_detail, "No. 46 (192.168.1.229)") == 0);
    assert(strcmp(wifi_model_pane_caption(&m), "No. 46") == 0);
    assert(m.net_count == 3);
    assert(strcmp(m.nets[0].ssid, "No. 46") == 0);
    assert(m.nets[0].connected == 1);
    assert(strcmp(m.nets[0].detail, "Connected") == 0);
    assert(strcmp(m.nets[1].detail, "Open -65") == 0);
    assert(strcmp(m.nets[2].detail, "Lock -72") == 0);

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

    /* The keyboard: the wheel stops at both ends, Select types, the page
     * switches keep their place, and a secret field shows only the newest
     * character. */
    {
        struct kb k;
        char buf[2], shown[KB_MAX + 1];
        uint32_t i;

        /* A search: no key for capitals, on either page. */
        kb_reset(&k, 0);
        k.key = 25;
        assert(kb_wheel(&k, 1) == KB_CHANGED && k.key == 27);
        assert(kb_wheel(&k, -1) == KB_CHANGED && k.key == 25);
        k.key = 27;
        assert(kb_press(&k) == KB_CHANGED && k.page == KB_SYMBOLS);
        k.key = (uint16_t)(kb_char_count(&k) + KB_SWITCH_A);
        assert(kb_wheel(&k, 1) == KB_CHANGED && k.key == kb_char_count(&k) + KB_SPACE);

        kb_reset(&k, 1);
        assert(kb_char_count(&k) == 26 && kb_key_count(&k) == 31);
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

        /* Last key is Done; a switch opens its page at the first key. */
        assert(kb_wheel(&k, 100) == KB_CHANGED && k.key == 30);
        assert(strcmp(kb_key_label(&k, 30, buf), "Done") == 0);
        assert(strcmp(kb_key_label(&k, 26, buf), "ABC") == 0);
        assert(strcmp(kb_key_label(&k, 27, buf), "123") == 0);
        k.key = 26;
        assert(kb_press(&k) == KB_CHANGED && k.page == KB_UPPER && k.key == 0);
        assert(strcmp(kb_key_label(&k, 26, buf), "abc") == 0);
        k.key = 0;
        kb_press(&k);
        assert(strcmp(k.text, "acA") == 0);

        /* Symbols: digits first, then every other printable character. */
        k.key = 27;
        kb_press(&k);
        assert(k.page == KB_SYMBOLS && k.key == 0);
        assert(kb_char_count(&k) == 42);
        assert(strcmp(kb_key_label(&k, 0, buf), "1") == 0);
        assert(strcmp(kb_key_label(&k, 43, buf), "ABC") == 0);

        /* Space, Delete and Done keys; the field stops at 63 characters. */
        k.key = (uint16_t)(kb_char_count(&k) + KB_SPACE);
        kb_press(&k);
        assert(strcmp(k.text, "acA ") == 0);
        k.key = (uint16_t)(kb_char_count(&k) + KB_DELETE);
        kb_press(&k);
        assert(strcmp(k.text, "acA") == 0);
        k.key = (uint16_t)(kb_char_count(&k) + KB_ENTER);
        assert(kb_press(&k) == KB_DONE);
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

    puts("wifi unit tests passed");
    return 0;
}
