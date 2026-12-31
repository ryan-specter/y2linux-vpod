/*
 * podium-artwork.h: covers for the songs podium-library adds to an iPod.
 *
 * The iPod never looks inside a song for its picture. It shows what
 * iPod_Control/Artwork holds: ArtworkDB says which picture belongs to which
 * song, and F<format>_1.ithmb holds the raw RGB565 pictures of one size, one
 * after the other. A computer writes both during a sync; for a song that came
 * another way nobody did, so it had a cover inside and a grey note on screen.
 *
 * Layout: read from the files iTunes wrote for this Classic on 24 Dec 2026
 * (docs/evidence/2026-12-26-covers). Three sizes per song: 1055 (128x128),
 * 1060 (320x320) and 1061 (55x55 in rows of 56). A song record (mhit) names
 * its picture with 0xffff at 0x7e, 1 at 0xa4 and the picture's id at 0x160.
 *
 * Included by podium-library.c after its buffer, MP4 and iTunesDB helpers.
 */
#ifndef PODIUM_ARTWORK_H
#define PODIUM_ARTWORK_H

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_GIF                     /* else GCC misses a function the header only declares */
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "stb_image.h"
#pragma GCC diagnostic pop

#define COVER_MAX_BYTES (8u << 20)
#define COVER_MAX_SIDE 4096         /* a larger picture is left alone: 50 MB to unpack */

static const struct cover_size { uint32_t format, side, row; } COVER_SIZES[] = {
    { 1055, 128, 128 }, { 1060, 320, 320 }, { 1061, 55, 56 },
};
#define N_COVER_SIZES 3
#define COVER_BYTES(s) ((s)->row * (s)->side * 2)

/* ---- the cover inside a song ---------------------------------------- */

static uint8_t *cover_slurp(FILE *f, long at, uint32_t n)
{
    uint8_t *p = n && n <= COVER_MAX_BYTES ? malloc(n) : NULL;
    if (p && (fseek(f, at, SEEK_SET) != 0 || fread(p, 1, n, f) != n)) { free(p); p = NULL; }
    return p;
}

/* moov/udta/meta/ilst/covr/data: 8 bytes of type and locale, then the file. */
static uint8_t *cover_mp4(FILE *f, long size, uint32_t *n)
{
    long at = mp4_find(f, 0, size, "moov", n);
    if (at) at = mp4_find(f, at, at + *n, "udta", n);
    if (at) at = mp4_find(f, at, at + *n, "meta", n);
    if (at && *n > 4) { *n -= 4; at = mp4_find(f, at + 4, at + 4 + *n, "ilst", n); }
    if (at) at = mp4_find(f, at, at + *n, "covr", n);
    if (at) at = mp4_find(f, at, at + *n, "data", n);
    if (!at || *n <= 8) return NULL;
    *n -= 8;
    return cover_slurp(f, at + 8, *n);
}

/* ID3v2: an APIC frame (PIC in v2.2) is an encoding byte, a type name, a kind
 * byte, a description in that encoding, then the picture's file. */
static uint8_t *cover_id3(FILE *f, uint32_t *n)
{
    uint8_t h[10], *tag, *out = NULL;
    if (fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3)) return NULL;
    uint32_t size = syncsafe(h + 6), v2 = h[3] == 2, head = v2 ? 6 : 10, i = 0;
    if (!(tag = cover_slurp(f, 10, size))) return NULL;
    while (i + head < size && tag[i]) {
        const uint8_t *p = tag + i;
        uint32_t len = v2 ? (uint32_t)p[3] << 16 | p[4] << 8 | p[5]
                          : h[3] == 4 ? syncsafe(p + 4) : be32(p + 4);
        i += head;
        if (!len || len > size - i) break;
        if (!memcmp(p, v2 ? "PIC" : "APIC", v2 ? 3 : 4)) {
            const uint8_t *q = tag + i, *end = q + len;
            int wide = *q == 1 || *q == 2;
            if (v2) q += 4;
            else { q++; while (q < end && *q) q++; q++; }
            q++;                                        /* what it shows */
            while (q + wide < end && (q[0] || (wide && q[1]))) q += 1 + wide;
            q += 1 + wide;
            if (q < end && (out = malloc((size_t)(end - q)))) {
                *n = (uint32_t)(end - q);
                memcpy(out, q, *n);
            }
            break;
        }
        i += len;
    }
    free(tag);
    return out;
}

