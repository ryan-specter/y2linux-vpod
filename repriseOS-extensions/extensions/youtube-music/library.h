/* SPDX-License-Identifier: GPL-3.0-only */

/* Songs, playlist files and the music library on the iPod's drive while the iPod
 * runs. It is the only one that writes its drive then, so Linux hands over the
 * bytes and they are written here, through Apple's file functions (library.c).
 * library_update() then brings the songs into Music (reload.c). */

#ifndef LIBRARY_H
#define LIBRARY_H
#include "rv_api.h"
#include <stdint.h>

/* How much of a song goes into one write: what Linux hands over in one call. */
enum { LIBRARY_PIECE = 64 * 1024 };

/* 1 while the iPod has its drive to itself: no computer reads or writes it,
 * and no library load is under way. Ask before each of the calls below. */
int library_ready(void);

/* Create the file `path`, "/Music/YTMusic/NAME", and its folders, in place of an
 * older one. 0 when the drive does not take it. */
int library_begin(const char *path);

/* Write the file's next LIBRARY_PIECE bytes, or fewer at its end. They are on
 * the card when it returns. 0 when the drive is full. */
int library_write(const void *data, uint32_t bytes);

/* Close the file. One that is not whole is deleted. 1 when the drive has all
 * that was written. */
int library_end(int whole);

/* 1 when the drive has the file `path` and there is something in it. The path
 * may be a line of a playlist file: it ends where the line ends. */
int library_has(const char *path);

/* Give the file `from` the name `to`, in the place of the file that has it. 1 when
 * it is there. */
int library_replace(const char *from, const char *to);

/* The text of /Playlists/NAME.m3u8 in a block for rv_free(), "" when there is
 * no such file. NULL when it cannot be read. */
char *library_read_list(rv_extension_handle self, const char *name);

/* Make `text` all that /Playlists/NAME.m3u8 has; "" deletes the file. 0 when the
 * drive does not take it; what the file had before is gone then, too. */
int library_write_list(const char *name, const char *text);

/* Bring the new songs and playlists on the drive into Music, with their covers.
 * `page` is the WORKING_PAGE that shows how far it is; it ends on the main menu.
 * Playback stops. `*news` becomes 0 when they are in, or when Iridium brings them
 * in at the next start; Menu or a computer on the USB port leaves it as it is. */
void library_update(rv_extension_handle self, const char *page, uint8_t *news);

#endif
