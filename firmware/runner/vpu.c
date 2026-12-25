/* The S5L8702's H.264 picture decoder; see vpu.h for the contract.
 *
 * What the block takes is H.264 baseline as the iPod plays it: I and P slices,
 * CAVLC, 4:2:0, frames only, one slice group. Section and table numbers in the
 * comments are those of ITU-T H.264. A picture is reconstructed first and
 * deblocked as a whole afterwards, because intra prediction reads unfiltered
 * neighbours. */
#include "vpu.h"
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

/* ---------- tables ---------- */

/* coeff_token (table 9-5), one row of codes per TotalCoeff, TrailingOnes 0..3
 * within it; "-" is a combination that cannot occur. nC of 8 and more is a
 * plain 6-bit code. */
static const char *const coeff_token_codes[4] = {
    /* 0 <= nC < 2 */
    "1 - - - 000101 01 - - "
    "00000111 000100 001 - 000000111 00000110 0000101 00011 "
    "0000000111 000000110 00000101 000011 00000000111 0000000110 000000101 0000100 "
    "0000000001111 00000000110 0000000101 00000100 0000000001011 0000000001110 00000000101 000000100 "
    "0000000001000 0000000001010 0000000001101 0000000100 00000000001111 00000000001110 0000000001001 00000000100 "
    "00000000001011 00000000001010 00000000001101 0000000001100 000000000001111 000000000001110 00000000001001 00000000001100 "
    "000000000001011 000000000001010 000000000001101 00000000001000 0000000000001111 000000000000001 000000000001001 000000000001100 "
    "0000000000001011 0000000000001110 0000000000001101 000000000001000 0000000000000111 0000000000001010 0000000000001001 0000000000001100 "
    "0000000000000100 0000000000000110 0000000000000101 0000000000001000",
    /* 2 <= nC < 4 */
    "11 - - - 001011 10 - - "
    "000111 00111 011 - 0000111 001010 001001 0101 "
    "00000111 000110 000101 0100 00000100 0000110 0000101 00110 "
    "000000111 00000110 00000101 001000 00000001111 000000110 000000101 000100 "
    "00000001011 00000001110 00000001101 0000100 000000001111 00000001010 00000001001 000000100 "
    "000000001011 000000001110 000000001101 00000001100 000000001000 000000001010 000000001001 00000001000 "
    "0000000001111 0000000001110 0000000001101 000000001100 0000000001011 0000000001010 0000000001001 0000000001100 "
    "0000000000111 00000000001011 0000000000110 0000000001000 00000000001001 00000000001000 00000000001010 0000000000001 "
    "00000000000111 00000000000110 00000000000101 00000000000100",
    /* 4 <= nC < 8 */
    "1111 - - - 001111 1110 - - "
    "001011 01111 1101 - 001000 01100 01110 1100 "
    "0001111 01010 01011 1011 0001011 01000 01001 1010 "
    "0001001 001110 001101 1001 0001000 001010 001001 1000 "
    "00001111 0001110 0001101 01101 00001011 00001110 0001010 001100 "
    "000001111 00001010 00001101 0001100 000001011 000001110 00001001 00001100 "
    "000001000 000001010 000001101 00001000 0000001101 000000111 000001001 000001100 "
    "0000001001 0000001100 0000001011 0000001010 0000000101 0000001000 0000000111 0000000110 "
    "0000000001 0000000100 0000000011 0000000010",
    /* chroma DC */
    "01 - - - 000111 1 - - "
    "000100 000110 001 - 000011 0000011 0000010 000101 "
    "000010 00000011 00000010 0000000",
};

/* total_zeros (tables 9-7 and 9-8) for TotalCoeff 1..15, values 0, 1, 2 ... */
static const char *const total_zeros_codes[15] = {
    "1 011 010 0011 0010 00011 00010 000011 000010 0000011 0000010 00000011 00000010 000000011 000000010 000000001",
    "111 110 101 100 011 0101 0100 0011 0010 00011 00010 000011 000010 000001 000000",
    "0101 111 110 101 0100 0011 100 011 0010 00011 00010 000001 00001 000000",
    "00011 111 0101 0100 110 101 100 0011 011 0010 00010 00001 00000",
    "0101 0100 0011 111 110 101 100 011 0010 00001 0001 00000",
    "000001 00001 111 110 101 100 011 010 0001 001 000000",
    "000001 00001 101 100 011 11 010 0001 001 000000",
    "000001 0001 00001 011 11 10 010 001 000000",
    "000001 000000 0001 11 10 001 01 00001",
    "00001 00000 001 11 10 01 0001",
    "0000 0001 001 010 1 011",
    "0000 0001 01 1 001",
    "000 001 1 01",
    "00 01 1",
    "0 1",
};

/* total_zeros of a chroma DC block (table 9-9) for TotalCoeff 1..3. */
static const char *const chroma_zeros_codes[3] = { "1 01 001 000", "1 01 00", "1 0" };

/* run_before (table 9-10) for zerosLeft 1..6 and more than 6. */
static const char *const run_before_codes[7] = {
    "1 0",
    "1 01 00",
    "11 10 01 00",
    "11 10 01 001 000",
    "11 10 011 010 001 000",
    "11 000 001 011 010 101 100",
    "111 110 101 100 011 010 001 0001 00001 000001 0000001 00000001 000000001 0000000001 00000000001",
};

/* A code table indexed by the next bits of the stream: value << 8 | length,
 * length 0 for bits that start no code. */
static uint16_t vlc_token[3][1 << 16], vlc_token_dc[1 << 8];
static uint16_t vlc_zeros[15][1 << 9], vlc_zeros_dc[3][1 << 3], vlc_run[7][1 << 11];

/* coded_block_pattern for each me(v) code (table 9-4): intra 4x4, then inter. */
static const uint8_t cbp_map[48][2] = {
    {47, 0}, {31,16}, {15, 1}, { 0, 2}, {23, 4}, {27, 8}, {29,32}, {30, 3},
    { 7, 5}, {11,10}, {13,12}, {14,15}, {39,47}, {43, 7}, {45,11}, {46,13},
    {16,14}, { 3, 6}, { 5, 9}, {10,31}, {12,35}, {19,37}, {21,42}, {26,44},
    {28,33}, {35,34}, {37,36}, {42,40}, {44,39}, { 1,43}, { 2,45}, { 4,46},
    { 8,17}, {17,18}, {18,20}, {20,24}, {24,19}, { 6,21}, { 9,26}, {22,28},
    {25,23}, {32,27}, {33,29}, {34,30}, {36,22}, {40,25}, {38,38}, {41,41},
};

/* Frame zigzag: coefficient number to y * 4 + x. */
static const uint8_t zigzag[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };

/* The luma 4x4 blocks in coding order as y * 4 + x, and the way back. */
static const uint8_t blk_raster[16] = { 0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15 };
static const uint8_t raster_blk[16] = { 0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15 };

/* normAdjust (equation 8-315) for QP % 6: corners, centre positions, the rest. */
static const uint8_t norm[6][3] = {
    {10, 16, 13}, {11, 18, 14}, {13, 20, 16}, {14, 23, 18}, {16, 25, 20}, {18, 29, 23},
};

/* QPc for qPi 30..51 (table 8-15); below 30 they are equal. */
static const uint8_t chroma_qp_tab[22] = {
    29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37, 37, 38, 38, 38, 39, 39, 39, 39,
};