static uint8_t *cover_of(const char *path, uint32_t *n)
{
    struct stat st;
    const char *dot = strrchr(path, '.');
    FILE *f = fopen(path, "rb");
    uint8_t *p = NULL;
    if (f && dot && fstat(fileno(f), &st) == 0)
        p = !strcasecmp(dot, ".mp3") ? cover_id3(f, n) : cover_mp4(f, (long)st.st_size, n);
    if (f) fclose(f);
    return p;
}

/* ---- scaling --------------------------------------------------------- */

/* The square in the middle of src, averaged down (or spread) to side x side.
 * Both grids are counted in 1/side of a source pixel, so nothing is rounded. */
static void cover_scale(const uint8_t *src, int w, int h, int side, uint8_t *dst)
{
    int cut = w < h ? w : h, x0 = (w - cut) / 2, y0 = (h - cut) / 2;
    uint64_t area = (uint64_t)cut * (uint64_t)cut;
    for (int y = 0; y < side; y++) {
        int ya = y * cut, yb = ya + cut;
        for (int x = 0; x < side; x++) {
            int xa = x * cut, xb = xa + cut;
            uint64_t r = area / 2, g = area / 2, b = area / 2;
            for (int sy = ya / side; sy * side < yb; sy++) {
                int wy = ((sy + 1) * side < yb ? (sy + 1) * side : yb) - (sy * side > ya ? sy * side : ya);
                const uint8_t *p = src + 3 * ((size_t)(y0 + sy) * (size_t)w + (size_t)(x0 + xa / side));
                for (int sx = xa / side; sx * side < xb; sx++, p += 3) {
                    int wx = ((sx + 1) * side < xb ? (sx + 1) * side : xb) - (sx * side > xa ? sx * side : xa);
                    uint32_t k = (uint32_t)wx * (uint32_t)wy;
                    r += k * p[0]; g += k * p[1]; b += k * p[2];
                }
            }
            *dst++ = (uint8_t)(r / area); *dst++ = (uint8_t)(g / area); *dst++ = (uint8_t)(b / area);
        }
    }
}

static void cover_565(const uint8_t *rgb, const struct cover_size *s, uint8_t *out)
{
    memset(out, 0, COVER_BYTES(s));
    for (uint32_t y = 0; y < s->side; y++)
        for (uint32_t x = 0; x < s->side; x++, rgb += 3) {
            uint32_t c = (uint32_t)(rgb[0] * 31 + 127) / 255 << 11 |
                         (uint32_t)(rgb[1] * 63 + 127) / 255 << 5 | (uint32_t)(rgb[2] * 31 + 127) / 255;
            out[(y * s->row + x) * 2] = (uint8_t)c;
            out[(y * s->row + x) * 2 + 1] = (uint8_t)(c >> 8);
        }
}

/* ---- ArtworkDB ------------------------------------------------------- */

#define PICTURE_FILE_MAX 256000000u     /* then the next file: F1060_2.ithmb, ... */
#ifndef COVER_SECONDS                    /* the test sets it */
#define COVER_SECONDS 120               /* one run spends no longer on covers; the next one goes on */
#endif

struct artwork {
    uint8_t *db;                        /* the file as it was found */
    size_t n, mhsd, list, end;          /* its size; list of pictures: dataset, header, end */
    struct buf fresh;                   /* records of the pictures added now */
    uint32_t next_id, added;
    uint32_t number[N_COVER_SIZES];     /* the picture file in use, F<format>_<number>.ithmb */
    uint32_t used[N_COVER_SIZES];       /* and the bytes taken in it */
    FILE *file[N_COVER_SIZES];
    /* Every picture by its source: size and hash of the JPEG or PNG. Kept in the
     * records at 48 ("original size") and 44 (a date that songs do not have), so
     * songs of one album share a picture and a rebuilt library finds its own. */
    struct picture { uint32_t size, hash, id; } *pic;
    size_t n_pic, cap;
};

