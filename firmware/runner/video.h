/* The host movie service behind the VideoCore media-player commands.
 *
 * The retail player names the stream with "mp_selectplay" and starts
 * decoding on that select (it does not send "mp_play"); the chip's own
 * mplayer.vll would decode it. This model has no
 * VideoCore code, so the runner spawns podium-video (a host decoder built on
 * libavcodec) and sends its frames to the app. See dev_bcm.c for the text
 * commands and podium-video.c for the decoder. */
#ifndef VIDEO_H
#define VIDEO_H
#include <stdint.h>

/* Remember the file the guest named (guest path, ":" or "/" separated). */
void video_select(const char *guest_path);

/* Start decoding the selected file; 0 on success. */
int video_start(void);

/* Stop the decoder and forget the file. */
void video_stop(void);

/* Pause or resume the decoder (SIGSTOP/SIGCONT). */
void video_pause(int on);
int video_paused(void);

/* 1 while the decoder owns the panel; the guest's own presents are then
 * not shown, as the chip's video overlay would cover them. */
int video_active(void);

/* Read whatever the decoder has written and send whole frames to the app.
 * Called from the runner's housekeeping. */
void video_poll(void);

unsigned video_frames(void);        /* frames put on the panel */
int video_duration_ms(void);
int video_elapsed_ms(void);
const char *video_state(void);      /* playing, suspended, eof, idle */
#endif
