/* SPDX-License-Identifier: GPL-3.0-only */
#define RADIO_HOST_TEST 1
#include "ytm_state.c"
#include "../shared/radio.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct {
    uint32_t op;
    char req[128];
    const char *reply;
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
    size_t n;

    mock.op = b->op;
    if (b->req && b->req_len && b->req_len < sizeof mock.req) {
        memcpy(mock.req, (const void *)(uintptr_t)b->req, b->req_len);
        mock.req[b->req_len] = 0;
    } else {
        mock.req[0] = 0;
    }
    n = strlen(mock.reply);
    if (n >= b->reply_size)
        n = b->reply_size - 1;
    memcpy((void *)(uintptr_t)b->reply, mock.reply, n);
    ((char *)(uintptr_t)b->reply)[n] = 0;
    return (int)n;
}

int main(void)
{
    struct ytm_model m;

    ytm_init(&m);
    mock.reply = "signed_in\t1\tRyan\trh\n";
    ytm_refresh_account(&m);
    assert(m.signed_in == 1);
    assert(strcmp(m.who, "Ryan") == 0);

    mock.reply = "code\tABCD-EFGH\thttps://www.google.com/device\t5\t900\n";
    ytm_auth_begin(&m);
    assert(strcmp(m.code, "ABCD-EFGH") == 0);
    assert(strcmp(m.verify_url, "https://www.google.com/device") == 0);

    mock.reply = "ok\tRyan\t@rh\n";
    ytm_auth_poll(&m);
    assert(m.signed_in == 1);
    assert(strcmp(m.who, "Ryan") == 0);

    mock.reply = "vid0\t2:00\tSearch Hit\tArtist Zero\tAlbum\t\nok\n";
    ytm_search(&m, "daft punk");
    assert(mock.op == RADIO_OP_YTM_SEARCH);
    assert(strcmp(mock.req, "daft punk") == 0);
    assert(m.count == 1 && strcmp(m.items[0].id, "vid0") == 0);

    mock.reply = "vid1\t3:12\tTrack One\tArtist One\tAlbum\t\nok\n";
    ytm_load_liked(&m);
    assert(mock.op == RADIO_OP_YTM_LIKED);
    assert(m.count == 1);
    assert(strcmp(m.items[0].id, "vid1") == 0);
    assert(strcmp(m.items[0].title, "Track One") == 0);
    assert(strcmp(m.items[0].detail, "Artist One") == 0);

    mock.reply = "PL1\t12\tMix\nLM\t0\tLiked Music\nok\n";
    ytm_load_playlists(&m);
    assert(m.count == 2);
    assert(strcmp(m.items[0].id, "PL1") == 0);
    assert(strcmp(m.items[1].title, "Liked Music") == 0);

    mock.reply = "vid2\t4:01\tTrack Two\tArtist Two\tAlbum\t\nok\n";
    ytm_load_playlist(&m, "PL1");
    assert(mock.op == RADIO_OP_YTM_PLAYLIST);
    assert(strcmp(mock.req, "PL1") == 0);
    assert(m.count == 1);
    assert(strcmp(m.items[0].id, "vid2") == 0);

    mock.reply = "ok\tqueued\n";
    assert(ytm_download(&m, &m.items[0]) == 1);
    assert(mock.op == RADIO_OP_YTM_DOWNLOAD);
    assert(strcmp(mock.req, "vid2\tTrack Two\tArtist Two") == 0);
    assert(strcmp(m.notice, "Download queued") == 0);

    mock.reply = "ok\n";
    ytm_logout(&m);
    assert(m.signed_in == 0);

    mock.reply = "error\tSign in with YouTube code first.\n";
    ytm_load_playlists(&m);
    assert(strcmp(m.notice, "Sign in with YouTube code first.") == 0);

    puts("youtube-music unit tests passed");
    return 0;
}
