/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host check: Power Off asks the host with operation 39 and stays on
 * Powering Off only when the host answered ok. */

#include "rb_radio.h"
#include <stdio.h>
#include <string.h>

static int fail_count;
static uint32_t last_op;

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
    last_op = b->op;
    if (b->reply && b->reply_size) {
        const char *ok = "ok\n";
        size_t n = strlen(ok);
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
    char reply[32];
    int rc = rb_radio_call(RB_OP_SYSTEM_POWEROFF, NULL, reply, sizeof reply);

    check(RB_OP_SYSTEM_POWEROFF == 39, "power-off is operation 39");
    check(last_op == 39, "the call used operation 39");
    check(rc == RB_RADIO_ANSWERED, "the host answered");
    check(rb_radio_is_ok(reply), "the reply is ok");
    if (fail_count) {
        fprintf(stderr, "test_power_off: %d failed\n", fail_count);
        return 1;
    }
    puts("test_power_off: ok");
    return 0;
}
