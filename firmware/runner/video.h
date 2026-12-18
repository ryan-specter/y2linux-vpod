/* The host movie service behind the VideoCore media-player commands.
 *
 * The retail player sends "mp_selectplay" with a passthru stream and no file
 * name, then opens its movie; a select therefore only arms the decoder, and
 * the media service's record of the guest's own file read (media.h) names
 * what plays. This model has no VideoCore code, so the runner spawns
 * podium-video (a host decoder built on libavcodec) and sends its frames to
 * the app. See dev_bcm.c for the text commands and podium-video.c for the
 * decoder. */
#ifndef VIDEO_H
#define VIDEO_H
#include <stdint.h>

/* Remember the guest's mp_selectplay payload; the media service owns the
 * file identity (see media.h). */
void video_select(const char *payload);

/* Arm decoding after a select: start when the guest's own movie read names a
 * file, or after a short wait when it never reads one. 0 unless a decoder is
 * already running. */
int video_start(void);

/* Resume or replay the film that is playing (mp_play): starts immediately
 * from the media's last movie read, without the select's wait. */
int video_play(void);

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

/* Install the Classic plane sink (s5l8702_video_write_rgb565) at startup.
 * Without one, frames go to frameout as on VideoCore. */
void video_set_sink(int (*sink)(const uint8_t *, int, int));

/* Classic/Rockbox have no VideoCore select command. The guest programming its
 * own planar video plane is the start signal; a movie-file read is the second
 * one. `plane_active` is s5l8702_video_plane()'s result for this tick;
 * `dsp_jobs` is the guest's audio DSP job count, which stops while the
 * guest's Play/Pause key has the film paused. Starts or restarts the decoder,
 * follows the guest's pause, then polls it. Called from housekeeping. */
void video_classic_tick(int plane_active, uint64_t dsp_jobs);

unsigned video_frames(void);        /* frames put on the panel */
int video_audio_rate(void);         /* the movie's audio rate in Hz, 0 when idle */
int video_duration_ms(void);
int video_elapsed_ms(void);
const char *video_state(void);      /* playing, suspended, eof, idle */
#endif
