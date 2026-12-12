/* SPDX-License-Identifier: GPL-3.0-only */
#define RADIO_HOST_TEST 1
#include "wifi_state.c"
#include "../shared/radio.c"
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
    const char *ask_reply;
    const char *act_reply;
} mock;

struct test_block {
    uint32_t op;
    uintptr_t req;
    uint32_t req_len;
    uintptr_t reply;
    uint32_t reply_size;
    uint32_t ticket;
};

int radio_trap(uintptr_t addr)
{
    struct test_block *b = (struct test_block *)addr;
    const char *ans = "error\tunknown";
    size_t n;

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
    case RADIO_OP_ASK_TEXT: ans = mock.ask_reply; break;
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
    mock.ask_reply = "secret123";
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

    wifi_model_connect(&m, 2);
    assert(mock.act_op == RADIO_OP_WIFI_JOIN);
    assert(strcmp(mock.act_req, "LockedNet\tsecret123") == 0);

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

    puts("wifi unit tests passed");
    return 0;
}
