/* SPDX-License-Identifier: GPL-3.0-only */
#define RADIO_HOST_TEST 1
#include "bt_state.c"
#include "../shared/radio.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct {
    uint32_t act_op;
    char act_req[128];
    int next_ret;
    const char *state_reply;
    const char *list_reply;
    const char *scan_reply;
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

int radio_menu_trap(uint32_t page)
{
    (void)page;
    return 0;
}

int radio_trap(uintptr_t addr)
{
    struct test_block *b = (struct test_block *)addr;
    const char *ans = "error\tunknown";
    size_t n;

    if (b->op == RADIO_OP_BT_CONNECT || b->op == RADIO_OP_BT_DISCONNECT ||
        b->op == RADIO_OP_BT_FORGET || b->op == RADIO_OP_BT_POWER) {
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
    case RADIO_OP_BT_STATE: ans = mock.state_reply; break;
    case RADIO_OP_BT_LIST: ans = mock.list_reply; break;
    case RADIO_OP_BT_SCAN: ans = mock.scan_reply; break;
    case RADIO_OP_BT_CONNECT:
    case RADIO_OP_BT_DISCONNECT:
    case RADIO_OP_BT_FORGET:
    case RADIO_OP_BT_POWER: ans = mock.act_reply; break;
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
    struct bt_model m;

    bt_model_init(&m);
    assert(strcmp(bt_model_pane_caption(&m), "Bluetooth Audio") == 0);

    mock.state_reply = "power\ton\n";
    mock.list_reply =
        "AA:BB:CC:DD:EE:01\tP\tother\tKeyboard\n"
        "AA:BB:CC:DD:EE:02\tPCT\taudio\tSony WH-1000XM5\n";
    mock.scan_reply = "ok\n";
    mock.act_reply = "ok\n";

    bt_model_refresh(&m);
    assert(m.powered == 1);
    assert(m.dev_count == 2);
    /* Connected audio device sorts first. */
    assert(strcmp(m.devs[0].addr, "AA:BB:CC:DD:EE:02") == 0);
    assert(m.devs[0].connected == 1);
    assert(strcmp(m.devs[0].detail, "Connected") == 0);
    assert(strcmp(bt_model_pane_caption(&m), "Sony WH-1000XM5") == 0);
    assert(strcmp(m.devs[1].detail, "Paired") == 0);

    bt_model_disconnect(&m, 0);
    assert(mock.act_op == RADIO_OP_BT_DISCONNECT);
    assert(strcmp(mock.act_req, "AA:BB:CC:DD:EE:02") == 0);

    bt_model_scan(&m);
    assert(m.dev_count == 2);

    /* Four-column fallback format + error line surface check. */
    mock.scan_reply = "AA:BB:CC:DD:EE:03\tAirPods Max\t0\t-52\n";
    bt_model_scan(&m);
    assert(m.dev_count == 3);
    assert(strcmp(m.devs[2].name, "AirPods Max") == 0);

    mock.act_reply = "error\tpairing failed\n";
    bt_model_connect(&m, 2);
    assert(strcmp(m.notice, "pairing failed") == 0);
    assert(m.status_err == 0);

    mock.next_ret = RADIO_NO_CONTROL;
    bt_model_refresh(&m);
    assert(m.status_err == 1);
    assert(strcmp(m.notice, "No radio control") == 0);
    assert(strcmp(bt_model_pane_caption(&m), "Unavailable") == 0);

    puts("bluetooth unit tests passed");
    return 0;
}
