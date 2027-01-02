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

/* Jump the playing film to an absolute position in milliseconds. Restarts
 * the host decoder at the target and preserves pause state. 0 on success. */
int video_seek(int ms);

/* 1 while the decoder owns the panel; the guest's own presents are then
 * not shown, as the chip's video overlay would cover them. */
int video_active(void);

/* Read whatever the decoder has written and send whole frames to the app.
 * Called from the runner's housekeeping. */
void video_poll(void);

/* Drain the decoder's pipe as far as it takes bytes and send whole frames
 * on. The runner's slice loop calls it between housekeeping ticks, so a
 * frame larger than the pipe (8 KiB on Darwin) keeps moving at 25 fps. */
void video_drain(void);

/* 1 when this host has the podium-video helper the alternative film path
 * spawns; 0 lets the guest's own VPU decode the film. */
int video_host_helper_available(void);

/* Install the Classic plane sink (s5l8702_video_write_rgb565) at startup.
 * Without one, frames go to frameout as on VideoCore. */
void video_set_sink(int (*sink)(const uint8_t *, int, int));

/* Install the Classic planar-YUV sink (s5l8702_video_write_yuv) at startup.
 * When present, the helper is asked for planar YUV420 frames and they go to
 * this sink instead of the RGB565 one, skipping the colour round trip. */
void video_set_yuv_sink(int (*sink)(const uint8_t *, int, int));

/* Install a hook told when the host decoder starts owning the Classic video
 * plane and when it releases it (1 = owns, 0 = idle). The composer uses it to
 * keep stale guest YUV buffers hidden until the decoder writes a frame into
 * the plane the guest currently points at. */
void video_set_host_hook(void (*hook)(int active));

/* Classic/Rockbox have no VideoCore select command. A fresh movie-file read
 * (media_serial advancing) while the guest's planar video plane is up starts
 * the decoder; the plane rising alone is a menu backdrop or home art and must
 * not start the last scanned film. `plane_active` is s5l8702_video_plane()'s
 * result; `plane_valid` is s5l8702_video_frame_valid() (the current plane
 * holds a host-written frame); `dsp_jobs` is the guest's audio DSP job count,
 * which stops while the guest's Play/Pause key has the film paused. Stops the
 * decoder promptly on plane loss or when a stale plane has no host frame,
 * follows the guest's pause, then polls it. Called from housekeeping. */
void video_classic_tick(int plane_active, int plane_valid, uint64_t dsp_jobs);

/* Tell the video service which AAC access unit the guest's DSP just decoded.
 * The service matches it against the file's audio sample table to learn the
 * guest's playback position; it then starts/seeks the host decoder to match
 * and paces frames from that clock. Without an index this is a no-op. */
void video_note_aac(const uint8_t *data, uint32_t len);

/* Classic sound clock: the guest's DSP decoded `frames` PCM frames for the
 * AAC frame video_note_aac last matched, and the guest's I2S output is
 * playing `frames` stereo frames at `rate` Hz. The retail player keeps a
 * look-ahead queue of decoded frames, so the decode position runs ahead of
 * the sound; decoded against played-out frames gives the film time of the
 * audio leaving the guest, which the picture follows. */
void video_note_decoded(unsigned frames, const void *pcm);
void video_note_audio_out(const void *pcm, unsigned frames, unsigned rate);

/* The Classic guest triggered the VPU-B H.264 decoder: the movie player is
 * open, so the parsed movie audio rate may now own the I2S clock. */
void video_note_vpu(void);

unsigned video_frames(void);        /* frames put on the panel */
int video_audio_rate(void);         /* the movie's audio rate in Hz, 0 when idle */
int video_duration_ms(void);
int video_elapsed_ms(void);
const char *video_state(void);      /* playing, suspended, eof, idle */
#endif
