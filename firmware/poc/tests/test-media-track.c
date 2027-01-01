/* The track the guest opened: media.c follows the guest's own disk reads on
 * a FAT32 volume, the same record that identifies a movie. This builds a
 * synthetic iPod volume in memory (MBR, BPB, iPod_Control/Music/F08 with a
 * song and a movie, long-name entries) and feeds the sectors the guest reads
 * while it resolves the path and opens a file. Checks: folder reads identify
 * nothing; the first read of an audio file's first cluster is that track
 * (volume path + serial); a movie read is still a movie and does not move the
 * track; a repeat read advances the serial; a non-media file is ignored;
 * media_init() forgets everything. No player, no disk, no guest.
 *
 * Build and run: sh firmware/poc/tests/test-media-track.sh
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "media.c"

#define PART_LBA 8u
#define RESERVED 2u
#define NFATS    1u
#define FAT_SECS 4u
#define DATA_LBA (PART_LBA + RESERVED + NFATS * FAT_SECS)

static uint8_t disk[64][512];

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* one 32-byte short-name directory entry */
static void sfn(uint8_t *e, const char *base, const char *ext, uint8_t attr, uint32_t cluster) {
    memset(e, ' ', 11);
    for (int i = 0; base[i] && i < 8; i++) e[i] = (uint8_t)base[i];
    for (int i = 0; ext[i] && i < 3; i++) e[8 + i] = (uint8_t)ext[i];
    e[11] = attr;
    wr16(e + 20, (uint16_t)(cluster >> 16));
    wr16(e + 26, (uint16_t)cluster);
}

static uint8_t sfn_checksum(const uint8_t *e) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + e[i]);
    return sum;
}

/* Write a long-name entry (one 13-unit part) before the short entry, so the
 * path keeps its mixed case the way a real iPod folder does. */
static void lfn1(uint8_t *lfn, uint8_t *e, const char *name) {
    static const int pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    memset(lfn, 0, 32);
    lfn[0] = 0x41;                       /* last and only part */
    lfn[11] = 0x0f;
    lfn[13] = sfn_checksum(e);
    for (int i = 0; i < 13; i++) {
        uint16_t c = (uint8_t)name[i] ? (uint8_t)name[i] : 0;
        if (i > (int)strlen(name)) c = 0xffff;
        wr16(lfn + pos[i], c);
    }
}

/* add one file or folder entry to a folder cluster: LFN part then 8.3 entry */
static void add_entry(uint8_t *sec, int slot, const char *lfn_name, const char *base,
                      const char *ext, uint8_t attr, uint32_t cluster) {
    uint8_t *e = sec + (slot + 1) * 32;
    sfn(e, base, ext, attr, cluster);
    if (lfn_name) lfn1(sec + slot * 32, e, lfn_name);
}

static void feed(uint64_t lba) {
    media_disk_read(lba, 1, disk[lba]);
}

int main(void) {
    char out[512];
    memset(disk, 0, sizeof disk);

    /* MBR: one FAT32 partition (type 0x0b) at PART_LBA */
    disk[0][0x1be + 4] = 0x0b;
    wr32(disk[0] + 0x1be + 8, PART_LBA);

    /* BPB: 512-byte sectors, 1 per cluster, 2 reserved, 1 FAT of 4 sectors,
     * root cluster 2 */
    uint8_t *b = disk[PART_LBA];
    wr16(b + 11, 512);
    b[13] = 1;
    wr16(b + 14, RESERVED);
    b[16] = NFATS;
    wr32(b + 36, FAT_SECS);
    wr32(b + 44, 2);

    /* FAT: every chain is one cluster (end of chain) */
    for (uint32_t c = 2; c < 10; c++) wr32(disk[PART_LBA + RESERVED] + c * 4, 0x0fffffffu);

    /* root: iPod_Control (cluster 3) */
    add_entry(disk[DATA_LBA + 0], 0, "iPod_Control", "IPOD_C~1", "", 0x10, 3);
    /* iPod_Control: Music (cluster 4) */
    add_entry(disk[DATA_LBA + 1], 0, "Music", "MUSIC", "", 0x10, 4);
    /* Music: F08 (cluster 5) */
    add_entry(disk[DATA_LBA + 2], 0, "F08", "F08", "", 0x10, 5);
    /* F08: song.mp3 (cluster 6), movie.m4v (cluster 7), notes.txt (cluster 8) */
    add_entry(disk[DATA_LBA + 3], 0, "song.mp3", "SONG", "MP3", 0x20, 6);
    add_entry(disk[DATA_LBA + 3], 2, "movie.m4v", "MOVIE", "M4V", 0x20, 7);
    add_entry(disk[DATA_LBA + 3], 4, "notes.txt", "NOTES", "TXT", 0x20, 8);

    media_init();
    feed(0);                                     /* MBR */
    feed(PART_LBA);                              /* boot sector */
    feed(DATA_LBA + 0);                          /* root */
    feed(DATA_LBA + 1);                          /* iPod_Control */
    feed(DATA_LBA + 2);                          /* Music */
    feed(DATA_LBA + 3);                          /* F08 */
    assert(media_track_serial() == 0);           /* folder reads identify nothing */
    assert(media_track_path(out, sizeof out) < 0);
    assert(media_serial() == 0);

    feed(DATA_LBA + 4);                          /* song.mp3 first cluster */
    assert(media_track_serial() == 1);
    assert(media_track_path(out, sizeof out) == 0);
    assert(strcmp(out, "iPod_Control/Music/F08/song.mp3") == 0);
    assert(media_serial() == 0);                 /* a track is not a movie */
    assert(media_current(out, sizeof out) < 0);

    feed(DATA_LBA + 5);                          /* movie.m4v first cluster */
    assert(media_serial() == 1);
    assert(media_current(out, sizeof out) == 0);
    assert(strstr(out, "movie.m4v") != NULL);
    assert(media_track_serial() == 1);           /* a movie does not move the track */
    assert(media_track_path(out, sizeof out) == 0);
    assert(strcmp(out, "iPod_Control/Music/F08/song.mp3") == 0);

    feed(DATA_LBA + 6);                          /* notes.txt is not media */
    assert(media_serial() == 1 && media_track_serial() == 1);

    feed(DATA_LBA + 4);                          /* the guest opens the song again */
    assert(media_track_serial() == 2);

    media_init();
    assert(media_track_serial() == 0);
    assert(media_track_path(out, sizeof out) < 0);

    printf("test-media-track: PASS\n");
    return 0;
}
