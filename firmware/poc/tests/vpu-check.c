/* vpu-check [-t] STREAM.264 REFERENCE.yuv
 *
 * Decodes a baseline H.264 stream through firmware/runner/vpu.c and compares
 * every picture with another decoder's output, byte for byte.
 *
 * The Classic's video block gets no headers: the guest's own driver reads the
 * parameter sets and slice headers and writes the block a reference table
 * (newest picture first) and one descriptor per slice, with the slice data
 * still carrying its emulation-prevention bytes. This program does that
 * driver's part, so the decoder sees what the hardware would see.
 *
 * -t hands the pictures to the worker thread (vpu_submit/vpu_finished), as
 * the runner does, instead of calling vpu_decode() directly.
 *
 * Exit status 0 when all pictures match. It refuses, with a message, streams
 * whose slice headers need what the guest's driver also has to work out for
 * the block (reordered or long-term references), rather than guess. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "vpu.h"

#define MAX_POOL 18     /* 16 references, the picture being written, one spare */

/* A bit reader over one NAL unit that steps over emulation-prevention bytes
 * and still knows where it stands in the raw bytes. */
struct nal { const uint8_t *p; size_t len, at; int bit, zeros; };

static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("vpu-check: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(2);
}

/* One bit; past the end it reads zeros. */
static unsigned u1(struct nal *n) {
    unsigned v;
    if (!n->bit && n->zeros >= 2 && n->at < n->len && n->p[n->at] == 3) { n->at++; n->zeros = 0; }
    if (n->at >= n->len) return 0;
    v = n->p[n->at] >> (7 - n->bit) & 1u;
    if (++n->bit == 8) {
        n->zeros = n->p[n->at] ? 0 : n->zeros + 1;
        n->bit = 0;
        n->at++;
    }
    return v;
}
static unsigned u(struct nal *n, int bits) { unsigned v = 0; while (bits--) v = v << 1 | u1(n); return v; }
static unsigned ue(struct nal *n) {
    int z = 0;
    while (!u1(n)) if (++z > 31) die("broken Exp-Golomb code");
    return (1u << z) - 1u + u(n, z);
}
static int se(struct nal *n) { unsigned v = ue(n); return v & 1u ? (int)(v / 2u + 1u) : -(int)(v / 2u); }

/* What the parameter sets say; one of each is all these streams carry. */
static struct { int mb_w, mb_h, w, h, frame_num_bits, poc_type, poc_bits, delta_poc_zero, max_ref; } sps;
static struct { int poc_present, n_ref, qp, chroma_off, deblock_ctl, constrained, redundant; } pps;

static void read_sps(struct nal *n) {
    int crop[4] = {0};
    if (u(n, 8) != 66) die("not baseline");
    u(n, 16);
    ue(n);
    sps.frame_num_bits = (int)ue(n) + 4;
    sps.poc_type = (int)ue(n);
    if (sps.poc_type == 0) sps.poc_bits = (int)ue(n) + 4;
    else if (sps.poc_type == 1) {
        sps.delta_poc_zero = (int)u1(n);
        se(n); se(n);
        for (unsigned i = ue(n); i; i--) se(n);
    }
    sps.max_ref = (int)ue(n);
    u1(n);
    sps.mb_w = (int)ue(n) + 1;
    sps.mb_h = (int)ue(n) + 1;
    if (!u1(n)) die("interlaced");
    u1(n);
    if (u1(n)) for (int i = 0; i < 4; i++) crop[i] = (int)ue(n) * 2;
    sps.w = sps.mb_w * 16 - crop[0] - crop[1];
    sps.h = sps.mb_h * 16 - crop[2] - crop[3];
    if (crop[0] || crop[2]) die("cropped on the left or the top");
}

static void read_pps(struct nal *n) {
    ue(n); ue(n);
    if (u1(n)) die("CABAC");
    pps.poc_present = (int)u1(n);
    if (ue(n)) die("slice groups");
    pps.n_ref = (int)ue(n) + 1;
    ue(n);
    if (u1(n)) die("weighted prediction");
    u(n, 2);
    pps.qp = se(n) + 26;
    se(n);
    pps.chroma_off = se(n);
    pps.deblock_ctl = (int)u1(n);
    pps.constrained = (int)u1(n);
    pps.redundant = (int)u1(n);
}

