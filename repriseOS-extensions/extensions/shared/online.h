/* SPDX-License-Identifier: GPL-3.0-only */

/* What to do when the iPod has no internet: say so, connect it to Wi-Fi, and go
 * on with what was asked for. Every job that comes back with "no internet"
 * (radio_is_offline) gets here from working.c once the extension has called
 * online_init(); a page that is no use without it asks online_first() before
 * it opens.
 *
 * The extension puts ONLINE_PAGES among its screens and has these texts:
 * wifi, connect_to_wifi, wifi_needed, no_internet, other_network, connect. */

#ifndef ONLINE_H
#define ONLINE_H

#include "rv_api.h"

/* What the Wi-Fi extension offers the others, rv_extension_service("wifi"). */
struct wifi_service {
    /* Join a network the iPod knows, or show the list of networks; at once the
     * list with `choose`. `then` runs when one is joined and the list is gone,
     * and not when the owner leaves. */
    void (*connect)(void (*then)(void), int choose);
};

static const rv_text_id online_buttons[] __attribute__((unused)) = {RV_TEXT_STOCK(cancel),
                                                                    RV_TEXT(connect)};

/* Not connected, and connected to a network that has no internet itself. */
#define ONLINE_PAGES                                                                            \
    RV_SCREEN_DIALOG("online", RV_TEXT(wifi), RV_TEXT(connect_to_wifi), RV_TEXT(wifi_needed),  \
                     online_buttons, online_chosen, .dialog.initial = 1,                        \
                     .closed = online_closed),                                                  \
    RV_SCREEN_DIALOG("online-other", RV_TEXT(wifi), RV_TEXT(no_internet),                      \
                     RV_TEXT(other_network), online_buttons, online_chosen,                     \
                     .dialog.initial = 1, .closed = online_closed)

void online_init(rv_extension_handle self);

/* 1 when the iPod has an address on a Wi-Fi network. */
int online(void);

/* Run `then` now, or after the owner has connected the iPod. */
void online_first(void (*then)(void));

int online_chosen(const struct rv_context *ctx, uint32_t button);
void online_closed(const struct rv_context *ctx);

#endif