/* Deblocking thresholds alpha and beta for indexA/indexB 0..51 (table 8-16). */
static const uint8_t alpha_tab[52] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 4, 5, 6, 7, 8, 9, 10, 12, 13,
    15, 17, 20, 22, 25, 28, 32, 36, 40, 45, 50, 56, 63, 71, 80, 90, 101, 113, 127, 144,
    162, 182, 203, 226, 255, 255,
};
static const uint8_t beta_tab[52] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
    6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18,
};
/* tC0 for bS 1, 2, 3 (table 8-17). */
static const uint8_t tc0_tab[52][3] = {
    {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0},
    {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,1},
    {0,0,1}, {0,0,1}, {0,0,1}, {0,1,1}, {0,1,1}, {1,1,1}, {1,1,1}, {1,1,1}, {1,1,1},
    {1,1,2}, {1,1,2}, {1,1,2}, {1,1,2}, {1,2,3}, {1,2,3}, {2,2,3}, {2,2,4}, {2,3,4},
    {2,3,4}, {3,3,5}, {3,4,6}, {3,4,6}, {4,5,7}, {4,5,8}, {4,6,9}, {5,7,10}, {6,8,11},
    {6,8,13}, {7,10,14}, {8,11,16}, {9,12,18}, {10,13,20}, {11,15,23}, {13,17,25},
};

/* Fill one lookup table of 1 << bits entries from a string of codes. Value v is
 * the v-th code of the string. */
static void vlc_build(uint16_t *tab, int bits, const char *codes) {
    unsigned v = 0;
    for (const char *p = codes; *p; v++) {
        unsigned code = 0, len = 0;
        if (*p == '-') p++;
        else for (; *p == '0' || *p == '1'; p++, len++) code = code << 1 | (unsigned)(*p - '0');
        if (len) {
            unsigned first = code << ((unsigned)bits - len);
            for (unsigned i = 0; i < 1u << ((unsigned)bits - len); i++)
                tab[first + i] = (uint16_t)(v << 8 | len);
        }
        while (*p == ' ') p++;
    }
}

/* Build every code table, once. */
static void vlc_init(void) {
    for (int i = 0; i < 3; i++) vlc_build(vlc_token[i], 16, coeff_token_codes[i]);
    vlc_build(vlc_token_dc, 8, coeff_token_codes[3]);
    for (int i = 0; i < 15; i++) vlc_build(vlc_zeros[i], 9, total_zeros_codes[i]);
    for (int i = 0; i < 3; i++) vlc_build(vlc_zeros_dc[i], 3, chroma_zeros_codes[i]);
    for (int i = 0; i < 7; i++) vlc_build(vlc_run[i], 11, run_before_codes[i]);
}

/* ---------- decoder state ---------- */

enum mb_kind { MB_INTER, MB_I4, MB_I16, MB_PCM };

/* What later macroblocks and the deblocking filter need to know of one. */
struct mb {
    int16_t mv[16][2];          /* per 4x4 block (y * 4 + x), quarter samples */
    int8_t  ref[4];             /* per 8x8 block: list 0 index, -1 for intra */
    uint8_t nnz[24];            /* coefficients per 4x4 block: 16 luma, 4 Cb, 4 Cr */
    uint8_t mode[16];           /* intra 4x4 prediction mode; 2 (DC) in every other kind */
    uint8_t slice;              /* slice of the picture, 0xff = not decoded */
    uint8_t kind;
    uint8_t qp;                 /* luma QP the deblocking filter uses */
};

/* The bits of one slice, emulation prevention removed. */
struct bits { const uint8_t *p; uint32_t pos, end; };

/* Per-slice fields of a descriptor, unpacked. */
struct slice_par { int qp, chroma_off, constrained, n_ref, filter_off, alpha, beta; };

struct dec {
    const struct vpu_job *job;
    struct mb *mb;              /* mb_w * mb_h */
    size_t mb_cap;
    uint8_t *rbsp;              /* the slice in b */
    size_t rbsp_cap;
    struct bits b;
    struct slice_par sp[VPU_MAX_SLICES];
    int8_t same_ref[VPU_MAX_REFS];  /* first list entry that names the same picture */
    /* the macroblock being decoded */
    int cur_slice, x, y, qp;
    struct mb *m, *a, *bm, *c, *d; /* it, left, above, above right, above left; NULL when unavailable */
    int16_t coef[24][16];       /* 16 luma in raster order, 4 Cb, 4 Cr; zero between macroblocks */
    int16_t dc_y[16], dc_c[2][4];
};

static struct dec g_dec;
static volatile int g_abort;    /* vpu_abort(): give up at the next macroblock row */

/* ---------- bits ---------- */

/* The next 32 bits, left aligned. The buffer has 8 zero bytes behind its end. */
static inline uint32_t bits_peek(const struct bits *b) {
    const uint8_t *p = b->p + (b->pos >> 3);
    unsigned s = b->pos & 7u;
    uint32_t v = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    return s ? v << s | p[4] >> (8u - s) : v;
}

/* Read n bits, 1..32. Past the end the stream reads as zeros and pos stops
 * growing, so a damaged slice cannot walk out of the buffer. */
static inline uint32_t bits_get(struct bits *b, unsigned n) {
    uint32_t v = bits_peek(b) >> (32u - n);
    b->pos += n;
    if (b->pos > b->end) b->pos = b->end + 1u;
    return v;
}

/* ue(v): an unsigned Exp-Golomb number. */
static unsigned bits_ue(struct bits *b) {
    uint32_t v = bits_peek(b);
    unsigned zeros = v ? (unsigned)__builtin_clz(v) : 32u;
    if (zeros > 15u) {                  /* no syntax element of a slice is this large */
        b->pos = b->end + 1u;
        return 0;
    }
    return bits_get(b, 2u * zeros + 1u) - 1u;
}

/* se(v): a signed Exp-Golomb number. */
static int bits_se(struct bits *b) {
    unsigned v = bits_ue(b);
    return v & 1u ? (int)((v + 1u) >> 1) : -(int)(v >> 1);
}

/* Read one code of a table with the given index width. -1 for bits that start none. */
static inline int bits_vlc(struct bits *b, const uint16_t *tab, unsigned width) {
    unsigned e = tab[bits_peek(b) >> (32u - width)];
    if (!e) { b->pos = b->end + 1u; return -1; }
    bits_get(b, e & 0xffu);
    return (int)(e >> 8);
}

/* 1 once the slice has been read past its end. */
static inline int bits_over(const struct bits *b) { return b->pos > b->end; }

/* Point b at a slice with its emulation-prevention bytes (00 00 03) removed.
 * Returns 0, or -1 without memory. */
static int slice_open(struct dec *d, const struct vpu_slice *s) {
    if (d->rbsp_cap < (size_t)s->len + 8u) {
        uint8_t *p = realloc(d->rbsp, (size_t)s->len + 8u);
        if (!p) return -1;
        d->rbsp = p;
        d->rbsp_cap = (size_t)s->len + 8u;
    }
    uint8_t *o = d->rbsp;
    int zeros = 0;
    for (uint32_t i = 0; i < s->len; i++) {
        uint8_t v = s->data[i];
        if (zeros >= 2 && v == 3u) { zeros = 0; continue; }
        zeros = v ? 0 : zeros + 1;
        *o++ = v;
    }
    memset(o, 0, 8);
    d->b.p = d->rbsp;
    d->b.pos = s->bit & 7u;
    d->b.end = (uint32_t)(o - d->rbsp) * 8u;
    return 0;
}

/* ---------- residual ---------- */

static inline int clip3(int lo, int hi, int v) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint8_t clip8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* Chroma QP for a luma QP and the picture's offset. */
static inline int chroma_qp(int qp, int off) {
    int q = clip3(0, 51, qp + off);
    return q < 30 ? q : chroma_qp_tab[q - 30];
}

/* Read one block (9.2): up to max coefficients into out[scan[first + n]], each
 * multiplied by its entry of mul (NULL: as coded). nc is the neighbours' count,
 * -1 for chroma DC. Returns the number of coefficients, or -1. */
