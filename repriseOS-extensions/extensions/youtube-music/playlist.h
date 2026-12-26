/* SPDX-License-Identifier: GPL-3.0-only */

/* The text of a playlist file, /Playlists/NAME.m3u8. Rockbox plays such a file
 * as it is, and Iridium makes an iPod playlist of it while the iPod restarts:
 *
 *   #EXTM3U
 *   #PLAYLIST:AC/DC
 *   #EXTINF:200,Artist - Title
 *   #IRIDIUM-ID:abcdefghijk
 *   /Music/YTMusic/Artist - Title.m4a
 *
 * and so on, three lines to a song. The second line has the name with the
 * characters a file name cannot have; the video ids tell which songs are here
 * already. */

#ifndef PLAYLIST_H
#define PLAYLIST_H

#include "ytm_state.h"

/* The most that one more song adds to the text, and the first lines with it. */
enum { PLAYLIST_ENTRY = 700 };

/* The file's NAME for a playlist called `title`: what a Windows-format drive
 * refuses in a name becomes "-", and so does a dot in front, which hides a
 * file. */
void playlist_name(const char *title, char *out, uint32_t capacity);

/* Where `text` has the path of the song with video id `id`; it goes on to the
 * end of its line. NULL when that song is not in it. */
const char *playlist_find(const char *text, const char *id);

/* `text` with `song` after it, stored as /Music/YTMusic/FILE, into `out`. An
 * empty `text` gets the first two lines, for a playlist called `title`. */
void playlist_add(const char *text, const char *title, const struct ytm_song *song,
                  const char *file, char *out, uint32_t capacity);

#endif
