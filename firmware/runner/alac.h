/* ALAC (Apple Lossless) decoder for the Classic audio DSP model.
 *
 * Derived from Apple's ALAC reference decoder, Copyright (c) 2011 Apple Inc.,
 * licensed under the Apache License, Version 2.0 (see licenses/THIRD-PARTY.md).
 * The packet syntax is ALACDecoder::Decode() of that package; the arithmetic
 * (adaptive Golomb, predictor, matrix unmix) is its ag_dec.c, dp_dec.c and
 * matrix_dec.c, included in alac.c under their original names.
 *
 * The runner uses this for the DSP's ALAC program (codec mode 3): the guest
 * posts one ALAC packet per job and reads 16-bit PCM back from the slot. */
#ifndef VPOD_ALAC_H
#define VPOD_ALAC_H
#include <stdint.h>

typedef struct {
    int ready;
    unsigned bit_depth, pb, mb, kb, num_channels, max_run, frame_length;
    int32_t *mixU, *mixV, *pred;
    uint16_t *shift;
    unsigned cap;
} vpod_alac_t;

/* Configure from the parameter block's values (bit depth, pb, mb, kb) and
 * the channel count the packet declares. Returns 1 on success. */
int vpod_alac_open(vpod_alac_t *d, unsigned bit_depth, unsigned pb, unsigned mb,
                   unsigned kb, unsigned channels, unsigned frame_length);
void vpod_alac_close(vpod_alac_t *d);

/* Decode one ALAC packet into interleaved 16-bit samples (d->num_channels
 * per frame). Returns frames written (0 on error). */
unsigned vpod_alac_decode(vpod_alac_t *d, const uint8_t *in, uint32_t n,
                          int16_t *out, unsigned max_frames);
#endif