static int residual(struct dec *d, int16_t *out, const uint8_t *scan, const int *mul,
                    int nc, int first, int max) {
    struct bits *b = &d->b;
    int level[16];
    int tok;
    if (nc < 0) tok = bits_vlc(b, vlc_token_dc, 8);
    else if (nc < 8) tok = bits_vlc(b, vlc_token[nc < 2 ? 0 : nc < 4 ? 1 : 2], 16);
    else {
        /* 6 bits: TotalCoeff - 1 and TrailingOnes, with 000011 for an empty block */
        unsigned v = bits_get(b, 6);
        tok = v == 3u ? 0 : (int)(v + 4u);
    }
    if (tok < 0) return -1;
    int total = tok >> 2, ones = tok & 3;
    if (!total) return 0;
    if (total > max || ones > total) { b->pos = b->end + 1u; return -1; }

    int suffix = total > 10 && ones < 3;
    for (int i = 0; i < total; i++) {
        if (i < ones) { level[i] = bits_get(b, 1) ? -1 : 1; continue; }
        uint32_t v = bits_peek(b);
        int prefix = v ? __builtin_clz(v) : 32;
        if (prefix > 15) { b->pos = b->end + 1u; return -1; }
        bits_get(b, (unsigned)prefix + 1u);
        int code = prefix << suffix;
        int size = prefix == 15 ? 12 : prefix == 14 && !suffix ? 4 : suffix;
        if (size) code += (int)bits_get(b, (unsigned)size);
        if (prefix == 15 && !suffix) code += 15;
        if (i == ones && ones < 3) code += 2;
        level[i] = code & 1 ? (-code - 1) >> 1 : (code + 2) >> 1;
        if (!suffix) suffix = 1;
        if (abs(level[i]) > 3 << (suffix - 1) && suffix < 6) suffix++;
    }

    int left = 0;
    if (total < max) {
        left = nc < 0 ? bits_vlc(b, vlc_zeros_dc[total - 1], 3)
                      : bits_vlc(b, vlc_zeros[total - 1], 9);
        if (left < 0 || left + total > max) { b->pos = b->end + 1u; return -1; }
    }
    int at = first + left + total - 1;
    for (int i = 0; i < total; i++) {
        int pos = scan[at];
        out[pos] = (int16_t)(mul ? level[i] * mul[pos] : level[i]);
        at--;
        if (left && i < total - 1) {
            int run = bits_vlc(b, vlc_run[left > 6 ? 6 : left - 1], 11);
            if (run < 0 || run > left) { b->pos = b->end + 1u; return -1; }
            left -= run;
            at -= run;
        }
    }
    return total;
}

/* The multipliers of one QP, by coefficient position. */
static void scale_set(int *mul, int qp) {
    for (int i = 0; i < 16; i++) {
        int odd = (i & 1) + (i >> 2 & 1);
        mul[i] = norm[qp % 6][odd == 0 ? 0 : odd == 2 ? 1 : 2] << (qp / 6);
    }
}

/* nC for a block from the counts beside it, -1 for a neighbour that is not there. */
static inline int nc_of(int na, int nb) {
    if (na >= 0 && nb >= 0) return (na + nb + 1) >> 1;
    return na >= 0 ? na : nb >= 0 ? nb : 0;
}

/* nC of luma block (bx, by), or of a chroma block of plane c (1 Cb, 2 Cr). */
static int nc_block(const struct dec *d, int c, int bx, int by) {
    int w = c ? 2 : 4, base = c ? 12 + 4 * c : 0;
    int na = bx ? d->m->nnz[base + by * w + bx - 1] : d->a ? d->a->nnz[base + by * w + w - 1] : -1;
    int nb = by ? d->m->nnz[base + (by - 1) * w + bx] : d->bm ? d->bm->nnz[base + (w - 1) * w + bx] : -1;
    return nc_of(na, nb);
}

/* Read every coefficient of a macroblock. Returns 0, or -1 on damage. */
static int residual_mb(struct dec *d, int cbp, int i16) {
    static const uint8_t dc_scan[4] = { 0, 1, 2, 3 };
    struct mb *m = d->m;
    int mul[16];
    scale_set(mul, d->qp);
    if (i16 && residual(d, d->dc_y, zigzag, NULL, nc_block(d, 0, 0, 0), 0, 16) < 0) return -1;
    for (int k = 0; k < 16; k++) {
        if (!(cbp >> (k >> 2) & 1)) continue;
        int r = blk_raster[k];
        int n = residual(d, d->coef[r], zigzag, mul, nc_block(d, 0, r & 3, r >> 2), i16, 16 - i16);
        if (n < 0) return -1;
        m->nnz[r] = (uint8_t)n;
    }
    if (!(cbp & 0x30)) return 0;
    for (int c = 0; c < 2; c++)
        if (residual(d, d->dc_c[c], dc_scan, NULL, -1, 0, 4) < 0) return -1;
    if (!(cbp & 0x20)) return 0;
    scale_set(mul, chroma_qp(d->qp, d->sp[d->cur_slice].chroma_off));
    for (int c = 0; c < 2; c++)
        for (int k = 0; k < 4; k++) {
            int n = residual(d, d->coef[16 + 4 * c + k], zigzag, mul, nc_block(d, c + 1, k & 1, k >> 1), 1, 15);
            if (n < 0) return -1;
            m->nnz[16 + 4 * c + k] = (uint8_t)n;
        }
    return 0;
}

/* Inverse 4x4 transform (8.5.12), added to the prediction at p; clears c. */
static void idct_add(uint8_t *p, int stride, int16_t *c) {
    int t[16];
    for (int i = 0; i < 4; i++) {
        const int16_t *r = c + 4 * i;
        int e0 = r[0] + r[2], e1 = r[0] - r[2];
        int e2 = (r[1] >> 1) - r[3], e3 = r[1] + (r[3] >> 1);
        t[4 * i] = e0 + e3; t[4 * i + 1] = e1 + e2;
        t[4 * i + 2] = e1 - e2; t[4 * i + 3] = e0 - e3;
    }
    for (int i = 0; i < 4; i++) {
        int e0 = t[i] + t[8 + i], e1 = t[i] - t[8 + i];
        int e2 = (t[4 + i] >> 1) - t[12 + i], e3 = t[4 + i] + (t[12 + i] >> 1);
        p[i] = clip8(p[i] + ((e0 + e3 + 32) >> 6));
        p[stride + i] = clip8(p[stride + i] + ((e1 + e2 + 32) >> 6));
        p[2 * stride + i] = clip8(p[2 * stride + i] + ((e1 - e2 + 32) >> 6));
        p[3 * stride + i] = clip8(p[3 * stride + i] + ((e0 - e3 + 32) >> 6));
    }
    memset(c, 0, 16 * sizeof *c);
}

/* Luma DC of an intra 16x16 macroblock (8.5.10) into the blocks' first
 * coefficients. dc_y is in zigzag positions, y * 4 + x, and is cleared. */
static void luma_dc(struct dec *d) {
    int t[16];
    int mul = norm[d->qp % 6][0] * 16 << (d->qp / 6);
    for (int i = 0; i < 4; i++) {
        const int16_t *r = d->dc_y + 4 * i;
        int a = r[0] + r[1], b = r[0] - r[1], c = r[2] + r[3], e = r[2] - r[3];
        t[4 * i] = a + c; t[4 * i + 1] = a - c; t[4 * i + 2] = b - e; t[4 * i + 3] = b + e;
    }
    for (int i = 0; i < 4; i++) {
        int a = t[i] + t[4 + i], b = t[i] - t[4 + i], c = t[8 + i] + t[12 + i], e = t[8 + i] - t[12 + i];
        int v[4] = { a + c, a - c, b - e, b + e };
        for (int j = 0; j < 4; j++) d->coef[4 * j + i][0] = (int16_t)((v[j] * mul + 32) >> 6);
    }
    memset(d->dc_y, 0, sizeof d->dc_y);
}

/* Chroma DC of both planes (8.5.11) into the blocks' first coefficients. */
static void chroma_dc(struct dec *d) {
    int qp = chroma_qp(d->qp, d->sp[d->cur_slice].chroma_off);
    int mul = norm[qp % 6][0] * 16 << (qp / 6);
    for (int c = 0; c < 2; c++) {
        int16_t *s = d->dc_c[c];
        int a = s[0] + s[1], b = s[0] - s[1], e = s[2] + s[3], f = s[2] - s[3];
        int v[4] = { a + e, b + f, a - e, b - f };
        for (int k = 0; k < 4; k++) d->coef[16 + 4 * c + k][0] = (int16_t)(v[k] * mul >> 5);
        memset(s, 0, 4 * sizeof *s);
    }
}