static int artwork_know(struct artwork *a, uint32_t size, uint32_t hash, uint32_t id)
{
    if (a->n_pic == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 256;
        struct picture *p = realloc(a->pic, cap * sizeof *p);
        if (!p) return 0;
        a->pic = p; a->cap = cap;
    }
    a->pic[a->n_pic++] = (struct picture){ size, hash, id };
    return 1;
}

/* An empty ArtworkDB with this iPod's three sizes. */
static void artwork_new(struct buf *b)
{
    size_t top = rec_start(b, "mhfd", 132);
    u32(b, 0); u32(b, 6); u32(b, 3); u32(b, 0); u32(b, 100);
    zero(b, 16); u32(b, 1);
    rec_header_end(b, top, 132);
    for (uint32_t kind = 1; kind <= 3; kind++) {
        size_t sd = rec_start(b, "mhsd", 96);
        u32(b, kind);
        rec_header_end(b, sd, 96);
        list_header(b, kind == 1 ? "mhli" : kind == 2 ? "mhla" : "mhlf", kind == 3 ? N_COVER_SIZES : 0);
        for (int i = 0; kind == 3 && i < N_COVER_SIZES; i++) {
            size_t at = rec_start(b, "mhif", 124);
            u32(b, 0); u32(b, COVER_SIZES[i].format); u32(b, COVER_BYTES(&COVER_SIZES[i]));
            rec_header_end(b, at, 124);
            rec_end(b, at);
        }
        rec_end(b, sd);
    }
    rec_end(b, top);
}

/* Learn from one picture record [p, stop) where each size's file ends. */
static void artwork_parse_picture(struct artwork *a, size_t p, size_t stop)
{
    const uint8_t *b = a->db;
    for (size_t q = p + rd32(b + p + 4); q + 24 + 76 <= stop && rd32(b + q + 8) >= 24; q += rd32(b + q + 8)) {
        const uint8_t *im = b + q + 24;             /* mhni: format, offset, bytes at 16, 20, 24 */
        uint32_t left = (uint32_t)(stop - q) - 24, head = rd32(im + 4), number = 0;
        if (rd32(b + q + 12) != 2 || memcmp(im, "mhni", 4) || head < 76 || head > left) continue;
        /* its child names the file, in UTF-16: ":F1060_1.ithmb" */
        if (left - head >= 36 + 28 && rd32(im + head + 12) == 3)
            for (const uint8_t *c = im + head + 36 + 14; c + 2 <= im + left && *c >= '0' && *c <= '9' && number < 1000; c += 2)
                number = number * 10 + (uint32_t)(*c - '0');
        uint32_t end = rd32(im + 20) + rd32(im + 24);
        for (int i = 0; i < N_COVER_SIZES; i++) {
            if (rd32(im + 16) != COVER_SIZES[i].format || number < a->number[i]) continue;
            if (number > a->number[i]) { a->number[i] = number; a->used[i] = 0; }
            if (end > a->used[i]) a->used[i] = end;
        }
    }
}

/* Read the database and learn what it holds. 0 when it is not one that this
 * code may add to: damaged, or for an iPod with other picture sizes. */
