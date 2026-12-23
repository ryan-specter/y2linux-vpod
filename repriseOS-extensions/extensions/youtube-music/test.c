/* SPDX-License-Identifier: GPL-3.0-only */

/* Host test: how the extension reads iridium-youtube-ctl's answers.
 *   cc -Wall -Wextra -Werror -I../shared test.c -o /tmp/t && /tmp/t */
#define RADIO_HOST_TEST 1
#include "ytm_state.c"
#include "../shared/radio.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int radio_menu_trap(uint32_t page)
{
    (void)page;
    return 0;
}

int radio_trap(uintptr_t block)
{
    (void)block;
    return 0;
}

int main(void)
{
    static struct ytm m;
    char text[280], name[64];
    uint32_t bytes = 0;

    ytm_read_account(&m, "signed_in\t1\tSam Carter\t@sam\n");
    assert(m.signed_in && !strcmp(m.who, "Sam Carter"));
    ytm_read_account(&m, "signed_in\t0\t\t\n");
    assert(!m.signed_in && !m.who[0]);

    assert(ytm_read_code(&m, "code\tABCD-EFGH\thttps://www.google.com/device\t5\t900\n"));
    assert(!strcmp(m.code, "ABCD-EFGH") && !strcmp(m.address, "google.com/device"));
    assert(m.wait_ms == 5000);
    assert(ytm_read_code(&m, "code\tAB\tyt.be/activate\t0\t900\n"));
    assert(!strcmp(m.address, "yt.be/activate") && m.wait_ms == 5000);
    assert(!ytm_read_code(&m, "error\tCouldn't reach YouTube.\n"));
    assert(ytm_read_poll(&m, "pending\n") == 0 && m.wait_ms == 5000);
    assert(ytm_read_poll(&m, "slow_down\n") == 0 && m.wait_ms == 10000);
    assert(ytm_read_poll(&m, "error\tThe code ran out.\n") == -1);
    assert(ytm_read_poll(&m, "ok\tSam Carter\t@sam\n") == 1 && m.signed_in);

    ytm_read_songs(&m, "6MWinzypBfE\t5:06\tJ\xc3\xb3ga\tBj\xc3\xb6rk\tHomogenic\n"
                       "abcdefghijk\t3:27\tCarefree\tKevin MacLeod\t\nok\n");
    assert(m.song_count == 2 && !strcmp(m.songs[0].title, "J\xc3\xb3ga"));
    assert(!strcmp(m.songs[1].artist, "Kevin MacLeod"));
    ytm_song_request(&m.songs[1], text, sizeof text);
    assert(!strcmp(text, "abcdefghijk\tCarefree\tKevin MacLeod"));
    ytm_read_songs(&m, "ok\n");
    assert(m.song_count == 0);

    /* A title that is too long ends with a whole letter. */
    char long_line[300] = "abcdefghijk\t1:00\t";
    for (int i = 0; i < 60; i++)
        strcat(long_line, "\xc3\xb3");
    strcat(long_line, "\tX\n");
    ytm_read_songs(&m, long_line);
    assert(m.song_count == 1 && strlen(m.songs[0].title) == 94);

    ytm_read_playlists(&m, "PLroad\t49 videos\tRoad Trip\nLM\t\tLiked Music\nok\n");
    assert(m.playlist_count == 2 && !strcmp(m.playlists[0].songs, "49 videos"));
    assert(!strcmp(m.playlists[1].name, "Liked Music") && !m.playlists[1].songs[0]);

    assert(ytm_read_file("ok\tBjork - Joga.m4a\t4979549\n", name, sizeof name, &bytes));
    assert(!strcmp(name, "Bjork - Joga.m4a") && bytes == 4979549);
    assert(!ytm_read_file("ok\n", name, sizeof name, &bytes));
    puts("test_ytm_state: PASS");
    return 0;
}
