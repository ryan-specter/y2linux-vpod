/* The S5L8702's H.264 picture decoder (the block at 0x39800000, "VPU-B").
 *
 * The block decodes one picture at a time. The driver has already parsed the
 * parameter sets and the slice headers; it hands over one descriptor per slice
 * that points at the first macroblock's bits, a table of reference pictures in
 * list order, and the planes to write. The block raises interrupt 35 when the
 * picture is in memory. Everything about time (when a picture is shown, pause,
 * seek) stays with the driver, so any firmware that programs the block gets its
 * film from here.
 *
 * vpu.c holds the decoder and the thread that stands in for the block's own
 * clock domain; s5l8702.c reads the registers and raises the interrupt. */
#ifndef VPU_H
#define VPU_H
#include <stdint.h>

#define VPU_MAX_SLICES 10       /* the descriptor table is 0x140 bytes, 32 a slice */
#define VPU_MAX_REFS   16       /* list 0 of a baseline picture */

/* One 4:2:0 picture in guest memory. y is NULL when there is none. */
struct vpu_planes { uint8_t *y, *cb, *cr; };

/* One slice as the driver describes it. */
struct vpu_slice {
    const uint8_t *data;        /* slice data with its emulation-prevention bytes */
    uint32_t len;               /* bytes at data */
    uint32_t bit;               /* where the first macroblock starts in data[0], 0..7 */
    /* w0: slice number << 21 | macroblocks << 10 | slice type (0 P, 2 I) << 6 | QP.
     * w1: chroma QP offset (8 bits, signed) << 15 | constrained intra prediction << 14 |
     *     (list 0 entries - 1) << 10 | disable_deblocking_filter_idc << 8 |
     *     alpha offset / 2 (4 bits, signed) << 4 | beta offset / 2 (4 bits, signed). */
    uint32_t w0, w1;
};

/* One picture to decode. */
struct vpu_job {
    int mb_w, mb_h;             /* macroblocks across and down, 1..63 */
    int y_stride, c_stride;     /* bytes between lines, for every picture of the job */
    struct vpu_planes out[2];   /* [1] is a second copy; y NULL when it is off */
    struct vpu_planes ref[VPU_MAX_REFS];
    int n_slices;
    struct vpu_slice slice[VPU_MAX_SLICES];
};

/* Decode one picture on the calling thread. Returns the number of macroblocks
 * that could not be decoded (0 = the whole picture is right); those show the
 * first reference picture instead. */
int vpu_decode(const struct vpu_job *job);

/* Decode on the block's own thread. The planes, references and slice data must
 * stay valid until vpu_finished() returns 1. Returns 0, or -1 when a picture
 * is still being decoded. */
int vpu_submit(const struct vpu_job *job);

/* 1 once for each submitted picture that is finished, with vpu_decode()'s
 * result in *bad; 0 while it is being decoded or when there is none. */
int vpu_finished(int *bad);

/* Stop the picture being decoded, if any, and wait until nothing writes to its
 * planes any more. It is not reported by vpu_finished(). */
void vpu_abort(void);

/* Called on the decoder's thread after each picture, to wake a sleeping core. */
void vpu_set_wake(void (*wake)(void));
#endif
