/* iridium-gpu.h -- the optional Mali-400 (Lima) display presenter.
 *
 * The presenter is deliberately separate from the guest and from the CPU
 * scaler.  If opening the Lima render node, the EGL/GBM context or the
 * MediaTek KMS page flip fails, iridium_gpu_open() returns NULL and the
 * caller keeps using scale_frame()/FBIOPAN_DISPLAY.
 */
#ifndef IRIDIUM_GPU_H
#define IRIDIUM_GPU_H

#include <stddef.h>
#include <stdint.h>

struct iridium_gpu;

/* Open the GPU path.  width/height are the output (480x360).  On failure
 * returns NULL and writes a short reason to why. */
struct iridium_gpu *iridium_gpu_open(int width, int height,
                                     char *why, size_t why_size);

/* Present one 320x240 guest RGB565 frame, or one XRGB8888 status/menu frame.
 * Returns 0 when the frame was rendered and the page flip completed, -1 when
 * the caller must fall back to the CPU scaler. */
int iridium_gpu_present_565(struct iridium_gpu *gpu, const uint16_t *pixels,
                            int width, int height);
/* Present the same guest frame 1:1 in the centre of the output with black
 * borders and nearest-neighbour sampling (guest upscaling off). */
int iridium_gpu_present_565_native(struct iridium_gpu *gpu,
                                   const uint16_t *pixels,
                                   int width, int height);
int iridium_gpu_present_xrgb(struct iridium_gpu *gpu, const uint32_t *pixels,
                             int width, int height);
/* Native-size, centred, nearest-neighbour XRGB presentation (upscaling off). */
int iridium_gpu_present_xrgb_native(struct iridium_gpu *gpu,
                                    const uint32_t *pixels,
                                    int width, int height);

/* Restore the original CRTC and release every GPU/KMS resource.  Safe on a
 * partially initialised presenter and on NULL. */
void iridium_gpu_close(struct iridium_gpu *gpu);

#endif