static struct vpu_planes pool[MAX_POOL];    /* the picture memory */
static int refs[16], n_refs;                /* pool slots, newest first */
static struct vpu_job job;
static int is_ref, is_idr, cur;             /* the open picture's nal_ref_idc and kind, its slot */
static int first_mb[VPU_MAX_SLICES + 1];
static FILE *ref_file;
static int pictures, wrong, threaded;
static double seconds;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Compare one plane; returns 0 and prints the first difference when it differs. */
static int same(const char *name, const uint8_t *got, int stride, const uint8_t *want, int w, int h, int mb) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (got[y * stride + x] != want[y * w + x]) {
                printf("picture %d: %s differs at %d,%d (macroblock %d,%d): %d, not %d\n", pictures, name,
                       x, y, x / mb, y / mb, got[y * stride + x], want[y * w + x]);
                return 0;
            }
    return 1;
}

/* Decode the picture whose slices have been collected, compare it, and keep
 * it as the newest reference when the stream says so. */
static void picture_end(void) {
    static uint8_t *want;
    size_t y_size = (size_t)(sps.w * sps.h), c_size = y_size / 4;
    int bad = 0, total = sps.mb_w * sps.mb_h;
    double t;

    if (!job.n_slices) return;
    first_mb[job.n_slices] = total;
    for (int i = 0; i < job.n_slices; i++)
        job.slice[i].w0 |= (uint32_t)i << 21 | (uint32_t)(first_mb[i + 1] - first_mb[i]) << 10;
    t = now();
    if (threaded) {
        if (vpu_submit(&job) < 0) die("the decoder is busy");
        while (!vpu_finished(&bad)) usleep(100);
    } else {
        bad = vpu_decode(&job);
    }
    seconds += now() - t;
    if (!want) want = malloc(y_size + 2 * c_size);
    if (fread(want, 1, y_size + 2 * c_size, ref_file) != y_size + 2 * c_size) die("the reference is shorter than the stream");
    if (bad) printf("picture %d: %d macroblocks not decoded\n", pictures, bad);
    if (bad | !(same("luma", job.out[0].y, job.y_stride, want, sps.w, sps.h, 16) &&
                same("cb", job.out[0].cb, job.c_stride, want + y_size, sps.w / 2, sps.h / 2, 8) &&
                same("cr", job.out[0].cr, job.c_stride, want + y_size + c_size, sps.w / 2, sps.h / 2, 8)))
        if (++wrong >= 3) die("giving up after three wrong pictures");
    pictures++;
    if (is_ref) {                           /* sliding window */
        if (n_refs == sps.max_ref) n_refs--;
        memmove(refs + 1, refs, (size_t)n_refs * sizeof refs[0]);
        refs[0] = cur;
        n_refs++;
    }
    job.n_slices = 0;
}

/* Start a picture: a free slot to write, and the reference table. */
static void picture_begin(void) {
    size_t y_size, c_size;
    job.mb_w = sps.mb_w;
    job.mb_h = sps.mb_h;
    job.y_stride = sps.mb_w * 16 + 48;      /* not the width, so a mix-up shows */
    job.c_stride = sps.mb_w * 8 + 16;
    y_size = (size_t)(job.y_stride * sps.mb_h * 16);
    c_size = (size_t)(job.c_stride * sps.mb_h * 8);
    if (is_idr) n_refs = 0;
    for (cur = 0; cur < MAX_POOL; cur++) {
        int used = 0;
        for (int i = 0; i < n_refs; i++) used |= refs[i] == cur;
        if (!used) break;
    }
    if (!pool[cur].y) {
        pool[cur].y = malloc(y_size);
        pool[cur].cb = malloc(c_size);
        pool[cur].cr = malloc(c_size);
    }
    memset(pool[cur].y, 0x5a, y_size);      /* what is left undecoded must not look right */
    memset(pool[cur].cb, 0x5a, c_size);
    memset(pool[cur].cr, 0x5a, c_size);
    memset(job.out, 0, sizeof job.out);
    job.out[0] = pool[cur];
    for (int i = 0; i < 16; i++) job.ref[i] = pool[n_refs ? refs[i < n_refs ? i : n_refs - 1] : cur];
}

