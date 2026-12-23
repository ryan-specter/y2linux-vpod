/* SPDX-License-Identifier: GPL-3.0-only */

/* Songs into the iPod's own library while it runs. The iPod is the only one
 * that writes its drive then, so Linux hands over the bytes, the file is
 * written here through Apple's file functions, and the Folder Sync extension
 * adds it to the library, as it does with songs a computer copied. */

#ifndef LIBRARY_H
#define LIBRARY_H
#include "rv_api.h"
#include <stdint.h>

/* 1 while the iPod has its drive to itself: no computer reads or writes it,
 * and no library load is under way. Ask before each of the calls below. */
int library_ready(void);

/* Create /Music/YTMusic/NAME, in place of an older one. 0 when the drive does
 * not take it. */
int library_begin(const char *name);

/* Write the file's next bytes. 0 when the drive is full. */
int library_write(const void *data, uint32_t bytes);

/* Close the file. One that is not whole is deleted. */
void library_end(int whole);

/* Have Folder Sync add the new songs, as its own row in Settings does. It shows
 * its page over everything, stops the music, and ends on the main menu. 0 when
 * Folder Sync is not installed or is turned off. */
int library_add_songs(rv_extension_handle self);

#endif