static int artwork_parse(struct artwork *a)
{
    const uint8_t *b = a->db;
    size_t n = a->n, o, end;
    int sizes = 0;

    if (n < 132 || memcmp(b, "mhfd", 4) || rd32(b + 8) != n || rd32(b + 4) < 32 || rd32(b + 4) > n) return 0;
    a->next_id = rd32(b + 28);
    for (int i = 0; i < N_COVER_SIZES; i++) a->number[i] = 1;
    for (o = rd32(b + 4); o + 96 <= n; o = end) {
        uint32_t head = rd32(b + o + 4), len = rd32(b + o + 8), kind = rd32(b + o + 12);
        if (memcmp(b + o, "mhsd", 4) || head < 16 || len > n - o || len < 12 || head > len - 12) return 0;
        end = o + len;
        size_t p = o + head;
        uint32_t count = rd32(b + p + 8);
        if (rd32(b + p + 4) < 12 || rd32(b + p + 4) > end - p) return 0;
        if (kind == 1) { a->mhsd = o; a->list = p; }
        for (p += rd32(b + p + 4); count--; p += rd32(b + p + 8)) {
            if (end - p < 24 || rd32(b + p + 8) < 24 || rd32(b + p + 8) > end - p) return 0;
            if (kind == 3)
                for (int i = 0; i < N_COVER_SIZES; i++)
                    sizes += rd32(b + p + 16) == COVER_SIZES[i].format && rd32(b + p + 20) == COVER_BYTES(&COVER_SIZES[i]);
            if (kind != 1) continue;
            if (memcmp(b + p, "mhii", 4) || rd32(b + p + 4) < 52 || rd32(b + p + 4) > rd32(b + p + 8)) return 0;
            uint32_t id = rd32(b + p + 16);
            if (id >= a->next_id) a->next_id = id + 1;
            if (rd32(b + p + 44) && !artwork_know(a, rd32(b + p + 48), rd32(b + p + 44), id)) return 0;
            artwork_parse_picture(a, p, p + rd32(b + p + 8));
        }
        if (kind == 1) a->end = p;
    }
    return o == n && a->list && sizes == N_COVER_SIZES;
}

/* Write one picture in every size at the end of its file. */
static int artwork_write(struct artwork *a, const char *disk, int i, const uint8_t *rgb)
{
    const struct cover_size *s = &COVER_SIZES[i];
    char path[1200];
    if (a->used[i] + COVER_BYTES(s) > PICTURE_FILE_MAX) {
        if (a->file[i] && fclose(a->file[i]) != 0) { a->file[i] = NULL; return 0; }
        a->file[i] = NULL;
        a->number[i]++; a->used[i] = 0;
    }
    if (!a->file[i]) {
        char rel[64];
        snprintf(rel, sizeof rel, "iPod_Control/Artwork/F%u_%u.ithmb", s->format, a->number[i]);
        written(path, sizeof path, disk, rel);
        if (!(a->file[i] = fopen(path, "r+b")) && !(a->file[i] = fopen(path, "w+b"))) return 0;
    }
    uint8_t *px = malloc(COVER_BYTES(s));
    if (!px) return 0;
    cover_565(rgb, s, px);
    int ok = fseek(a->file[i], (long)a->used[i], SEEK_SET) == 0 &&
             fwrite(px, 1, COVER_BYTES(s), a->file[i]) == COVER_BYTES(s) && fflush(a->file[i]) == 0;
    free(px);
    return ok;
}

/* The picture for a cover file, added when it is new. Returns its id, 0 when
 * the file is no picture that can be read, -1 when the card refused it. */
