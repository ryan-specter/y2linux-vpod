/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host check: the USB cable prompt parser, button words and bridge ops. */

#include "rb_radio.h"
#include "usb_model.h"
#include <stdio.h>
#include <string.h>

static int fail_count;
static uint32_t last_op;
static char last_request[32];

static void check(int cond, const char *name)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fail_count++;
    }
}

int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    const char *ok = "ok\n";
    size_t n;

    last_op = b->op;
    last_request[0] = 0;
    if (b->request) {
        size_t i = 0;
        const char *req = (const char *)b->request;

        while (req[i] && i + 1 < sizeof(last_request)) {
            last_request[i] = req[i];
            i++;
        }
        last_request[i] = 0;
    }
    if (b->reply && b->reply_size) {
        n = strlen(ok);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy((char *)b->reply, ok, n);
        ((char *)b->reply)[n] = 0;
        return (int)n;
    }
    return 0;
}

int main(void)
{
    struct usb_prompt_state st = { 0, 0, 0 };
    char reply[32];

    check(RB_OP_USB_CABLE_STATE == 49, "state is operation 49");
    check(RB_OP_USB_CABLE_ANSWER == 50, "answer is operation 50");

    check(usb_prompt_parse("ask\t1\npref\tlinux\nanswer\t\n", &st), "prompt state parses");
    check(st.ask == 1 && st.alternative == 1 && st.answered == 0, "pending Alternative ask");
    check(usb_prompt_wanted(&st), "a pending Alternative ask is shown");

    check(usb_prompt_parse("ask\t1\npref\tguest\nanswer\t\n", &st), "Default state parses");
    check(st.ask == 1 && st.alternative == 0 && st.answered == 0, "Default is not Alternative");
    check(!usb_prompt_wanted(&st), "Default does not show the prompt");

    check(usb_prompt_parse("ask\t0\npref\tlinux\nanswer\t\n", &st), "answered ask parses");
    check(st.ask == 0 && st.alternative == 1 && st.answered == 0, "no ask pending");
    check(!usb_prompt_wanted(&st), "no prompt without an ask");

    check(usb_prompt_parse("ask\t1\npref\tlinux\nanswer\tsync\n", &st), "sync answer parses");
    check(st.answered == 1 && !usb_prompt_wanted(&st), "a sent answer hides the prompt");
    check(usb_prompt_parse("ask\t1\npref\tlinux\nanswer\tcharge\n", &st), "charge answer parses");
    check(st.answered == 1 && !usb_prompt_wanted(&st), "charge answer hides the prompt");
    check(!usb_prompt_parse("", &st) && !st.ask && !st.alternative && !st.answered,
          "an empty reply shows nothing");
    check(!usb_prompt_wanted(NULL), "no state shows nothing");

    check(usb_prompt_move(USB_PROMPT_CHARGE, 1) == USB_PROMPT_CONNECT, "right goes to Connect");
    check(usb_prompt_move(USB_PROMPT_CONNECT, 1) == USB_PROMPT_CONNECT, "right stops at Connect");
    check(usb_prompt_move(USB_PROMPT_CONNECT, 0) == USB_PROMPT_CHARGE, "left goes to Charge");
    check(usb_prompt_move(USB_PROMPT_CHARGE, 0) == USB_PROMPT_CHARGE, "left stops at Charge");
    check(strcmp(usb_prompt_answer(USB_PROMPT_CHARGE), "charge") == 0, "Charge sends charge");
    check(strcmp(usb_prompt_answer(USB_PROMPT_CONNECT), "sync") == 0,
          "Connect sends the host's sync word");

    check(rb_radio_call(RB_OP_USB_CABLE_STATE, NULL, reply, sizeof reply) == RB_RADIO_ANSWERED,
          "state call answers");
    check(last_op == 49, "state call used operation 49");
    check(rb_radio_call(RB_OP_USB_CABLE_ANSWER, "shown", reply, sizeof reply) == RB_RADIO_ANSWERED,
          "shown call answers");
    check(last_op == 50 && strcmp(last_request, "shown") == 0, "shown sent to operation 50");
    check(rb_radio_call(RB_OP_USB_CABLE_ANSWER, "sync", reply, sizeof reply) == RB_RADIO_ANSWERED,
          "sync call answers");
    check(last_op == 50 && strcmp(last_request, "sync") == 0, "sync sent to operation 50");

    if (fail_count) {
        fprintf(stderr, "test_usb_connect: %d failed\n", fail_count);
        return 1;
    }
    puts("test_usb_connect: ok");
    return 0;
}