/* ---------- intra prediction ---------- */

/* 1 when macroblock n may be read for intra prediction. */
static inline int intra_ok(const struct dec *d, const struct mb *n) {
    return n && (n->kind != MB_INTER || !d->sp[d->cur_slice].constrained);
}

/* Predict one 4x4 block (8.3.1.2). have: bit 0 left, 1 above, 2 above right,
 * 3 above left. A mode that needs samples which are not there reads grey. */
static void intra4(uint8_t *p, int s, int mode, unsigned have) {
    uint8_t e[13];              /* left bottom to top [0..3], corner [4], above [5..12] */
    memset(e, 128, sizeof e);
    if (have & 1u) for (int i = 0; i < 4; i++) e[3 - i] = p[i * s - 1];
    if (have & 8u) e[4] = p[-s - 1];
    if (have & 2u) {
        memcpy(e + 5, p - s, 4);
        if (have & 4u) memcpy(e + 9, p - s + 4, 4);
        else memset(e + 9, p[-s + 3], 4);
    }
    const uint8_t *t = e + 5;
    #define F3(i) ((e[(i) - 1] + 2 * e[i] + e[(i) + 1] + 2) >> 2)
    #define F2(i) ((e[(i) - 1] + e[i] + 1) >> 1)
    switch (mode) {
    case 0:
        for (int y = 0; y < 4; y++) memcpy(p + y * s, t, 4);
        break;
    case 1:
        for (int y = 0; y < 4; y++) memset(p + y * s, e[3 - y], 4);
        break;
    case 3:                     /* down left */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++)
            p[y * s + x] = (uint8_t)(x + y == 6 ? (t[6] + 3 * t[7] + 2) >> 2
                                                : (t[x + y] + 2 * t[x + y + 1] + t[x + y + 2] + 2) >> 2);
        break;
    case 4:                     /* down right */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++)
            p[y * s + x] = (uint8_t)F3(4 + x - y);
        break;
    case 5:                     /* vertical right */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int z = 2 * x - y, i = 5 + x - (y >> 1);
            p[y * s + x] = (uint8_t)(z < -1 ? F3(5 - y) : z & 1 ? F3(i - 1) : F2(i));
        }
        break;
    case 6:                     /* horizontal down */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int z = 2 * y - x, i = 4 - y + (x >> 1);
            p[y * s + x] = (uint8_t)(z < -1 ? F3(3 + x) : z & 1 ? F3(i) : F2(i));
        }
        break;
    case 7:                     /* vertical left */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int i = x + (y >> 1);
            p[y * s + x] = (uint8_t)(y & 1 ? (t[i] + 2 * t[i + 1] + t[i + 2] + 2) >> 2
                                           : (t[i] + t[i + 1] + 1) >> 1);
        }
        break;
    case 8:                     /* horizontal up */
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int z = x + 2 * y, i = 3 - y - (x >> 1);
            p[y * s + x] = (uint8_t)(z > 5 ? e[0] : z == 5 ? (e[1] + 3 * e[0] + 2) >> 2
                                           : z & 1 ? F3(i - 1) : F2(i));
        }
        break;
    default: {                  /* DC */
        int sum = 0, n = 0;
        if (have & 1u) { for (int i = 0; i < 4; i++) sum += e[i]; n += 4; }
        if (have & 2u) { for (int i = 0; i < 4; i++) sum += t[i]; n += 4; }
        int v = n == 8 ? (sum + 4) >> 3 : n ? (sum + 2) >> 2 : 128;
        for (int y = 0; y < 4; y++) memset(p + y * s, v, 4);
    } }
    #undef F3
    #undef F2
}

/* Plane prediction for a 16x16 luma or 8x8 chroma block (8.3.3.4, 8.3.4.4). */
static void intra_plane(uint8_t *p, int s, int n) {
    int half = n / 2, h = 0, v = 0;
    for (int i = 1; i <= half; i++) {
        h += i * (p[-s + half - 1 + i] - p[-s + half - 1 - i]);
        v += i * (p[(half - 1 + i) * s - 1] - p[(half - 1 - i) * s - 1]);
    }
    int b = n == 16 ? (5 * h + 32) >> 6 : (34 * h + 32) >> 6;
    int c = n == 16 ? (5 * v + 32) >> 6 : (34 * v + 32) >> 6;
    int a = 16 * (p[(n - 1) * s - 1] + p[-s + n - 1]);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            p[y * s + x] = clip8((a + b * (x - half + 1) + c * (y - half + 1) + 16) >> 5);
}

/* Fill an n x n block with the mean of what is there above and to the left. */
static void intra_dc(uint8_t *p, int s, int n, const uint8_t *above, const uint8_t *left) {
    int sum = 0, cnt = 0;
    if (above) { for (int i = 0; i < n; i++) sum += above[i]; cnt += n; }
    if (left) { for (int i = 0; i < n; i++) sum += left[i * s]; cnt += n; }
    int v = cnt ? (sum + cnt / 2) / cnt : 128;
    for (int y = 0; y < n; y++) memset(p + y * s, v, (size_t)n);
}

/* Predict a 16x16 luma macroblock: 0 vertical, 1 horizontal, 2 DC, 3 plane. */
static void intra16(const struct dec *d, uint8_t *p, int s, int mode) {
    int up = intra_ok(d, d->bm), left = intra_ok(d, d->a);
    if (mode == 0 && up) for (int y = 0; y < 16; y++) memcpy(p + y * s, p - s, 16);
    else if (mode == 1 && left) for (int y = 0; y < 16; y++) memset(p + y * s, p[y * s - 1], 16);
    else if (mode == 3 && up && left && intra_ok(d, d->d)) intra_plane(p, s, 16);
    else intra_dc(p, s, 16, up ? p - s : NULL, left ? p - 1 : NULL);
}

/* Predict one 8x8 chroma plane: 0 DC, 1 horizontal, 2 vertical, 3 plane. */
static void intra_chroma(const struct dec *d, uint8_t *p, int s, int mode) {
    int up = intra_ok(d, d->bm), left = intra_ok(d, d->a);
    if (mode == 1 && left) for (int y = 0; y < 8; y++) memset(p + y * s, p[y * s - 1], 8);
    else if (mode == 2 && up) for (int y = 0; y < 8; y++) memcpy(p + y * s, p - s, 8);
    else if (mode == 3 && up && left && intra_ok(d, d->d)) intra_plane(p, s, 8);
    else for (int k = 0; k < 4; k++) {
        int x = (k & 1) * 4, y = (k >> 1) * 4;
        const uint8_t *a = up ? p - s + x : NULL, *l = left ? p + y * s - 1 : NULL;
        /* the block above right leans on the line above, the one below left on the left */
        if (k == 1 && a) l = NULL;
        if (k == 2 && l) a = NULL;
        intra_dc(p + y * s + x, s, 4, a, l);
    }
}

/* ---------- inter prediction ---------- */

/* Copy a w x h block at (x, y) of a plane, repeating the picture's edges. */
static void edge_copy(uint8_t *out, int os, const uint8_t *src, int s, int x, int y,
                      int w, int h, int pw, int ph) {
    for (int j = 0; j < h; j++) {
        const uint8_t *row = src + clip3(0, ph - 1, y + j) * s;
        for (int i = 0; i < w; i++) out[j * os + i] = row[clip3(0, pw - 1, x + i)];
    }
}

/* Six-tap half-sample filter along step, before rounding. */
static inline int tap6(const uint8_t *p, int st) {
    return p[-2 * st] - 5 * p[-st] + 20 * p[0] + 20 * p[st] - 5 * p[2 * st] + p[3 * st];
}