static int64_t artwork_put(struct artwork *a, const char *disk, uint64_t song, const uint8_t *file, uint32_t bytes)
{
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < bytes; i++) hash = (hash ^ file[i]) * 16777619u;
    hash |= 1;                                      /* 0 means "not ours" */
    for (size_t i = 0; i < a->n_pic; i++)
        if (a->pic[i].size == bytes && a->pic[i].hash == hash) return a->pic[i].id;

    int w, h, comp;
    if (!stbi_info_from_memory(file, (int)bytes, &w, &h, &comp) || w > COVER_MAX_SIDE || h > COVER_MAX_SIDE) return 0;
    uint8_t *full = stbi_load_from_memory(file, (int)bytes, &w, &h, &comp, 3);
    if (!full) return 0;
    uint8_t *big = malloc(320 * 320 * 3), *small = malloc(320 * 320 * 3);
    int ok = big && small;
    if (ok) cover_scale(full, w, h, 320, big);
    free(full);

    struct buf r = { 0 };
    uint32_t id = a->next_id;
    size_t at = rec_start(&r, "mhii", 152);
    u32(&r, N_COVER_SIZES + 1); u32(&r, id); u64(&r, song);
    rec_header_end(&r, at, 152);
    set32(&r, at + 44, hash); set32(&r, at + 48, bytes);
    set32(&r, at + 56, 1); set32(&r, at + 60, 1); set32(&r, at + 76, 0x7ff80000);
    for (int i = 0; ok && i < N_COVER_SIZES; i++) {
        const struct cover_size *s = &COVER_SIZES[i];
        char name[32];
        cover_scale(big, 320, 320, (int)s->side, small);
        if (!(ok = artwork_write(a, disk, i, small))) break;
        size_t hod = rec_start(&r, "mhod", 24), im, str;
        u32(&r, 2); zero(&r, 8);
        im = rec_start(&r, "mhni", 76);
        u32(&r, 1); u32(&r, s->format); u32(&r, a->used[i]); u32(&r, COVER_BYTES(s));
        u32(&r, 0); u16(&r, s->side); u16(&r, s->side); u32(&r, 0); u32(&r, COVER_BYTES(s));
        rec_header_end(&r, im, 76);
        uint32_t len = (uint32_t)snprintf(name, sizeof name, ":F%u_%u.ithmb", s->format, a->number[i]) * 2;
        str = rec_start(&r, "mhod", 24);
        u32(&r, 3); zero(&r, 8);
        u32(&r, len); u32(&r, 2); u32(&r, 0);
        for (const char *c = name; *c; c++) u16(&r, (uint8_t)*c);
        zero(&r, len & 2);
        rec_end(&r, str); rec_end(&r, im); rec_end(&r, hod);
    }
    free(big); free(small);
    if (!ok || !artwork_know(a, bytes, hash, id)) { free(r.p); return -1; }
    size_t hod = rec_start(&r, "mhod", 24);
    u32(&r, 6); zero(&r, 8);
    put(&r, "mhaf", 4); u32(&r, 96); u32(&r, 60); zero(&r, 84);
    rec_end(&r, hod);
    rec_end(&r, at);
    put(&a->fresh, r.p, r.n);
    free(r.p);
    for (int i = 0; i < N_COVER_SIZES; i++) a->used[i] += COVER_BYTES(&COVER_SIZES[i]);
    a->next_id++;
    a->added++;
    return id;
}

/* Pictures first, then the list that names them, so a power cut leaves at most
 * unused pictures behind. */
static int artwork_save(struct artwork *a, const char *disk)
{
    char path[1200];
    for (int i = 0; i < N_COVER_SIZES; i++)
        if (a->file[i] && (fflush(a->file[i]) != 0 || fsync(fileno(a->file[i])) != 0)) return 0;
    if (buf_splice(&a->db, &a->n, a->end, 0, a->fresh.p, a->fresh.n) != 0) return 0;
    wr32(a->db + a->list + 8, rd32(a->db + a->list + 8) + a->added);
    wr32(a->db + a->mhsd + 8, rd32(a->db + a->mhsd + 8) + (uint32_t)a->fresh.n);
    wr32(a->db + 8, (uint32_t)a->n);
    wr32(a->db + 28, a->next_id);
    return replace_file(written(path, sizeof path, disk, "iPod_Control/Artwork/ArtworkDB"), a->db, a->n) == 0;
}

/* 1 when the ArtworkDB that was read lists picture id. */
static int artwork_has(const struct artwork *a, uint32_t id)
{
    for (size_t p = a->list + rd32(a->db + a->list + 4); p < a->end; p += rd32(a->db + p + 8))
        if (rd32(a->db + p + 16) == id) return 1;
    return 0;
}

/* Order of pointers into tracks[] by path, ignoring case like by_path(). */
static int by_path_of(const void *a, const void *b)
{
    return by_path(*(struct track *const *)a, *(struct track *const *)b);
}