static void slice(struct nal *n, int type, int ref_idc) {
    int first = (int)ue(n), kind = (int)ue(n), n_ref = pps.n_ref, qp, idc = 0, a = 0, b = 0;
    struct vpu_slice *s;

    if (first == 0) {
        picture_end();
        is_ref = ref_idc;
        is_idr = type == 5;
        picture_begin();
    }
    if (job.n_slices == VPU_MAX_SLICES) die("more than %d slices", VPU_MAX_SLICES);
    ue(n);
    u(n, sps.frame_num_bits);
    if (type == 5) ue(n);
    if (sps.poc_type == 0) { u(n, sps.poc_bits); if (pps.poc_present) se(n); }
    else if (sps.poc_type == 1 && !sps.delta_poc_zero) { se(n); if (pps.poc_present) se(n); }
    if (pps.redundant) ue(n);
    if (kind % 5 == 0) {
        if (u1(n)) n_ref = (int)ue(n) + 1;
        if (u1(n)) die("reordered references");
    } else if (kind % 5 != 2) die("slice type %d", kind);
    if (ref_idc) {
        if (type == 5) { if (u(n, 2) & 1u) die("long-term reference"); }
        else if (u1(n)) die("adaptive reference marking");
    }
    qp = pps.qp + se(n);
    if (pps.deblock_ctl && (idc = (int)ue(n)) != 1) { a = se(n); b = se(n); }
    s = &job.slice[job.n_slices];
    first_mb[job.n_slices++] = first;
    s->data = n->p + n->at;
    s->len = (uint32_t)(n->len - n->at);
    s->bit = (uint32_t)n->bit;
    s->w0 = (uint32_t)kind << 6 | (uint32_t)qp;
    s->w1 = ((uint32_t)pps.chroma_off & 0xffu) << 15 | (uint32_t)pps.constrained << 14 | (uint32_t)(n_ref - 1) << 10 |
            (uint32_t)idc << 8 | ((uint32_t)a & 0xfu) << 4 | ((uint32_t)b & 0xfu);
}

int main(int argc, char **argv) {
    uint8_t *data;
    long size;
    FILE *f = NULL;

    if (argc > 1 && !strcmp(argv[1], "-t")) { threaded = 1; argv++; argc--; }
    if (argc != 3 || !(f = fopen(argv[1], "rb")) || !(ref_file = fopen(argv[2], "rb"))) die("usage: vpu-check [-t] STREAM.264 REFERENCE.yuv");
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    data = malloc((size_t)size + 4);
    if (fread(data, 1, (size_t)size, f) != (size_t)size) die("cannot read %s", argv[1]);
    memcpy(data + size, "\0\0\1", 3);
    for (long i = 0, start = -1; i <= size; i++) {
        if (data[i] || data[i + 1] || data[i + 2] != 1) continue;
        if (start >= 0) {
            long end = i;
            uint8_t *copy;
            struct nal n;
            while (end > start && !data[end - 1]) end--;
            /* An own block per unit, so that a sanitizer sees any read past it. */
            copy = malloc((size_t)(end - start));
            memcpy(copy, data + start, (size_t)(end - start));
            n = (struct nal){ copy, (size_t)(end - start), 1, 0, 0 };
            switch (copy[0] & 0x1f) {
            case 7: picture_end(); read_sps(&n); free(copy); break;
            case 8: picture_end(); read_pps(&n); free(copy); break;
            case 1: case 5: slice(&n, copy[0] & 0x1f, copy[0] >> 5 & 3); break;  /* the job points into it */
            default: free(copy);
            }
        }
        start = i + 3;
        i += 2;
    }
    picture_end();
    if (fgetc(ref_file) != EOF) die("the reference has more pictures than the stream");
    printf("%s: %d pictures of %dx%d, %d wrong, %.1f a second\n", wrong ? "FAIL" : "ok", pictures, sps.w, sps.h, wrong,
           pictures / seconds);
    return wrong != 0;
}