/* Half samples between horizontal (st 1) or vertical (st = stride) neighbours. */
static void half1(uint8_t *restrict o, const uint8_t *restrict p, int s, int st, int w, int h) {
    for (int y = 0; y < h; y++, o += 16, p += s)
        for (int x = 0; x < w; x++) o[x] = clip8((tap6(p + x, st) + 16) >> 5);
}

/* Half samples in both directions ("j"). */
static void half2(uint8_t *restrict o, const uint8_t *restrict p, int s, int w, int h) {
    int16_t t[21][16];
    for (int y = 0; y < h + 5; y++)
        for (int x = 0; x < w; x++) t[y][x] = (int16_t)tap6(p + (y - 2) * s + x, 1);
    for (int y = 0; y < h; y++, o += 16)
        for (int x = 0; x < w; x++)
            o[x] = clip8((t[y][x] - 5 * t[y + 1][x] + 20 * t[y + 2][x] + 20 * t[y + 3][x]
                          - 5 * t[y + 4][x] + t[y + 5][x] + 512) >> 10);
}

/* Write a block, or the rounded mean of two. */
static void put(uint8_t *restrict o, int os, const uint8_t *restrict a, int as,
                const uint8_t *restrict b, int bs, int w, int h) {
    for (int y = 0; y < h; y++, o += os, a += as) {
        if (!b) { memcpy(o, a, (size_t)w); continue; }
        for (int x = 0; x < w; x++) o[x] = (uint8_t)((a[x] + b[x] + 1) >> 1);
        b += bs;
    }
}

/* Luma samples for one partition (8.4.2.2.1). fx, fy: quarter-sample part. */
static void luma_mc(uint8_t *o, int os, const uint8_t *p, int s, int fx, int fy, int w, int h) {
    uint8_t t0[16 * 16], t1[16 * 16];
    if (!fx && !fy) { put(o, os, p, s, NULL, 0, w, h); return; }
    if (!fy || !fx) {                       /* on a line of whole samples */
        int st = fy ? s : 1, f = fx | fy;
        half1(t0, p, s, st, w, h);
        put(o, os, t0, 16, f == 2 ? NULL : p + (f == 3 ? st : 0), s, w, h);
    } else if (fx != 2 && fy != 2) {        /* between a horizontal and a vertical half */
        half1(t0, p + (fy == 3 ? s : 0), s, 1, w, h);
        half1(t1, p + (fx == 3), s, s, w, h);
        put(o, os, t0, 16, t1, 16, w, h);
    } else {                                /* the centre, or next to it */
        half2(t0, p, s, w, h);
        if (fx == 2 && fy == 2) { put(o, os, t0, 16, NULL, 0, w, h); return; }
        if (fx == 2) half1(t1, p + (fy == 3 ? s : 0), s, 1, w, h);
        else half1(t1, p + (fx == 3), s, s, w, h);
        put(o, os, t0, 16, t1, 16, w, h);
    }
}

/* Chroma samples for one partition (8.4.2.2.2). fx, fy: eighth-sample part. */
static void chroma_mc(uint8_t *restrict o, int os, const uint8_t *restrict p, int s,
                      int fx, int fy, int w, int h) {
    int a = (8 - fx) * (8 - fy), b = fx * (8 - fy), c = (8 - fx) * fy, e = fx * fy;
    for (int y = 0; y < h; y++, o += os, p += s)
        for (int x = 0; x < w; x++)
            o[x] = (uint8_t)((a * p[x] + b * p[x + 1] + c * p[s + x] + e * p[s + x + 1] + 32) >> 6);
}

/* Predict the w x h luma samples at (px, py) of the macroblock, and their
 * chroma, from list 0 entry ref moved by mv. */
static void inter_part(struct dec *d, int px, int py, int w, int h, int ref, const int16_t *mv) {
    const struct vpu_job *j = d->job;
    const struct vpu_planes *r = &j->ref[ref];
    int s = j->y_stride, cs = j->c_stride, pw = j->mb_w * 16, ph = j->mb_h * 16;
    int x = d->x * 16 + px, y = d->y * 16 + py;
    uint8_t *oy = j->out[0].y + y * s + x;
    uint8_t *oc[2] = { j->out[0].cb + y / 2 * cs + x / 2, j->out[0].cr + y / 2 * cs + x / 2 };
    uint8_t tmp[21 * 24];
    if (!r->y) {                /* the list names no picture: grey, as after a reset */
        for (int i = 0; i < h; i++) memset(oy + i * s, 128, (size_t)w);
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < h / 2; i++) memset(oc[c] + i * cs, 128, (size_t)w / 2);
        return;
    }
    int ix = x + (mv[0] >> 2), iy = y + (mv[1] >> 2), fx = mv[0] & 3, fy = mv[1] & 3;
    const uint8_t *p = r->y + iy * s + ix;
    int ps = s;
    if (ix < 2 || iy < 2 || ix + w + 3 > pw || iy + h + 3 > ph) {
        edge_copy(tmp, 24, r->y, s, ix - 2, iy - 2, w + 5, h + 5, pw, ph);
        p = tmp + 2 * 24 + 2;
        ps = 24;
    }
    luma_mc(oy, s, p, ps, fx, fy, w, h);
    ix = x / 2 + (mv[0] >> 3);
    iy = y / 2 + (mv[1] >> 3);
    w /= 2;
    h /= 2;
    for (int c = 0; c < 2; c++) {
        const uint8_t *src = c ? r->cr : r->cb;
        p = src + iy * cs + ix;
        ps = cs;
        if (ix < 0 || iy < 0 || ix + w + 1 > pw / 2 || iy + h + 1 > ph / 2) {
            edge_copy(tmp, 24, src, cs, ix, iy, w + 1, h + 1, pw / 2, ph / 2);
            p = tmp;
            ps = 24;
        }
        chroma_mc(oc[c], cs, p, ps, mv[0] & 7, mv[1] & 7, w, h);
    }
}

/* ---------- motion vectors ---------- */

/* The motion data of the 4x4 block at (bx, by) relative to the macroblock, as a
 * neighbour of block cur (coding order). Returns the reference index, -1 for an
 * intra block, -2 when it is outside the slice or not decoded yet. */
static int mv_neighbour(const struct dec *d, int bx, int by, int cur, const int16_t **mv) {
    static const int16_t zero[2];
    const struct mb *m;
    *mv = zero;
    if (by < 0) m = bx < 0 ? d->d : bx > 3 ? d->c : d->bm;
    else if (bx < 0) m = d->a;
    else if (bx > 3 || raster_blk[by * 4 + bx] > cur) return -2;
    else m = d->m;
    if (!m) return -2;
    bx &= 3;
    by &= 3;
    int ref = m->ref[(by >> 1) * 2 + (bx >> 1)];
    if (ref >= 0) *mv = m->mv[by * 4 + bx];
    return ref;
}

static inline int median(int a, int b, int c) {
    return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
}

/* Predicted motion vector (8.4.1.3) of the partition at block (bx, by), bw
 * blocks wide. shape: 0 median, 1 / 2 upper / lower 16x8, 3 / 4 left / right 8x16. */
static void mv_predict(const struct dec *d, int bx, int by, int bw, int ref, int shape, int *out) {
    const int16_t *a, *b, *c;
    int cur = raster_blk[by * 4 + bx];
    int ra = mv_neighbour(d, bx - 1, by, cur, &a);
    int rb = mv_neighbour(d, bx, by - 1, cur, &b);
    int rc = mv_neighbour(d, bx + bw, by - 1, cur, &c);
    if (rc == -2) rc = mv_neighbour(d, bx - 1, by - 1, cur, &c);
    const int16_t *one = NULL;
    if (shape == 1 && rb == ref) one = b;
    else if ((shape == 2 || shape == 3) && ra == ref) one = a;
    else if (shape == 4 && rc == ref) one = c;
    else if (rb == -2 && rc == -2 && ra != -2) one = a;
    else if ((ra == ref) + (rb == ref) + (rc == ref) == 1) one = ra == ref ? a : rb == ref ? b : c;
    for (int i = 0; i < 2; i++) out[i] = one ? one[i] : median(a[i], b[i], c[i]);
}

