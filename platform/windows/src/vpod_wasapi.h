/* WASAPI shared-mode PCM audio output for vPod on Windows.
 * Consumes raw signed 16-bit LE stereo PCM from the runner's AUDIO_OUT stream
 * and adapts cleanly when IPE1 kind 5 (FRAMEOUT_EVENT_AUDIO_RATE) changes rate. */
#ifndef VPOD_WASAPI_H
#define VPOD_WASAPI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VpodWasapi VpodWasapi;

VpodWasapi *vpod_wasapi_open(uint32_t sample_rate_hz);
void        vpod_wasapi_set_rate(VpodWasapi *ctx, uint32_t sample_rate_hz);
void        vpod_wasapi_set_volume(VpodWasapi *ctx, uint32_t packed_cb);
void        vpod_wasapi_set_host_volume(VpodWasapi *ctx, float gain);
void        vpod_wasapi_write(VpodWasapi *ctx, const int16_t *stereo_pcm, uint32_t frames);
void        vpod_wasapi_close(VpodWasapi *ctx);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_WASAPI_H */