/* File time in nanoseconds, so a song replaced in the same second as the library counts
 * as newer. (A replacement in the same second must not keep the old cover.) */
#if defined(__APPLE__)
#define ART_MTIME_NS(st) ((long long)(st).st_mtimespec.tv_sec * 1000000000LL + (st).st_mtimespec.tv_nsec)
#else
#define ART_MTIME_NS(st) ((long long)(st).st_mtim.tv_sec * 1000000000LL + (st).st_mtim.tv_nsec)
#endif

/* The pictures that the library on the card names now. A library of ours is written from
 * scratch, so a run that ends early (the iPod wants its drive, or the time is up) would
 * leave the songs behind that point without the cover they had. Returns one picture number
 * per song of tracks[], 0 for none, or for a song whose file is newer than that library. */
static uint32_t *artwork_links_now(const char *disk, const struct artwork *a)
{
    static struct track key;
    struct track *want = &key, **byname = malloc(((size_t)n_tracks + 1) * sizeof *byname);
    char path[1200], loc[1024];
    uint32_t *now = calloc((size_t)n_tracks + 1, sizeof *now), head, len;
    uint8_t *db = NULL;
    size_t n = 0, sd;
    struct stat lib, st;

    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", disk);
    FILE *f = now && byname ? fopen(path, "rb") : NULL;
    if (!f) { free(byname); return now; }
    /* tracks[] may stand in the library's own order, so it is searched through pointers. */
    for (int i = 0; i < n_tracks; i++) byname[i] = &tracks[i];
    qsort(byname, (size_t)n_tracks, sizeof *byname, by_path_of);
    if (fstat(fileno(f), &lib) == 0 && lib.st_size > 0 && (db = malloc((size_t)lib.st_size)))
        n = fread(db, 1, (size_t)lib.st_size, f);
    fclose(f);
    if (n && find_mhsd(db, n, 1, &sd, &head, &len) && len <= n - sd && head + 12u <= len) {
        size_t end = sd + len, o = sd + head;
        uint32_t count = rd32(db + o + 8);
        for (o += rd32(db + o + 4); count-- && o + 0x14 <= end; o += rd32(db + o + 8)) {
            uint32_t th = rd32(db + o + 4), tl = rd32(db + o + 8), id;
            if (tl < th || tl > end - o || th < 0x164) break;
            if (db[o + 0xa4] != 1 || !(id = rd32(db + o + 0x160)) || !artwork_has(a, id) ||
                !mhit_text(db + o, tl, 2, loc, sizeof loc)) continue;
            snprintf(key.path, sizeof key.path, "%s%s", disk, loc);
            for (char *c = key.path + strlen(disk); *c; c++) if (*c == ':') *c = '/';
            struct track **song = bsearch(&want, byname, (size_t)n_tracks, sizeof *byname, by_path_of);
            if (song && stat(TRACK_FILE(*song), &st) == 0 && ART_MTIME_NS(st) < ART_MTIME_NS(lib)) now[*song - tracks] = id;
        }
    }
    free(db);
    free(byname);
    return now;
}

/* Give every song of ours without a picture the cover from its file, in the
 * library `db` before it is signed. `ours`: this tool wrote the whole library
 * and tracks[] is in its order; otherwise tracks[] holds only the songs that
 * no computer put there. Returns how many song records changed. A cover
 * is never a reason to refuse the library. */