/* Store a motion vector for bw x bh blocks at (bx, by). */
static void mv_store(struct mb *m, int bx, int by, int bw, int bh, int mx, int my) {
    for (int y = by; y < by + bh; y++)
        for (int x = bx; x < bx + bw; x++) {
            m->mv[y * 4 + x][0] = (int16_t)mx;
            m->mv[y * 4 + x][1] = (int16_t)my;
        }
}

/* Read one partition's vector difference, store the vector and predict its samples. */
static void inter_read(struct dec *d, int bx, int by, int bw, int bh, int shape) {
    int ref = d->m->ref[(by >> 1) * 2 + (bx >> 1)], p[2];
    mv_predict(d, bx, by, bw, ref, shape, p);
    p[0] += bits_se(&d->b);
    p[1] += bits_se(&d->b);
    mv_store(d->m, bx, by, bw, bh, p[0], p[1]);
    inter_part(d, bx * 4, by * 4, bw * 4, bh * 4, ref, d->m->mv[by * 4 + bx]);
}

/* ref_idx: te(v) over the entries of list 0. -1 for one that is not in the list. */
static int ref_read(struct dec *d) {
    int n = d->sp[d->cur_slice].n_ref;
    if (n < 2) return 0;
    int r = n == 2 ? !bits_get(&d->b, 1) : (int)bits_ue(&d->b);
    return r < n ? r : -1;
}

/* A skipped macroblock: no residual, the vector of 8.4.1.1. */
static void mb_skip(struct dec *d) {
    const int16_t *a, *b;
    int p[2] = { 0, 0 };
    int ra = mv_neighbour(d, -1, 0, 0, &a), rb = mv_neighbour(d, 0, -1, 0, &b);
    if (ra != -2 && rb != -2 && !(ra == 0 && !a[0] && !a[1]) && !(rb == 0 && !b[0] && !b[1]))
        mv_predict(d, 0, 0, 4, 0, 0, p);
    mv_store(d->m, 0, 0, 4, 4, p[0], p[1]);
    inter_part(d, 0, 0, 16, 16, 0, d->m->mv[0]);
}

/* A P macroblock of type 0..4: references, vectors and prediction. Returns 0 or -1. */
static int mb_inter(struct dec *d, int type) {
    struct mb *m = d->m;
    int bad = 0;
    if (type >= 3) {                        /* four 8x8 partitions */
        int sub[4];
        for (int i = 0; i < 4; i++) bad |= (sub[i] = (int)bits_ue(&d->b)) > 3;
        for (int i = 0; i < 4; i++) bad |= (m->ref[i] = (int8_t)(type == 4 ? 0 : ref_read(d))) < 0;
        if (bad) return -1;
        for (int i = 0; i < 4; i++) {
            int x = (i & 1) * 2, y = (i >> 1) * 2;
            int w = sub[i] & 2 ? 1 : 2, h = sub[i] & 1 ? 1 : 2;     /* 8x8, 8x4, 4x8, 4x4 */
            for (int by = y; by < y + 2; by += h)
                for (int bx = x; bx < x + 2; bx += w) inter_read(d, bx, by, w, h, 0);
        }
        return 0;
    }
    int r0 = ref_read(d), r1 = type ? ref_read(d) : r0;
    if (r0 < 0 || r1 < 0) return -1;
    m->ref[0] = (int8_t)r0;
    m->ref[1] = (int8_t)(type == 2 ? r1 : r0);
    m->ref[2] = (int8_t)(type == 1 ? r1 : r0);
    m->ref[3] = (int8_t)r1;
    if (type == 0) inter_read(d, 0, 0, 4, 4, 0);
    else if (type == 1) { inter_read(d, 0, 0, 4, 2, 1); inter_read(d, 0, 2, 4, 2, 2); }
    else { inter_read(d, 0, 0, 2, 4, 3); inter_read(d, 2, 0, 2, 4, 4); }
    return 0;
}

/* ---------- macroblocks and slices ---------- */

/* Read the sixteen intra 4x4 modes, each predicted from the blocks beside it. */
static void modes_read(struct dec *d) {
    struct mb *m = d->m;
    /* a neighbour that may not be read makes both predictions DC; an inter one is DC itself */
    int ok_a = intra_ok(d, d->a), ok_b = intra_ok(d, d->bm);
    for (int k = 0; k < 16; k++) {
        int r = blk_raster[k], x = r & 3, y = r >> 2;
        int pa = x ? m->mode[r - 1] : ok_a ? d->a->mode[r + 3] : -1;
        int pb = y ? m->mode[r - 4] : ok_b ? d->bm->mode[r + 12] : -1;
        int pred = pa < 0 || pb < 0 ? 2 : pa < pb ? pa : pb;
        if (!bits_get(&d->b, 1)) {
            int rem = (int)bits_get(&d->b, 3);
            pred = rem + (rem >= pred);
        }
        m->mode[r] = (uint8_t)pred;
    }
}

/* Predict and add the luma of an intra 4x4 macroblock, block by block. */
static void intra4_mb(struct dec *d, uint8_t *p, int s) {
    int left = intra_ok(d, d->a), up = intra_ok(d, d->bm);
    int upright = intra_ok(d, d->c), corner = intra_ok(d, d->d);
    for (int k = 0; k < 16; k++) {
        int r = blk_raster[k], x = r & 3, y = r >> 2;
        unsigned have = 0;
        if (x || left) have |= 1u;
        if (y || up) have |= 2u;
        if (!y ? (x < 3 ? up : upright) : (x < 3 && raster_blk[r - 3] < k)) have |= 4u;
        if (x && y ? 1 : x ? up : y ? left : corner) have |= 8u;
        uint8_t *q = p + y * 4 * s + x * 4;
        intra4(q, s, d->m->mode[r], have);
        if (d->m->nnz[r]) idct_add(q, s, d->coef[r]);
    }
}

/* Uncoded samples: 384 bytes from the next byte boundary. Returns 0 or -1. */
static int mb_pcm(struct dec *d, uint8_t *const out[3]) {
    struct bits *b = &d->b;
    b->pos = (b->pos + 7u) & ~7u;
    if (b->pos + 384u * 8u > b->end) { b->pos = b->end + 1u; return -1; }
    const uint8_t *p = b->p + (b->pos >> 3);
    for (int y = 0; y < 16; y++, p += 16) memcpy(out[0] + y * d->job->y_stride, p, 16);
    for (int c = 1; c < 3; c++)
        for (int y = 0; y < 8; y++, p += 8) memcpy(out[c] + y * d->job->c_stride, p, 8);
    b->pos += 384u * 8u;
    memset(d->m->nnz, 16, sizeof d->m->nnz);
    d->m->qp = 0;               /* the filter sees no quantiser */
    return 0;
}

