/* SPDX-License-Identifier: GPL-3.0-only */

#include "host.h"
#include "online.h"
#include "radio.h"
#include "working.h"

static rv_extension_handle owner;
static void (*next)(void); /* what waits for a network */
static uint8_t wanted;     /* the owner chose Connect */
static uint8_t choose;     /* another network: the joined one is of no use */

int online(void)
{
    char reply[160], address[24];

    return radio_call(RADIO_OP_WIFI_STATE, NULL, reply, sizeof reply) == RADIO_ANSWERED &&
           radio_field(reply, 2, address, sizeof address) && address[0];
}

static void offer(void (*then)(void))
{
    next = then;
    wanted = 0;
    choose = (uint8_t)online();
    rv_ui_push(owner, choose ? "online-other" : "online", NULL);
}

void online_init(rv_extension_handle self)
{
    owner = self;
    working_offline = offer;
}

void online_first(void (*then)(void))
{
    if (!host_here())
        return;
    if (online())
        then();
    else
        offer(then);
}

int online_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    wanted = button != 0;
    return 1;
}

/* Once the question has slid out, so that the next page is not under it. */
void online_closed(const struct rv_context *ctx)
{
    const struct wifi_service *wifi;
    char reply[16];

    (void)ctx;
    if (!wanted || !host_here())
        return;
    wanted = 0;
    wifi = rv_extension_service("wifi");
    if (wifi)
        wifi->connect(next, choose);
    else /* turned off in Settings > Extensions: Iridium's list, over the iPod */
        radio_call(RADIO_OP_WIFI_MENU, NULL, reply, sizeof reply);
}