static int artwork_apply(const char *disk, uint8_t *db, size_t n, int ours)
{
    static struct track key;
    char path[1200], loc[1024];
    struct artwork a = { 0 };
    struct link { size_t at; uint32_t id; } *links;
    uint32_t head, len, n_links = 0, wanted = 0, looked = 0;
    int unfinished_covers = 0;          /* no more covers are read; links that are known still count */
    size_t sd;
    time_t started = time(NULL);
    FILE *f;

    for (int i = 0; i < n_tracks; i++) wanted += (uint32_t)tracks[i].cover;
    if (!wanted || !find_mhsd(db, n, 1, &sd, &head, &len)) return 0;
    snprintf(path, sizeof path, "%s/iPod_Control/Artwork/ArtworkDB", disk);
    if ((f = fopen(path, "rb"))) {
        long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
        rewind(f);
        if (size > 0 && (a.db = malloc((size_t)size))) a.n = fread(a.db, 1, (size_t)size, f);
        fclose(f);
    } else {
        struct buf b = { 0 };
        artwork_new(&b);
        a.db = b.p; a.n = b.n;
        snprintf(path, sizeof path, "%s/iPod_Control/Artwork", disk);
        if (!beside) (void)make_dirs(path);
    }
    links = calloc(wanted, sizeof *links);
    if (!links || !a.db || !artwork_parse(&a)) {
        fprintf(stderr, "podium-library: ArtworkDB left alone (damaged, or for another iPod)\n");
        free(links); free(a.db); free(a.pic);
        return 0;
    }

    uint32_t *now = ours ? artwork_links_now(disk, &a) : NULL, first_new = a.next_id;

    /* A running iPod has the picture files open: what is new goes into new ones. */
    for (int i = 0; beside && i < N_COVER_SIZES; i++) if (a.used[i]) { a.number[i]++; a.used[i] = 0; }

    size_t end = sd + len, o = sd + head;
    uint32_t count = rd32(db + o + 8);
    o += rd32(db + o + 4);
    for (uint32_t i = 0; i < count && n_links < wanted && o + 0x14 <= end; i++, o += rd32(db + o + 8)) {
        uint8_t *t = db + o;
        uint32_t th = rd32(t + 4), tl = rd32(t + 8), bytes = 0;
        if (tl < th || tl > end - o) break;
        if (th < 0x164 || (t[0xa4] == 1 && rd32(t + 0x160))) continue;
        const struct track *song = ours && i < (uint32_t)n_tracks ? &tracks[i] : NULL;
        if (!song && mhit_text(t, tl, 2, loc, sizeof loc)) {
            snprintf(key.path, sizeof key.path, "%s%s", disk, loc);
            for (char *c = key.path + strlen(disk); *c; c++) if (*c == ':') *c = '/';
            song = bsearch(&key, tracks, (size_t)n_tracks, sizeof *tracks, by_path);
        }
        if (!song || !song->cover) continue;
        if (now && now[song - tracks]) {
            links[n_links++] = (struct link){ o, now[song - tracks] };
            looked++;
            continue;
        }
        if (unfinished_covers) continue;
        if (hurry || time(NULL) - started > COVER_SECONDS) { unfinished = unfinished_covers = 1; continue; }
        uint8_t *cover = cover_of(TRACK_FILE(song), &bytes);
        int64_t id = cover ? artwork_put(&a, disk, rd64(t + 0x70), cover, bytes) : 0;
        free(cover);
        if (id < 0) { perror("podium-library: album artwork"); unfinished_covers = 1; continue; }
        if (id) links[n_links++] = (struct link){ o, (uint32_t)id };
        printf("@progress %u Adding album artwork\n", ++looked * 100u / wanted);
        fflush(stdout);
    }

    if (a.added && !artwork_save(&a, disk)) {
        perror("podium-library: ArtworkDB");
        a.next_id = first_new;                      /* no song points at a picture that is not listed */
    }
    for (uint32_t i = 0; i < n_links; i++) {
        uint8_t *t = db + links[i].at;
        if (links[i].id >= a.next_id) continue;
        wr32(t + 0x7c, 0xffff0000u);
        t[0xa4] = 1;
        wr32(t + 0x160, links[i].id);
    }
    for (int i = 0; i < N_COVER_SIZES; i++) if (a.file[i]) fclose(a.file[i]);
    if (n_links) printf("podium-library: album artwork for %u song(s), %u new picture(s)\n", n_links, a.added);
    free(links); free(now); free(a.db); free(a.pic); free(a.fresh.p);
    return (int)n_links;
}

#endif
