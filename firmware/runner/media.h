/* The movie the host should play: one owner for the file identity.
 *
 * The retail mplayer's select names only a passthru stream ("mp_selectplay
 * passthru:0 0"), so the file is not in the command: the first number is the
 * stream (it rises with each movie played in a session) and the second is the
 * start position, not a file. The guest does open the movie it chose on its
 * own disk, and the IDE disk reports the sectors it reads (media_disk_read);
 * the first read of a movie file's first cluster is the guest opening that
 * movie. That record is tied to the select: a read from before the select is
 * not this select's identity, and media_file() then uses the first movie on
 * the media tree with an explicit log line. The record follows a FAT32
 * volume; a Mac-formatted (HFS+) volume has no FAT folder table, so its
 * movies use only that fallback for now. A folder is followed through its
 * whole cluster chain: the guest's own FAT-sector reads are kept, so an
 * entry in any later cluster of a full Music folder resolves to its file.
 * A folder whose chain FAT sectors the guest never read, or whose chain runs
 * past the 64-cluster walk bound, stays unknown beyond its first cluster,
 * and such a selection reaches the fallback. The fallback itself scans one
 * folder level below its root (movies directly in a folder or in that
 * folder's subfolders).
 */
#ifndef MEDIA_H
#define MEDIA_H
#include <stddef.h>
#include <stdint.h>

/* Forget the remembered movie and the disk map. Call once at startup,
 * before the guest can read a file. */
void media_init(void);

/* Remember the guest's mp_selectplay payload (the passthru stream). This
 * firmware's payload carries no file name; it is logged for the trace, and
 * marks which disk reads can belong to this select. */
void media_select(const char *payload);

/* The guest read n sectors at lba through the IDE disk. Parse the iPod disk's
 * partition table, FAT32 volume and folders, and remember a movie whose first
 * cluster was just read. Called for every guest disk read. */
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf);

/* Counts movie-file reads: the player can start decoding when this changes
 * after a select, because the guest has then opened its movie. */
int media_serial(void);

/* The host file for this select: the movie the guest read after the select,
 * or the first movie on the media tree when it read none after it. Returns 0
 * with out filled, -1 when there is no movie at all. */
int media_file(char *out, size_t out_len);

/* The last movie the guest read, for replaying the film that is playing
 * (mp_play). Returns 0 with out filled, -1 when no movie was ever read. */
int media_current(char *out, size_t out_len);

/* The music track the guest opened: the first read of an audio file's first
 * cluster on the same FAT volume record as a movie. media_track_path() fills
 * the volume-relative path ("iPod_Control/Music/F08/song.mp3") and returns 0,
 * or -1 before any track was read. media_track_serial() counts track opens
 * since the start (0 before the first one). The host resolves the metadata
 * from the drive's own iTunesDB for this path; the guest is never touched. */
int media_track_serial(void);
int media_track_path(char *out, size_t out_len);

#endif
