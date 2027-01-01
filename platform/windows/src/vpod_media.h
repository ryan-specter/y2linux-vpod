/* Now Playing / media keys helpers for the vPod Windows host.
 *
 * The shared contract is docs/MEDIA-INTEGRATION.md: the runner reports the
 * track the guest opened in $RUNNER_TMP/nowplaying (line 1 the volume path,
 * line 2 the serial), sends FRAMEOUT_EVENT_TRACK (9) and
 * FRAMEOUT_EVENT_PLAYSTATE (10); metadata comes from the drive's own
 * iTunesDB (read-only). Media commands route to the shared input bytes:
 * active (foreground) -> Click Wheel buttons, background -> Mikey centre.
 * The pure helpers have no Windows dependency so they run in the portable
 * tests. */
#ifndef VPOD_MEDIA_H
#define VPOD_MEDIA_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char title[128];
    char artist[128];
    char album[128];
    char genre[64];
    char location[256];
    int  duration_ms;
} VpodMediaTrack;

/* Media commands the host media surface can issue. */
enum {
    VPOD_MEDIA_NONE = 0,
    VPOD_MEDIA_PLAY,
    VPOD_MEDIA_PAUSE,
    VPOD_MEDIA_PLAYPAUSE,
    VPOD_MEDIA_NEXT,
    VPOD_MEDIA_PREVIOUS,
    VPOD_MEDIA_STOP
};

/* Parse the mhsd type 1 dataset of an iTunesDB buffer. Returns the number of
 * tracks read (<= max). Only title/artist/album/genre/location/duration are
 * kept; the file is never modified. */
int vpod_media_parse_itunesdb(const unsigned char *db, size_t len,
                              VpodMediaTrack *tracks, int max);

/* Read <drive>/iPod_Control/iTunes/iTunesDB (read-only) into tracks. */
int vpod_media_read_tracks(const char *drive, VpodMediaTrack *tracks, int max);

/* Look one volume path up (exact path first, then a unique basename). The
 * input may use ':' separators as the guest spells them. Returns 0 on a hit. */
int vpod_media_lookup(const char *drive, const char *volume_path, VpodMediaTrack *out);

/* $RUNNER_TMP/nowplaying: line 1 the volume path, line 2 the serial.
 * Returns 0 when a path was read. */
int vpod_media_parse_nowplaying(const char *text, char *path, size_t cap, int *serial);

/* Volume attenuation in cB (FRAMEOUT_EVENT_VOLUME value: left | right << 16,
 * 0xffff = mute) to the host slider percent: 10^(-cb / 2000), 0 at mute. */
int vpod_media_volume_percent(unsigned value);

/* Input bytes for one media command, applied to the routing table:
 * active -> Click Wheel press byte ('P', 'F', 'B'); background -> 'K' for
 * play/pause; a play while already playing or a pause while paused sends
 * nothing. Returns the number of bytes written (0, 1 or 2) and, for a Click
 * Wheel press, sets *release to the byte to send after the press delay. */
int vpod_media_command_bytes(int command, int active, int playing,
                             unsigned char *out, unsigned char *release);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_MEDIA_H */
