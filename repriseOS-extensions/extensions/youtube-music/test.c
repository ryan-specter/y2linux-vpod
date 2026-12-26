/* SPDX-License-Identifier: GPL-3.0-only */

/* Host test: how the extension reads iridium-youtube-ctl's answers, and the
 * playlist files it writes.
 *   cc -Wall -Wextra -Werror -I../shared test.c -o /tmp/t && /tmp/t */
#define RADIO_HOST_TEST 1
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The extension kit's own, as far as these files use it. */
static uint32_t rv_format(char *out, uint32_t capacity, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    int length = vsnprintf(out, capacity, format, args);
    va_end(args);
    return (uint32_t)length;
}

#include "ytm_state.c"
#include "../shared/radio.c"
#include "playlist.c"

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
    /* Songs come with their length, lists with how many they have. */
    struct ytm_song song;
    assert(ytm_read_song(&song, "abcdefghijk\t3:20\tRising Tone\tAda\tFirst\nnext\t1:00\tB\tC\n"));
    assert(!strcmp(song.id, "abcdefghijk") && !strcmp(song.title, "Rising Tone") &&
           !strcmp(song.artist, "Ada") && song.seconds == 200);
    assert(ytm_read_song(&song, "a\t1:02:03\tLong\tAda") && song.seconds == 3723);
    assert(ytm_read_song(&song, "a\t\tLive\t") && song.seconds == -1 && !song.artist[0]);
    assert(!ytm_read_song(&song, "ok\n") && !ytm_read_song(&song, ""));
    assert(ytm_count("49 videos") == 49 && ytm_count("1,204 songs") == 1204 && !ytm_count(""));

    /* A file name for every playlist, and its real name inside. */
    playlist_name("AC/DC: \"Best\" *live*?", name, sizeof name);
    assert(!strcmp(name, "AC-DC- -Best- -live--"));
    playlist_name("...And Justice", name, sizeof name);
    assert(!strcmp(name, "-..And Justice"));

    static char list[2048], next[2048];
    const char *path;
    ytm_read_song(&song, "abcdefghijk\t3:20\tRising Tone\tAda");
    playlist_add("", "AC/DC", &song, "Ada - Rising Tone.m4a", list, sizeof list);
    assert(!strcmp(list, "#EXTM3U\n#PLAYLIST:AC/DC\n#EXTINF:200,Ada - Rising Tone\n"
                         "#IRIDIUM-ID:abcdefghijk\n/Music/YTMusic/Ada - Rising Tone.m4a\n"));
    ytm_read_song(&song, "abcdefghij2\t\tNo Artist\t");
    playlist_add(list, "AC/DC", &song, "No Artist.m4a", next, sizeof next);
    assert(!strncmp(next, list, strlen(list)) &&
           !strcmp(next + strlen(list), "#EXTINF:-1,No Artist\n#IRIDIUM-ID:abcdefghij2\n"
                                        "/Music/YTMusic/No Artist.m4a\n"));
    path = playlist_find(next, "abcdefghij2");
    assert(path && !strcmp(path, "/Music/YTMusic/No Artist.m4a\n") && !playlist_find(path, "abcdefghij2"));
    assert(!strncmp(playlist_find(next, "abcdefghijk"), "/Music/YTMusic/Ada", 18));
    assert(!playlist_find(next, "abcdefghi") && !playlist_find(next, "abcdefghijkl") && !playlist_find("", "a"));

    /* A file someone edited: Windows line ends, the last line without one. */
    path = playlist_find("#EXTM3U\r\n#IRIDIUM-ID:one\r\n#EXTINF:1,x\r\n/Music/YTMusic/x.m4a", "one");
    assert(path && !strcmp(path, "/Music/YTMusic/x.m4a"));
    playlist_add("#EXTM3U\n/a.mp3", "x", &song, "b.m4a", next, sizeof next);
    assert(!strncmp(next, "#EXTM3U\n/a.mp3\n#EXTINF:", 23));

    /* A song that was downloaded is ticked in the list it came from, until that list is
     * read again. */
    ytm_read_songs(&m, "aaaaaaaaaaa\t3:20\tOne\tA\tB\nbbbbbbbbbbb\t3:20\tTwo\tA\tB\nok\n");
    assert(m.song_count == 2 && !m.songs[0].here && !m.songs[1].here);
    ytm_song_here(&m, "bbbbbbbbbbb");
    ytm_song_here(&m, "ccccccccccc");
    assert(!m.songs[0].here && m.songs[1].here);
    ytm_read_songs(&m, "bbbbbbbbbbb\t3:20\tTwo\tA\tB\nok\n");
    assert(m.song_count == 1 && !m.songs[0].here);

    /* A long list comes in parts. It ends with an empty one, with one that begins as the
     * list does, and where the room ends. */
    static struct ytm_song block[YTM_MAX_SONGS];
    static char part[YTM_MAX_SONGS * 40];
    int n = 0;
    for (int from = 0; from < 150; from += YTM_MAX_SONGS) {
        part[0] = 0;
        for (int i = 0; i < YTM_MAX_SONGS; i++, n++)
            sprintf(part + strlen(part), "song%07d\t3:20\tSong %d\tA\tB\n", n, n);
        strcat(part, "ok\n");
        if (!from) {
            ytm_read_songs(&m, part);
            assert(ytm_read_more(&m, part) == 0 && m.song_count == 50); /* no room yet */
            m.more[0] = block;
            assert(ytm_read_more(&m, part) == 0 && m.song_count == 50); /* the first part again */
            assert(ytm_read_more(&m, "ok\n") == 0);
        } else {
            assert(ytm_read_more(&m, part) == (from == 50 ? 50u : 0u));
        }
    }
    assert(m.song_count == 100 && !strcmp(ytm_song_at(&m, 99)->title, "Song 99"));
    assert(!ytm_song_at(&m, 100) && !ytm_song_at(&m, 5000));
    ytm_song_here(&m, "song0000077");
    assert(ytm_song_at(&m, 77)->here && !ytm_song_at(&m, 78)->here);
    m.more[0] = NULL;

    puts("test_ytm_state: PASS");
    return 0;
}
