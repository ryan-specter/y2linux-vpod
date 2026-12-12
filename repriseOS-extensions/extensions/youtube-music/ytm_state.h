/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef YTM_STATE_H
#define YTM_STATE_H

#include <stdint.h>

#define YTM_MAX_ITEMS 40

/* One playlist or track returned by the host YouTube Music service. */
struct ytm_item {
    char id[48];
    char title[160];
    char detail[64];
};

/* What the Settings > YouTube Music screens show. */
struct ytm_model {
    int signed_in;
    char who[64];
    char notice[96];
    char code[24];
    char verify_url[96];
    uint32_t count;
    struct ytm_item items[YTM_MAX_ITEMS];
};

void ytm_init(struct ytm_model *m);

/* Ask the host who is signed in. */
void ytm_refresh_account(struct ytm_model *m);

/* Start the Google device sign-in and keep its code for the screen. */
void ytm_auth_begin(struct ytm_model *m);

/* Poll once; a completed sign-in sets signed_in and who. */
void ytm_auth_poll(struct ytm_model *m);

void ytm_logout(struct ytm_model *m);

void ytm_search(struct ytm_model *m, const char *query);
void ytm_load_liked(struct ytm_model *m);
void ytm_load_playlists(struct ytm_model *m);
void ytm_load_playlist(struct ytm_model *m, const char *id);

/* Queue one track for download on the host. 1 when the host queued it. */
int ytm_download(struct ytm_model *m, const struct ytm_item *item);

#endif
