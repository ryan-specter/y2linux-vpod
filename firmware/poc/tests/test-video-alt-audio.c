#define _GNU_SOURCE
/* Alternate Audio track support in the movie audio clock index.
 *
 * The guest firmware decodes the selected AAC track itself. The host decoder
 * only needs the sample table of every audio track so the picture follows the
 * selected track's clock. This builds no real movie: the shell test hands it
 * an MP4 with two AAC tracks (48 kHz and 44.1 kHz), the number of audio
 * packets, and an ADTS copy of the second track. It checks that video.c
 * indexed both tracks and that an AAC frame from the second track matches the
 * index, moves the picture clock past the first track and selects 44.1 kHz.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "media.h"
#include "video.c"

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{
    (void)p; (void)w; (void)h; (void)s; (void)b;
}
void media_init(void) {}
void media_select(const char *payload) { (void)payload; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf)
{
    (void)lba; (void)n; (void)buf;
}
int media_serial(void) { return 0; }
int media_file(char *out, size_t out_len) { (void)out; (void)out_len; return -1; }
int media_current(char *out, size_t out_len) { (void)out; (void)out_len; return -1; }

/* One ADTS access unit from an ffmpeg -f adts copy: strip the 7-byte header
 * and hand the raw AAC frame to the audio clock, as the guest's DSP does. */
static int feed_adts_frame(FILE *f, int skip_frames) {
    for (;;) {
        uint8_t h[7];
        if (fread(h, 1, 7, f) != 7) return 0;
        assert(h[0] == 0xff && (h[1] & 0xf0) == 0xf0);
        int prot_absent = h[1] & 1;
        size_t len = (size_t)((h[3] & 3) << 11) | ((size_t)h[4] << 3) | (h[5] >> 5);
        size_t hdr = prot_absent ? 7 : 9;
        assert(len >= hdr && len < (1u << 20));
        if (!prot_absent) {
            uint8_t crc[2];
            assert(fread(crc, 1, 2, f) == 2);
        }
        uint8_t *frame = malloc(len);
        assert(frame != NULL);
        assert(fread(frame, 1, len - hdr, f) == len - hdr);
        if (skip_frames-- > 0) { free(frame); continue; }
        video_note_aac(frame, (uint32_t)(len - hdr));
        free(frame);
        return 1;
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: test-video-alt-audio <movie> <packets> <track2-adts>\n");
        return 2;
    }
    int expected = atoi(argv[2]);
    assert(mp4_prepare(argv[1]) == 1);
    assert(g_idx_valid && g_idx && g_idx_n == expected);
    assert(g_idx_tracks == 2);

    int n48 = 0, n441 = 0, late441 = 0;
    for (int i = 0; i < g_idx_n; i++) {
        if (g_idx[i].rate == 48000) n48++;
        if (g_idx[i].rate == 44100) {
            n441++;
            if (g_idx[i].pts_ms > 3000) late441++;
        }
    }
    assert(n48 > 0 && n441 > 0 && late441 > 0);

    /* A frame from track 2, after track 1 has ended, drives the picture
     * clock past 2 s and switches the output to track 2's sample rate. */
    g_audio_rate = 48000;
    FILE *f = fopen(argv[3], "rb");
    assert(f != NULL);
    int frames = feed_adts_frame(f, 100);
    fclose(f);
    assert(frames == 1);
    assert(g_audio_pts_valid);
    assert(g_audio_pts_ms > 2000);
    assert(g_audio_rate == 44100);
    printf("test-video-alt-audio: ok (%d samples, %d at 48k, %d at 44.1k, track2 pts %d ms)\n",
           g_idx_n, n48, n441, g_audio_pts_ms);
    return 0;
}
