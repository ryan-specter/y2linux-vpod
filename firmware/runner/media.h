/* The movie the host should play: one owner for the file identity.
 *
 * The retail mplayer's select names only a passthru stream
 * ("mp_selectplay passthru:0 0"), so the file is not in the command (traced
 * 2026-12-07: every row sends the same string). The guest does open the movie
 * it chose on its own disk, and the IDE disk reports the sectors it reads
 * (media_disk_read); the first read of a movie file's first cluster is the
 * guest opening that movie. When no such read is seen (a guest that streams
 * without reading its disk), media_file() falls back to the first movie on
 * the media tree and says so in its log.
 */
#ifndef MEDIA_H
#define MEDIA_H
#include <stddef.h>
#include <stdint.h>

/* Forget the remembered movie and the disk map. Call once at startup,
 * before the guest can read a file. */
void media_init(void);

/* Remember the guest's mp_selectplay payload (the passthru stream). This
 * firmware's payload carries no file name; it is logged for the trace. */
void media_select(const char *payload);

/* The guest read n sectors at lba through the IDE disk. Parse the iPod disk's
 * partition table, FAT32 volume and folders, and remember a movie whose first
 * cluster was just read. Called for every guest disk read. */
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf);

/* Counts movie-file reads: the player can start decoding when this changes
 * after a select, because the guest has then opened its movie. */
int media_serial(void);

/* The host file to play: the last movie the guest read on its disk, or the
 * first movie on the media tree when the guest read none. Returns 0 with out
 * filled, -1 when there is no movie at all. */
int media_file(char *out, size_t out_len);

#endif