/* Decode the coded macroblock at (x, y). inter: 1 in a P slice. Returns 0 or -1. */
static int mb_coded(struct dec *d, int inter, uint8_t *const out[3]) {
    struct mb *m = d->m;
    int s = d->job->y_stride, cs = d->job->c_stride;
    int type = (int)bits_ue(&d->b), cbp, i16 = 0, cmode = 0;
    if (inter && type < 5) {
        if (mb_inter(d, type) < 0) return -1;
        unsigned v = bits_ue(&d->b);
        if (v > 47u) return -1;
        cbp = cbp_map[v][1];
    } else {
        if (inter) type -= 5;
        if (type < 0 || type > 25) return -1;
        memset(m->ref, -1, sizeof m->ref);
        memset(m->mv, 0, sizeof m->mv);
        if (type == 25) { m->kind = MB_PCM; return mb_pcm(d, out); }
        m->kind = type ? MB_I16 : MB_I4;
        if (!type) modes_read(d);
        cmode = (int)bits_ue(&d->b);
        if (cmode > 3) return -1;
        if (type) {
            i16 = 1;
            cbp = ((type - 1) / 4 % 3) << 4 | (type > 12 ? 15 : 0);
        } else {
            unsigned v = bits_ue(&d->b);
            if (v > 47u) return -1;
            cbp = cbp_map[v][0];
        }
    }
    if (cbp || i16) {
        int dq = bits_se(&d->b);
        if (dq < -26 || dq > 25) return -1;
        d->qp = (d->qp + dq + 52) % 52;
        m->qp = (uint8_t)d->qp;
        if (residual_mb(d, cbp, i16) < 0 || bits_over(&d->b)) return -1;
    }
    if (m->kind == MB_I4) intra4_mb(d, out[0], s);
    else {
        if (i16) {
            intra16(d, out[0], s, (type - 1) & 3);
            luma_dc(d);
        }
        for (int r = 0; r < 16; r++)
            if (m->nnz[r] || d->coef[r][0]) idct_add(out[0] + (r >> 2) * 4 * s + (r & 3) * 4, s, d->coef[r]);
    }
    if (m->kind != MB_INTER) for (int c = 1; c < 3; c++) intra_chroma(d, out[c], cs, cmode);
    if (cbp & 0x30) {
        chroma_dc(d);
        for (int k = 0; k < 8; k++)
            if (m->nnz[16 + k] || d->coef[16 + k][0])
                idct_add(out[1 + (k >> 2)] + (k >> 1 & 1) * 4 * cs + (k & 1) * 4, cs, d->coef[16 + k]);
    }
    return bits_over(&d->b) ? -1 : 0;
}

/* Make macroblock n the current one and look up its neighbours in this slice. */
static void mb_enter(struct dec *d, int n) {
    int w = d->job->mb_w;
    d->x = n % w;
    d->y = n / w;
    struct mb *m = d->m = &d->mb[n];
    #define NB(ok, k) ((ok) && n >= (k) && d->mb[n - (k)].slice == d->cur_slice ? &d->mb[n - (k)] : NULL)
    d->a = NB(d->x > 0, 1);
    d->bm = NB(1, w);
    d->c = NB(d->x < w - 1, w - 1);
    d->d = NB(d->x > 0, w + 1);
    #undef NB
    m->kind = MB_INTER;
    m->qp = (uint8_t)d->qp;
    memset(m->ref, 0, sizeof m->ref);
    memset(m->nnz, 0, sizeof m->nnz);
    memset(m->mode, 2, sizeof m->mode);
}

/* Decode count macroblocks from macroblock first. Returns how many are right. */
static int slice_decode(struct dec *d, const struct vpu_slice *s, int first, int count) {
    const struct vpu_job *j = d->job;
    int inter = (s->w0 >> 6 & 0xfu) % 5u != 2u;    /* 2 and 7 are intra slices */
    int run = 0;                            /* skipped macroblocks still to come */
    if (slice_open(d, s) < 0) return 0;
    d->qp = d->sp[d->cur_slice].qp;
    for (int i = 0; i < count; i++) {
        if (g_abort) return i;
        mb_enter(d, first + i);
        uint8_t *out[3] = {
            j->out[0].y + (d->y * j->y_stride + d->x) * 16,
            j->out[0].cb + (d->y * j->c_stride + d->x) * 8,
            j->out[0].cr + (d->y * j->c_stride + d->x) * 8,
        };
        if (inter && !run) run = (int)bits_ue(&d->b) + 1;
        if (bits_over(&d->b)) return i;
        if (inter && --run) mb_skip(d);
        else if (mb_coded(d, inter, out) < 0) {
            memset(d->coef, 0, sizeof d->coef);
            memset(d->dc_y, 0, sizeof d->dc_y);
            memset(d->dc_c, 0, sizeof d->dc_c);
            return i;
        }
        d->m->slice = (uint8_t)d->cur_slice;
    }
    return count;
}

/* ---------- deblocking (8.7) ---------- */

/* Filter one edge of n samples. x: step across the edge, st: step along it;
 * bs: strength for each quarter of the edge. chroma filters one sample a side. */
