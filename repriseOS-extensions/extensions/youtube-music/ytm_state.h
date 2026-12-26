/* SPDX-License-Identifier: GPL-3.0-only */

/* What the YouTube Music pages show, read from the tab-separated answers of
 * iridium-youtube-ctl on the host. Iridium's own YouTube Music reads the same
 * tool, so the account, the lists and the songs are the same in both. */

#ifndef YTM_STATE_H
#define YTM_STATE_H

/* Where downloaded songs lie on the iPod's drive, as Iridium and Rockbox know it. */
#define SONGS "/Music/YTMusic/"

#include <stdint.h>

#define YTM_MAX_SONGS 50  /* in one answer; a longer list comes in parts */
#define YTM_MORE_BLOCKS 39 /* so 2000 songs are the most that a page shows */
#define YTM_MAX_PLAYLISTS 40

struct ytm_song {
    char id[16];
    char title[96];
    char artist[64];
    int seconds; /* -1 when YouTube does not say */
    uint8_t here; /* on the iPod, since the list it is in was opened */
};

struct ytm_playlist {
    char id[48];
    char name[160];
    char songs[16]; /* "49 videos", or "" when YouTube does not say */
};

struct ytm {
    uint8_t signed_in;
    char who[64];       /* the account's name */
    char code[24];      /* what to type at `address` to sign in */
    char address[64];
    uint32_t wait_ms;   /* how long Google wants to be left alone between two looks */
    uint32_t song_count, playlist_count;
    struct ytm_song songs[YTM_MAX_SONGS];
    /* Room for those after them, YTM_MAX_SONGS in each; NULL where there is none yet. */
    struct ytm_song *more[YTM_MORE_BLOCKS];
    struct ytm_playlist playlists[YTM_MAX_PLAYLISTS];
};

/* The answer to RADIO_OP_YTM_STATE. */
void ytm_read_account(struct ytm *m, const char *reply);

/* The answer to RADIO_OP_YTM_AUTH_BEGIN; 1 when it holds a code. */
int ytm_read_code(struct ytm *m, const char *reply);

/* The answer to RADIO_OP_YTM_AUTH_POLL: 1 signed in, 0 not yet, -1 it failed
 * (radio_error_detail says why). */
int ytm_read_poll(struct ytm *m, const char *reply);

/* One song's line in the answer to a search or a playlist; 0 when it is
 * another line. */
int ytm_read_song(struct ytm_song *song, const char *line);

/* The answers to a search or a playlist, and to the list of playlists. */
void ytm_read_songs(struct ytm *m, const char *reply);
void ytm_read_playlists(struct ytm *m, const char *reply);

/* Song `index` of the list, or the room for it; NULL when there is no room. */
struct ytm_song *ytm_song_at(struct ytm *m, uint32_t index);

/* The next part of a list: add its songs, as far as there is room. Returns how many
 * came. None is the end of the list, and so is a part that begins as the list does:
 * an older Iridium always answers with the first part. */
uint32_t ytm_read_more(struct ytm *m, const char *reply);

/* The song `id` is on the iPod now: tick it where it is listed. */
void ytm_song_here(struct ytm *m, const char *id);

/* How many songs "1,204 songs" says; 0 when it says nothing. */
uint32_t ytm_count(const char *songs);

/* The request that downloads `song`. The host needs the names for the file and
 * its tags; it knows the album and the cover from the list it gave. */
void ytm_song_request(const struct ytm_song *song, char *out, uint32_t capacity);

/* A finished download's name and size, "ok<tab>NAME<tab>BYTES"; 1 when both
 * are there. */
int ytm_read_file(const char *reply, char *name, uint32_t capacity, uint32_t *bytes);

#endif