static void edge_filter(uint8_t *p, int x, int st, int n, const uint8_t bs[4], int ia, int ib, int chroma) {
    int alpha = alpha_tab[ia], beta = beta_tab[ib];
    if (!alpha) return;
    for (int i = 0; i < n; i++, p += st) {
        int s = bs[i * 4 / n];
        if (!s) continue;
        int p0 = p[-x], p1 = p[-2 * x], q0 = p[0], q1 = p[x];
        if (abs(p0 - q0) >= alpha || abs(p1 - p0) >= beta || abs(q1 - q0) >= beta) continue;
        if (chroma) {
            if (s == 4) {
                p[-x] = (uint8_t)((2 * p1 + p0 + q1 + 2) >> 2);
                p[0] = (uint8_t)((2 * q1 + q0 + p1 + 2) >> 2);
            } else {
                int tc = tc0_tab[ia][s - 1] + 1;
                int dl = clip3(-tc, tc, ((q0 - p0) * 4 + p1 - q1 + 4) >> 3);
                p[-x] = clip8(p0 + dl);
                p[0] = clip8(q0 - dl);
            }
            continue;
        }
        int p2 = p[-3 * x], q2 = p[2 * x];
        int ap = abs(p2 - p0) < beta, aq = abs(q2 - q0) < beta;
        if (s == 4) {
            int small = abs(p0 - q0) < (alpha >> 2) + 2;
            if (ap && small) {
                p[-x] = (uint8_t)((p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3);
                p[-2 * x] = (uint8_t)((p2 + p1 + p0 + q0 + 2) >> 2);
                p[-3 * x] = (uint8_t)((2 * p[-4 * x] + 3 * p2 + p1 + p0 + q0 + 4) >> 3);
            } else p[-x] = (uint8_t)((2 * p1 + p0 + q1 + 2) >> 2);
            if (aq && small) {
                p[0] = (uint8_t)((p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3);
                p[x] = (uint8_t)((p0 + q0 + q1 + q2 + 2) >> 2);
                p[2 * x] = (uint8_t)((2 * p[3 * x] + 3 * q2 + q1 + q0 + p0 + 4) >> 3);
            } else p[0] = (uint8_t)((2 * q1 + q0 + p1 + 2) >> 2);
        } else {
            int t0 = tc0_tab[ia][s - 1], tc = t0 + ap + aq;
            int dl = clip3(-tc, tc, ((q0 - p0) * 4 + p1 - q1 + 4) >> 3);
            p[-x] = clip8(p0 + dl);
            p[0] = clip8(q0 - dl);
            if (ap) p[-2 * x] = (uint8_t)(p1 + clip3(-t0, t0, (p2 + ((p0 + q0 + 1) >> 1) - 2 * p1) >> 1));
            if (aq) p[x] = (uint8_t)(q1 + clip3(-t0, t0, (q2 + ((p0 + q0 + 1) >> 1) - 2 * q1) >> 1));
        }
    }
}

/* Filter strength between block pb of macroblock p and block qb of q. */
static int edge_strength(const struct dec *d, const struct mb *p, int pb, const struct mb *q, int qb, int mb_edge) {
    if (p->kind != MB_INTER || q->kind != MB_INTER) return mb_edge ? 4 : 3;
    if (p->nnz[pb] || q->nnz[qb]) return 2;
    int rp = p->ref[(pb >> 3) * 2 + (pb >> 1 & 1)], rq = q->ref[(qb >> 3) * 2 + (qb >> 1 & 1)];
    if (d->same_ref[rp] != d->same_ref[rq]) return 1;
    return abs(p->mv[pb][0] - q->mv[qb][0]) >= 4 || abs(p->mv[pb][1] - q->mv[qb][1]) >= 4;
}

/* Filter every edge of one macroblock: the vertical ones first, left to right,
 * then the horizontal ones, top to bottom. */
static void mb_deblock(const struct dec *d, int n) {
    const struct vpu_job *j = d->job;
    const struct mb *m = &d->mb[n];
    int x = n % j->mb_w, y = n / j->mb_w, s = j->y_stride, cs = j->c_stride;
    if (m->slice == 0xffu) return;
    const struct slice_par *sp = &d->sp[m->slice];
    if (sp->filter_off == 1) return;
    uint8_t *py = j->out[0].y + (y * s + x) * 16;
    uint8_t *pc[2] = { j->out[0].cb + (y * cs + x) * 8, j->out[0].cr + (y * cs + x) * 8 };
    for (int dir = 0; dir < 2; dir++)
        for (int e = 0; e < 4; e++) {
            const struct mb *o = m;
            if (!e) {
                if (dir ? !y : !x) continue;
                o = m - (dir ? j->mb_w : 1);
                if (o->slice == 0xffu || (sp->filter_off == 2 && o->slice != m->slice)) continue;
            }
            uint8_t bs[4];
            int any = 0;
            for (int k = 0; k < 4; k++) {
                int qb = dir ? e * 4 + k : k * 4 + e;
                int pb = dir ? (e ? qb - 4 : qb + 12) : (e ? qb - 1 : qb + 3);
                any |= bs[k] = (uint8_t)edge_strength(d, o, pb, m, qb, !e);
            }
            if (!any) continue;
            int qp = (o->qp + m->qp + 1) >> 1;
            edge_filter(py + e * 4 * (dir ? s : 1), dir ? s : 1, dir ? 1 : s, 16, bs,
                        clip3(0, 51, qp + sp->alpha), clip3(0, 51, qp + sp->beta), 0);
            if (e & 1) continue;            /* chroma has half as many edges */
            qp = (chroma_qp(o->qp, sp->chroma_off) + chroma_qp(m->qp, sp->chroma_off) + 1) >> 1;
            for (int c = 0; c < 2; c++)
                edge_filter(pc[c] + e * 2 * (dir ? cs : 1), dir ? cs : 1, dir ? 1 : cs, 8, bs,
                            clip3(0, 51, qp + sp->alpha), clip3(0, 51, qp + sp->beta), 1);
        }
}

/* ---------- pictures ---------- */

static inline int sext4(uint32_t v) { return (int)((v & 0xfu) ^ 8u) - 8; }

/* Show the first reference picture where macroblock n could not be decoded. */
static void mb_conceal(const struct vpu_job *j, int n) {
    int x = n % j->mb_w * 16, y = n / j->mb_w * 16, s = j->y_stride, cs = j->c_stride;
    const struct vpu_planes *o = &j->out[0], *r = &j->ref[0];
    if (!r->y || r->y == o->y) return;
    for (int i = 0; i < 16; i++) memcpy(o->y + (y + i) * s + x, r->y + (y + i) * s + x, 16);
    for (int i = 0; i < 8; i++) {
        memcpy(o->cb + (y / 2 + i) * cs + x / 2, r->cb + (y / 2 + i) * cs + x / 2, 8);
        memcpy(o->cr + (y / 2 + i) * cs + x / 2, r->cr + (y / 2 + i) * cs + x / 2, 8);
    }
}

int vpu_decode(const struct vpu_job *j) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    struct dec *d = &g_dec;
    size_t n = (size_t)j->mb_w * (size_t)j->mb_h;
    int bad = 0, first = 0;
    pthread_once(&once, vlc_init);
    if (d->mb_cap < n) {
        struct mb *p = realloc(d->mb, n * sizeof *p);
        if (!p) return (int)n;
        d->mb = p;
        d->mb_cap = n;
    }
    d->job = j;
    for (size_t i = 0; i < n; i++) d->mb[i].slice = 0xffu;
    for (int i = 0; i < VPU_MAX_REFS; i++) {
        int k = 0;
        while (j->ref[k].y != j->ref[i].y) k++;
        d->same_ref[i] = (int8_t)k;
    }
    for (int i = 0; i < j->n_slices && first < (int)n; i++) {
        const struct vpu_slice *s = &j->slice[i];
        int count = (int)(s->w0 >> 10 & 0x7ffu);
        d->cur_slice = i;
        d->sp[i] = (struct slice_par){
            .qp = (int)(s->w0 & 0x3fu) % 52, .chroma_off = (int8_t)(s->w1 >> 15 & 0xffu),
            .constrained = (int)(s->w1 >> 14 & 1u), .n_ref = (int)(s->w1 >> 10 & 0xfu) + 1,
            .filter_off = (int)(s->w1 >> 8 & 3u), .alpha = sext4(s->w1 >> 4) * 2, .beta = sext4(s->w1) * 2,
        };
        if (count > (int)n - first) count = (int)n - first;
        slice_decode(d, s, first, count);
        first += count;
    }
    for (int i = 0; i < (int)n; i++)
        if (d->mb[i].slice == 0xffu) { bad++; mb_conceal(j, i); }
    for (int i = 0; i < (int)n && !g_abort; i++) mb_deblock(d, i);
    if (j->out[1].y) {
        memcpy(j->out[1].y, j->out[0].y, (size_t)(j->y_stride * j->mb_h * 16));
        memcpy(j->out[1].cb, j->out[0].cb, (size_t)(j->c_stride * j->mb_h * 8));
        memcpy(j->out[1].cr, j->out[0].cr, (size_t)(j->c_stride * j->mb_h * 8));
    }
    return bad;
}

/* ---------- the block's own thread ---------- */

static pthread_mutex_t w_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t w_cond = PTHREAD_COND_INITIALIZER;
static struct vpu_job w_job;
static enum { W_IDLE, W_BUSY, W_DONE } w_state;     /* under w_lock; read alone by vpu_finished() */
static int w_bad, w_started;
static void (*w_wake)(void);

/* Decode each submitted picture, then wake the core that waits for it. */
static void *w_main(void *arg) {
    (void)arg;
    pthread_mutex_lock(&w_lock);
    for (;;) {
        while (w_state != W_BUSY) pthread_cond_wait(&w_cond, &w_lock);
        pthread_mutex_unlock(&w_lock);
        int bad = vpu_decode(&w_job);
        pthread_mutex_lock(&w_lock);
        w_bad = bad;
        __atomic_store_n(&w_state, W_DONE, __ATOMIC_RELEASE);
        pthread_cond_broadcast(&w_cond);
        if (w_wake) w_wake();
    }
    return NULL;
}

int vpu_submit(const struct vpu_job *job) {
    if (__atomic_load_n(&w_state, __ATOMIC_ACQUIRE) == W_BUSY) return -1;
    w_job = *job;
    if (!w_started) {
        /* The runner's timer and fault signals belong to the guest's thread. */
        pthread_t t;
        sigset_t all, old;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &old);
        w_started = pthread_create(&t, NULL, w_main, NULL) == 0;
        pthread_sigmask(SIG_SETMASK, &old, NULL);
        if (w_started) pthread_detach(t);
    }
    if (!w_started) {                       /* no thread: slower, still right */
        w_bad = vpu_decode(&w_job);
        w_state = W_DONE;
        return 0;
    }
    pthread_mutex_lock(&w_lock);
    w_state = W_BUSY;
    pthread_cond_broadcast(&w_cond);
    pthread_mutex_unlock(&w_lock);
    return 0;
}

int vpu_finished(int *bad) {
    if (__atomic_load_n(&w_state, __ATOMIC_ACQUIRE) != W_DONE) return 0;
    *bad = w_bad;
    w_state = W_IDLE;
    return 1;
}

void vpu_abort(void) {
    pthread_mutex_lock(&w_lock);
    g_abort = 1;
    while (w_state == W_BUSY) pthread_cond_wait(&w_cond, &w_lock);
    w_state = W_IDLE;
    g_abort = 0;
    pthread_mutex_unlock(&w_lock);
}

void vpu_set_wake(void (*wake)(void)) { w_wake = wake; }
