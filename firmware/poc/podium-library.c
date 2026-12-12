/*
 * podium-library: build the iPod's music library from the Y2's own storage.
 *
 * The guest iPod finds its music through iPod_Control/iTunes/iTunesDB and
 * plays files at the paths that database names. This program scans media
 * folders on the Y2 (the microSD card by default), reads each file's tags
 * and duration, and writes two files:
 *
 *   - the iTunesDB, into the iPod disk folder the guest runtime exports;
 *   - a manifest, one line per track: "iPod path<TAB>host file". The guest
 *     runtime adds each line to the iPod volume as a file whose data is read
 *     from the host file, so the music is never copied.
 *
 * Tracks get iPod-style short names (iPod_Control/Music/Fnn/PODnnnn.EXT)
 * spread over 50 folders, as the iPod's own software lays them out.
 *
 * Supported: MP3 (ID3v2.2-2.4 tags; duration from the Xing/Info or VBRI
 * header, else constant bit rate), MP4 audio (.m4a/.m4b: mvhd duration,
 * ilst tags, sample rate from the mp4a entry) and WAV (PCM header). Files in
 * folders whose name starts with '.' and LOST.DIR are skipped. MP4 video
 * (.m4v/.mp4, same parser) is listed as a movie; whether the guest can play
 * it is a separate question (docs/VIDEO-PIPELINE.md).
 *
 * The scan is skipped when a signature of the found files (count, sizes,
 * modification times) matches the one stored by the last build, so a normal
 * start costs one directory walk.
 *
 * Two options build the other views of the same files, so a player never
 * keeps a second copy of its music:
 *
 *   --ingest DIR   move the media files dropped in DIR into the first ROOT
 *                  (a rename when both are on the card, a copy and delete
 *                  across file systems), then scan as usual
 *   --views DIR    after a rebuild, write a tag tree of symlinks:
 *                  DIR/Artists/<artist>/<album>/<nn title.ext> and
 *                  DIR/Genres/<genre>/<nn title.ext>. The library is
 *                  rebuilt when the tree is missing, so a start that
 *                  changes nothing leaves the last tree alone.
 *
 * Usage: podium-library [--force] [--ingest DIR] [--views DIR]
 *            [--in-place] [--state FILE] DISK_DIR MANIFEST ROOT...
 * --in-place and --state are accepted for the library service, whose older
 * callers pass them: scanning is always in place, and the manifest's .sig
 * file is already the persistent state. Exit status: 0 built or unchanged,
 * 1 on an error writing the outputs.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_TRACKS 20000
#define TEXT_MAX 256              /* bytes of UTF-8 kept per tag */
#define MUSIC_FOLDERS 50          /* F00..F49, as the iPod spreads its files */
#define MAC_EPOCH 2082844800u     /* seconds from 1904 (iPod dates) to 1970 */
#define FIRST_TRACK_ID 100

/* iTunesDB media-type bits (mhit+0xd0): the value picks the menu a track is
 * listed under. Values from libgpod 0.8.3 itdb.h (Itdb_Mediatype). */
enum { MEDIA_MUSIC = 1, MEDIA_MOVIE = 2, MEDIA_AUDIOBOOK = 8 };

/* One track as the database records it. Strings are UTF-8 here and are
 * converted to UTF-16 when written. */
struct track {
    char path[1024];              /* host file */
    char ext[5];                  /* upper-case short-name extension */
    char title[TEXT_MAX], artist[TEXT_MAX], album[TEXT_MAX], genre[TEXT_MAX];
    uint32_t size, ms, kbps, rate, number, year, media;
    const char *type_code;        /* 4-character file type, e.g. "MP3 " */
    const char *type_text;        /* the type name the iPod shows */
};

static struct track *tracks;
static int n_tracks;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* Big-endian reads used by ID3 and MP4. */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
/* ID3v2.4 sizes store 7 bits per byte. */
static uint32_t syncsafe(const uint8_t *p) { return (uint32_t)(p[0] & 0x7f) << 21 | (p[1] & 0x7f) << 14 | (p[2] & 0x7f) << 7 | (p[3] & 0x7f); }

/* Copy at most TEXT_MAX-1 bytes of a string, dropping trailing NULs/spaces. */
static void set_text(char *dst, const char *src, size_t n)
{
    if (n >= TEXT_MAX) n = TEXT_MAX - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
    while (n && (dst[n - 1] == ' ' || dst[n - 1] == 0)) dst[--n] = 0;
}

/* Append one code point as UTF-8; returns bytes written (0 if no room). */
static size_t put_utf8(char *out, size_t room, uint32_t c)
{
    if (c < 0x80 && room >= 1) { out[0] = (char)c; return 1; }
    if (c < 0x800 && room >= 2) { out[0] = (char)(0xc0 | c >> 6); out[1] = (char)(0x80 | (c & 0x3f)); return 2; }
    if (c < 0x10000 && room >= 3) {
        out[0] = (char)(0xe0 | c >> 12); out[1] = (char)(0x80 | ((c >> 6) & 0x3f));
        out[2] = (char)(0x80 | (c & 0x3f)); return 3;
    }
    if (room >= 4) {
        out[0] = (char)(0xf0 | c >> 18); out[1] = (char)(0x80 | ((c >> 12) & 0x3f));
        out[2] = (char)(0x80 | ((c >> 6) & 0x3f)); out[3] = (char)(0x80 | (c & 0x3f)); return 4;
    }
    return 0;
}

/* Decode an ID3 text frame body (encoding byte + text) into UTF-8. */
static void id3_text(char *dst, const uint8_t *p, size_t n)
{
    char tmp[TEXT_MAX];
    size_t o = 0;
    if (!n) { dst[0] = 0; return; }
    uint8_t enc = p[0];
    p++; n--;
    if (enc == 0) {                                   /* ISO-8859-1 */
        for (size_t i = 0; i < n && p[i]; i++) o += put_utf8(tmp + o, sizeof(tmp) - 1 - o, p[i]);
    } else if (enc == 3) {                            /* UTF-8 */
        set_text(dst, (const char *)p, strnlen((const char *)p, n));
        return;
    } else {                                          /* UTF-16 with BOM (1) or big-endian (2) */
        int big = enc == 2;
        if (n >= 2 && p[0] == 0xfe && p[1] == 0xff) { big = 1; p += 2; n -= 2; }
        else if (n >= 2 && p[0] == 0xff && p[1] == 0xfe) { big = 0; p += 2; n -= 2; }
        for (size_t i = 0; i + 1 < n; i += 2) {
            uint32_t c = big ? (uint32_t)p[i] << 8 | p[i + 1] : (uint32_t)p[i + 1] << 8 | p[i];
            if (!c) break;
            if (c >= 0xd800 && c < 0xdc00 && i + 3 < n) {   /* surrogate pair */
                uint32_t lo = big ? (uint32_t)p[i + 2] << 8 | p[i + 3] : (uint32_t)p[i + 3] << 8 | p[i + 2];
                c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
                i += 2;
            }
            o += put_utf8(tmp + o, sizeof(tmp) - 1 - o, c);
        }
    }
    set_text(dst, tmp, o);
}

/* ------------------------------------------------------------------ */
/* MP3                                                                 */
/* ------------------------------------------------------------------ */

/* Bit rates (kbps) for MPEG-1 and MPEG-2/2.5 layer III, and sample rates. */
static const uint16_t BR1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
static const uint16_t BR2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
static const uint32_t SR[3][3] = { { 44100, 48000, 32000 }, { 22050, 24000, 16000 }, { 11025, 12000, 8000 } };

/* Read ID3v2 tags into t; returns the tag's total size (0 if none). */
static uint32_t mp3_id3(FILE *f, struct track *t)
{
    uint8_t h[10];
    if (fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3)) return 0;
    uint32_t size = syncsafe(h + 6) + 10, ver = h[3];
    uint8_t *buf = malloc(size);
    if (!buf) return size;
    size_t got = fread(buf, 1, size - 10, f);
    size_t i = 0, hdr = ver == 2 ? 6 : 10;
    while (i + hdr <= got) {
        char id[5] = { 0 };
        uint32_t fs;
        if (ver == 2) { memcpy(id, buf + i, 3); fs = (uint32_t)buf[i + 3] << 16 | buf[i + 4] << 8 | buf[i + 5]; }
        else { memcpy(id, buf + i, 4); fs = ver == 4 ? syncsafe(buf + i + 4) : be32(buf + i + 4); }
        if (!id[0] || fs == 0 || i + hdr + fs > got) break;
        const uint8_t *b = buf + i + hdr;
        char tmp[TEXT_MAX];
        if (!strcmp(id, "TIT2") || !strcmp(id, "TT2")) id3_text(t->title, b, fs);
        else if (!strcmp(id, "TPE1") || !strcmp(id, "TP1")) id3_text(t->artist, b, fs);
        else if (!strcmp(id, "TALB") || !strcmp(id, "TAL")) id3_text(t->album, b, fs);
        else if (!strcmp(id, "TCON") || !strcmp(id, "TCO")) id3_text(t->genre, b, fs);
        else if (!strcmp(id, "TRCK") || !strcmp(id, "TRK")) { id3_text(tmp, b, fs); t->number = (uint32_t)atoi(tmp); }
        else if (!strcmp(id, "TYER") || !strcmp(id, "TDRC") || !strcmp(id, "TYE")) { id3_text(tmp, b, fs); t->year = (uint32_t)atoi(tmp); }
        i += hdr + fs;
    }
    free(buf);
    /* "(17)" style numeric genres from ID3v1 days are kept as text. */
    return size;
}

/* Fill duration, bit rate and sample rate of an MP3 from its first frame. */
static void mp3_stream(FILE *f, struct track *t, uint32_t start)
{
    uint8_t b[4096];
    fseek(f, start, SEEK_SET);
    size_t n = fread(b, 1, sizeof(b), f);
    for (size_t i = 0; i + 4 <= n; i++) {
        if (b[i] != 0xff || (b[i + 1] & 0xe0) != 0xe0) continue;
        int ver = (b[i + 1] >> 3) & 3, layer = (b[i + 1] >> 1) & 3;
        int bri = b[i + 2] >> 4, sri = (b[i + 2] >> 2) & 3, mono = (b[i + 3] >> 6) == 3;
        if (ver == 1 || layer != 1 || bri == 0 || bri == 15 || sri == 3) continue;
        int v = ver == 3 ? 0 : ver == 2 ? 1 : 2;      /* MPEG-1, 2, 2.5 */
        uint32_t kbps = v ? BR2[bri] : BR1[bri], rate = SR[v][sri];
        uint32_t spf = v ? 576 : 1152;                /* samples per frame */
        t->rate = rate;
        t->kbps = kbps;
        /* Xing/Info header: frame count of a VBR file. */
        size_t side = v ? (mono ? 9 : 17) : (mono ? 17 : 32);
        size_t x = i + 4 + side;
        if (x + 12 <= n && (!memcmp(b + x, "Xing", 4) || !memcmp(b + x, "Info", 4)) && (b[x + 7] & 1)) {
            uint32_t frames = be32(b + x + 8);
            t->ms = (uint32_t)((uint64_t)frames * spf * 1000 / rate);
        } else if (i + 36 + 18 <= n && !memcmp(b + i + 36, "VBRI", 4)) {
            uint32_t frames = be32(b + i + 36 + 14);
            t->ms = (uint32_t)((uint64_t)frames * spf * 1000 / rate);
        } else {
            t->ms = (uint32_t)((uint64_t)(t->size - start) * 8 / kbps);
        }
        if (t->ms) t->kbps = (uint32_t)((uint64_t)(t->size - start) * 8 / t->ms);
        return;
    }
}

/* ------------------------------------------------------------------ */
/* MP4 audio                                                           */
/* ------------------------------------------------------------------ */

/* Find a child atom of type `want` within [start, end); returns its body
 * offset and stores the body size, or 0 when absent. */
static long mp4_find(FILE *f, long start, long end, const char *want, uint32_t *body)
{
    uint8_t h[16];
    long o = start;
    while (o + 8 <= end) {
        if (fseek(f, o, SEEK_SET) || fread(h, 1, 8, f) != 8) return 0;
        uint64_t size = be32(h);
        long hs = 8;
        if (size == 1) {
            if (fread(h + 8, 1, 8, f) != 8) return 0;
            size = (uint64_t)be32(h + 8) << 32 | be32(h + 12);
            hs = 16;
        } else if (size == 0) {
            size = (uint64_t)(end - o);
        }
        if (size < (uint64_t)hs) return 0;
        if (!memcmp(h + 4, want, 4)) { *body = (uint32_t)(size - hs); return o + hs; }
        o += (long)size;
    }
    return 0;
}

/* Read the text of an ilst item's "data" atom into dst. */
static void mp4_text(FILE *f, long item, uint32_t len, char *dst)
{
    uint32_t n;
    long d = mp4_find(f, item, item + len, "data", &n);
    if (!d || n < 8) return;
    char buf[TEXT_MAX];
    uint32_t want = n - 8 < sizeof(buf) ? n - 8 : sizeof(buf) - 1;
    fseek(f, d + 8, SEEK_SET);
    size_t got = fread(buf, 1, want, f);
    set_text(dst, buf, got);
}

/* Read the first big-endian 16-bit pair number (track number) of an item. */
static uint32_t mp4_number(FILE *f, long item, uint32_t len, int offset)
{
    uint32_t n;
    uint8_t b[16];
    long d = mp4_find(f, item, item + len, "data", &n);
    if (!d || n < 8 + (uint32_t)offset + 2) return 0;
    fseek(f, d + 8 + offset, SEEK_SET);
    if (fread(b, 1, 2, f) != 2) return 0;
    return be16(b);
}

/* Fill tags, duration and sample rate of an MP4 audio file. */
static int mp4_read(FILE *f, struct track *t)
{
    uint32_t moov_n, n;
    long moov = mp4_find(f, 0, (long)t->size, "moov", &moov_n);
    if (!moov) return -1;
    long moov_end = moov + moov_n;
    long mvhd = mp4_find(f, moov, moov_end, "mvhd", &n);
    if (mvhd) {
        uint8_t b[32];
        fseek(f, mvhd, SEEK_SET);
        if (fread(b, 1, 32, f) == 32) {
            uint64_t scale, dur;
            if (b[0] == 1) { scale = be32(b + 20); dur = (uint64_t)be32(b + 24) << 32 | be32(b + 28); }
            else { scale = be32(b + 12); dur = be32(b + 16); }
            if (scale) t->ms = (uint32_t)(dur * 1000 / scale);
        }
    }
    /* Sample rate: trak/mdia/minf/stbl/stsd/mp4a, 16.16 fixed at +24 of the entry body. */
    long trak = mp4_find(f, moov, moov_end, "trak", &n), e = trak + n;
    long a = trak ? mp4_find(f, trak, e, "mdia", &n) : 0;
    if (a) { e = a + n; a = mp4_find(f, a, e, "minf", &n); }
    if (a) { e = a + n; a = mp4_find(f, a, e, "stbl", &n); }
    if (a) { e = a + n; a = mp4_find(f, a, e, "stsd", &n); }
    if (a) { e = a + n; a = mp4_find(f, a + 8, e, "mp4a", &n); }
    if (a) {
        uint8_t b[32];
        fseek(f, a, SEEK_SET);
        if (fread(b, 1, 28, f) == 28) t->rate = be16(b + 24);
    }
    /* Tags: moov/udta/meta (4-byte version header)/ilst. */
    long u = mp4_find(f, moov, moov_end, "udta", &n);
    long m = u ? mp4_find(f, u, u + n, "meta", &n) : 0;
    long il = m ? mp4_find(f, m + 4, m + n, "ilst", &n) : 0;
    if (il) {
        long ie = il + n;
        uint32_t len;
        long it;
        if ((it = mp4_find(f, il, ie, "\xa9nam", &len))) mp4_text(f, it, len, t->title);
        if ((it = mp4_find(f, il, ie, "\xa9" "ART", &len))) mp4_text(f, it, len, t->artist);
        if ((it = mp4_find(f, il, ie, "\xa9" "alb", &len))) mp4_text(f, it, len, t->album);
        if ((it = mp4_find(f, il, ie, "\xa9gen", &len))) mp4_text(f, it, len, t->genre);
        if ((it = mp4_find(f, il, ie, "\xa9" "day", &len))) { char y[TEXT_MAX] = { 0 }; mp4_text(f, it, len, y); t->year = (uint32_t)atoi(y); }
        if ((it = mp4_find(f, il, ie, "trkn", &len))) t->number = mp4_number(f, it, len, 2);
    }
    if (t->ms) t->kbps = (uint32_t)((uint64_t)t->size * 8 / t->ms);
    return 0;
}

/* ------------------------------------------------------------------ */
/* WAV                                                                 */
/* ------------------------------------------------------------------ */

/* Duration and rate of a PCM WAV file from its fmt and data chunks. */
static int wav_read(FILE *f, struct track *t)
{
    uint8_t h[12], c[8], fmt[16];
    uint32_t byte_rate = 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t n = (uint32_t)c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "fmt ", 4) && n >= 16 && fread(fmt, 1, 16, f) == 16) {
            t->rate = (uint32_t)fmt[4] | fmt[5] << 8 | fmt[6] << 16 | (uint32_t)fmt[7] << 24;
            byte_rate = (uint32_t)fmt[8] | fmt[9] << 8 | fmt[10] << 16 | (uint32_t)fmt[11] << 24;
            fseek(f, (long)n - 16 + (n & 1), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            if (byte_rate) t->ms = (uint32_t)((uint64_t)n * 1000 / byte_rate);
            t->kbps = byte_rate * 8 / 1000;
            return 0;
        } else {
            fseek(f, (long)n + (n & 1), SEEK_CUR);
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Scanning                                                            */
/* ------------------------------------------------------------------ */

/* Read one candidate file into a new track; skips files it cannot read. */
static void add_file(const char *path, const char *name, uint32_t size, uint32_t media)
{
    const char *dot = strrchr(name, '.');
    if (!dot || n_tracks >= MAX_TRACKS) return;
    struct track *t = &tracks[n_tracks];
    memset(t, 0, sizeof(*t));
    snprintf(t->path, sizeof(t->path), "%s", path);
    t->size = size;
    t->rate = 44100;
    t->media = media;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    int ok = 0;
    if (!strcasecmp(dot, ".mp3")) {
        uint32_t tag = mp3_id3(f, t);
        mp3_stream(f, t, tag);
        strcpy(t->ext, "MP3"); t->type_code = "MP3 "; t->type_text = "MPEG audio file";
        ok = t->ms > 0;
    } else if (!strcasecmp(dot, ".m4a") || !strcasecmp(dot, ".m4b")) {
        int book = !strcasecmp(dot, ".m4b");
        ok = mp4_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, book ? "M4B" : "M4A");
        t->type_code = book ? "M4B " : "M4A ";
        t->type_text = book ? "AAC audio book file" : "AAC audio file";
        if (book) t->media = MEDIA_AUDIOBOOK;
    } else if (!strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4")) {
        /* A video file is always listed under Videos > Movies. */
        ok = mp4_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, "M4V"); t->type_code = "M4V "; t->type_text = "MPEG-4 video file";
        t->media = MEDIA_MOVIE;
    } else if (!strcasecmp(dot, ".wav")) {
        ok = wav_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, "WAV"); t->type_code = "WAV "; t->type_text = "WAV audio file";
    }
    fclose(f);
    if (!ok) return;
    if (!t->title[0]) set_text(t->title, name, (size_t)(dot - name));
    n_tracks++;
}

/* Walk a folder tree, adding supported audio files. Hidden folders (".x")
 * and the Android LOST.DIR are skipped; the walk is depth-limited. */
static void walk(const char *dir, uint32_t media, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d || depth > 8) { if (d) closedir(d); return; }
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "LOST.DIR")) continue;
        char p[1024];
        struct stat st;
        if (snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= (int)sizeof(p)) continue;
        if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) walk(p, media, depth + 1);
        else if (S_ISREG(st.st_mode) && st.st_size > 0)
            add_file(p, e->d_name, (uint32_t)st.st_size, media);
    }
    closedir(d);
}

/* Order tracks by path so the iPod names stay stable between rebuilds. */
static int by_path(const void *a, const void *b)
{
    return strcmp(((const struct track *)a)->path, ((const struct track *)b)->path);
}

/* ------------------------------------------------------------------ */
/* iTunesDB writer                                                     */
/* ------------------------------------------------------------------ */

/* A growable little-endian byte buffer. */
struct buf { uint8_t *p; size_t n, cap; };

static void put(struct buf *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 4096;
        b->p = realloc(b->p, b->cap);
        if (!b->p) { perror("podium-library: memory"); exit(1); }
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void u8(struct buf *b, uint32_t v) { uint8_t x = (uint8_t)v; put(b, &x, 1); }
static void u16(struct buf *b, uint32_t v) { u8(b, v); u8(b, v >> 8); }
static void u32(struct buf *b, uint32_t v) { u16(b, v); u16(b, v >> 16); }
static void u64(struct buf *b, uint64_t v) { u32(b, (uint32_t)v); u32(b, (uint32_t)(v >> 32)); }
static void zero(struct buf *b, size_t n) { while (n--) u8(b, 0); }
static void set32(struct buf *b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b->p[at + i] = (uint8_t)(v >> (8 * i)); }

/* Start a record: tag, header size, total size (patched by rec_end). */
static size_t rec_start(struct buf *b, const char *tag, uint32_t header)
{
    size_t at = b->n;
    put(b, tag, 4);
    u32(b, header);
    u32(b, 0);
    return at;
}
/* Pad the header to its size; returns where the body starts. */
static void rec_header_end(struct buf *b, size_t at, uint32_t header) { zero(b, at + header - b->n); }
/* Patch the record's total size once its body is written. */
static void rec_end(struct buf *b, size_t at) { set32(b, at + 8, (uint32_t)(b->n - at)); }

/* A UTF-16 string record (kind 1 title, 2 location, 3 album, ...). */
static void mhod_string(struct buf *b, uint32_t kind, const char *utf8)
{
    struct buf s = { 0 };
    const uint8_t *p = (const uint8_t *)utf8;
    while (*p) {                                     /* UTF-8 to UTF-16LE */
        uint32_t c = *p++;
        if (c >= 0xf0 && p[0] && p[1] && p[2]) { c = (c & 7) << 18 | (p[0] & 0x3f) << 12 | (p[1] & 0x3f) << 6 | (p[2] & 0x3f); p += 3; }
        else if (c >= 0xe0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 0x3f) << 6 | (p[1] & 0x3f); p += 2; }
        else if (c >= 0xc0 && p[0]) { c = (c & 31) << 6 | (p[0] & 0x3f); p += 1; }
        else if (c >= 0x80) c = '?';
        if (c >= 0x10000) { c -= 0x10000; u16(&s, 0xd800 + (c >> 10)); u16(&s, 0xdc00 + (c & 0x3ff)); }
        else u16(&s, c);
    }
    size_t at = rec_start(b, "mhod", 0x18);
    u32(b, kind); u32(b, 0); u32(b, 0);
    rec_header_end(b, at, 0x18);
    u32(b, 1); u32(b, (uint32_t)s.n); u32(b, 1); u32(b, 0);
    if (s.n) put(b, s.p, s.n);
    rec_end(b, at);
    free(s.p);
}

/* The playlist-position record that follows each playlist item. */
static void mhod_position(struct buf *b, uint32_t pos)
{
    size_t at = rec_start(b, "mhod", 0x18);
    u32(b, 100); u32(b, 0); u32(b, 0);
    rec_header_end(b, at, 0x18);
    u32(b, pos); zero(b, 16);
    rec_end(b, at);
}

/* One track record with its string records. */
static void mhit(struct buf *b, uint32_t id, const struct track *t, const char *location, uint32_t mac)
{
    int mp3 = !strcmp(t->type_code, "MP3 ");
    uint32_t strings = 2 + !!t->album[0] + !!t->artist[0] + !!t->genre[0] + 1;
    size_t at = rec_start(b, "mhit", 0xf4);
    u32(b, strings); u32(b, id); u32(b, 1);
    /* the 4-character type is stored as a little-endian integer, i.e. reversed */
    for (int i = 3; i >= 0; i--) u8(b, (uint8_t)t->type_code[i]);
    u8(b, mp3); u8(b, mp3); u8(b, 0); u8(b, 0);      /* 0x1c: type flags, compilation, rating */
    u32(b, mac); u32(b, t->size); u32(b, t->ms); u32(b, t->number); u32(b, 0);
    u32(b, t->year); u32(b, t->kbps); u32(b, t->rate << 16);
    zero(b, 28);                                     /* 0x40: volume, times, play counts */
    u32(b, 0); u32(b, 0); u32(b, 0); u32(b, mac); u32(b, 0);   /* 0x5c: disc, discs, user, added, bookmark */
    u64(b, 0x1000000000000000ull + id);             /* 0x70: database id */
    zero(b, 4);                                      /* 0x78: checked, rating, BPM */
    u16(b, 0); u16(b, 0); u32(b, 0);                 /* 0x7c: artwork */
    zero(b, 0xa4 - 0x84);
    int spoken = t->media == MEDIA_AUDIOBOOK;
    u8(b, 2); u8(b, spoken); u8(b, spoken); u8(b, 0); /* 0xa4: no artwork, skip on shuffle, remember position */
    zero(b, 8);                                      /* 0xa8: second database id */
    u8(b, 0); u8(b, t->media == MEDIA_MOVIE);        /* 0xb0: lyrics flag, movie flag */
    zero(b, 0xd0 - 0xb2);
    u32(b, t->media);                                /* 0xd0: media type */
    rec_header_end(b, at, 0xf4);
    mhod_string(b, 1, t->title);
    mhod_string(b, 2, location);
    if (t->album[0]) mhod_string(b, 3, t->album);
    if (t->artist[0]) mhod_string(b, 4, t->artist);
    if (t->genre[0]) mhod_string(b, 5, t->genre);
    mhod_string(b, 6, t->type_text);
    rec_end(b, at);
}

/* A list header (mhlt/mhlp): it carries an item count, not a total size. */
static void list_header(struct buf *b, const char *tag, uint32_t count)
{
    size_t at = b->n;
    put(b, tag, 4); u32(b, 0x5c); u32(b, count);
    zero(b, at + 0x5c - b->n);
}

/* The iPod path of track i: :iPod_Control:Music:Fnn:PODnnnn.EXT style. */
static void ipod_name(int i, const struct track *t, char *colon, size_t cn, char *slash, size_t sn)
{
    snprintf(colon, cn, ":iPod_Control:Music:F%02d:POD%04d.%s", i % MUSIC_FOLDERS, i + 1, t->ext);
    snprintf(slash, sn, "iPod_Control/Music/F%02d/POD%04d.%s", i % MUSIC_FOLDERS, i + 1, t->ext);
}

/* ------------------------------------------------------------------ */
/* Views                                                               */
/* ------------------------------------------------------------------ */

/* Copy one path component into dst, replacing the characters a FAT volume
 * or a shell cannot carry, and dropping trailing dots and spaces (Windows
 * removes those). Falls back to `fallback` when nothing is left. */
static void path_component(char *dst, size_t n, const char *src, const char *fallback)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 1 < n; p++) {
        unsigned char c = *p;
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '-';
        dst[o++] = (char)c;
    }
    while (o && (dst[o - 1] == ' ' || dst[o - 1] == '.')) o--;
    dst[o] = 0;
    if (!o) snprintf(dst, n, "%s", fallback);
}

/* mkdir -p: create every missing component of path. Returns 0 when the
 * directory exists at the end, -1 when it cannot be made. */
static int make_dirs(const char *path)
{
    char tmp[1200];
    if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return -1;
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) && errno != EEXIST) return -1;
        *p = '/';
    }
    return mkdir(tmp, 0755) && errno != EEXIST ? -1 : 0;
}

/* Put a symlink at link pointing at target, replacing an older one. The
 * tree lives on an ext4 file system; a FAT card cannot hold symlinks, and a
 * copy would double the library, so a link that cannot be made is an error
 * the caller counts. */
static int link_file(const char *target, const char *link)
{
    unlink(link);
    return symlink(target, link) ? -1 : 0;
}

/* Put one tag-tree link under dir: "NN Title.ext", or "NN Title (id).ext"
 * when that name is taken, because two files can carry the same tags.
 * Returns 1 when the link exists afterwards, 0 when the name would not fit
 * or the link could not be made. */
static int put_link(const char *dir, unsigned nn, const char *title, const char *ext,
                    int id, const char *target)
{
    char link[1600];
    int n = snprintf(link, sizeof link, "%s/%02u %s.%s", dir, nn, title, ext);
    if (n < 0 || n >= (int)sizeof link) return 0;
    if (access(link, F_OK) == 0) {
        n = snprintf(link, sizeof link, "%s/%02u %s (%04d).%s", dir, nn, title, id, ext);
        if (n < 0 || n >= (int)sizeof link) return 0;
    }
    return link_file(target, link) == 0;
}

/* Build the tag view under dir. Each track becomes one absolute symlink per
 * tree, so the view costs no space and follows every rebuild. Returns the
 * number of links made, -1 when a directory cannot be created. */
static int write_views(const char *dir)
{
    int made = 0;
    for (int i = 0; i < n_tracks; i++) {
        const struct track *t = &tracks[i];
        char artist[128], album[128], genre[128], title[128];
        char target[1200], path[1300];
        unsigned nn = t->number ? t->number : (unsigned)i + 1;
        path_component(artist, sizeof artist, t->artist[0] ? t->artist : "Unknown Artist", "Unknown Artist");
        path_component(album, sizeof album, t->album[0] ? t->album : "Unknown Album", "Unknown Album");
        path_component(genre, sizeof genre, t->genre[0] ? t->genre : "Unknown Genre", "Unknown Genre");
        path_component(title, sizeof title, t->title, "Track");
        if (!realpath(t->path, target)) continue;
        snprintf(path, sizeof path, "%s/Artists/%s/%s", dir, artist, album);
        if (make_dirs(path)) return -1;
        if (put_link(path, nn, title, t->ext, i + 1, target)) made++;
        snprintf(path, sizeof path, "%s/Genres/%s", dir, genre);
        if (make_dirs(path)) return -1;
        if (put_link(path, nn, title, t->ext, i + 1, target)) made++;
        /* Media the retail software or a sync tool wrote under
         * iPod_Control/Music is the iTunes-managed half of the library. A
         * separate view names it without copying: the same inode is reached
         * from the free-range Music folder, the tag tree and this tree. */
        if (strstr(target, "/iPod_Control/Music/")) {
            snprintf(path, sizeof path, "%s/Synced from iTunes/%s/%s", dir, artist, album);
            if (make_dirs(path)) return -1;
            if (put_link(path, nn, title, t->ext, i + 1, target)) made++;
        }
    }
    return made;
}

/* ------------------------------------------------------------------ */
/* Ingest                                                              */
/* ------------------------------------------------------------------ */

/* True for the file extensions the scan can read. */
static int supported(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && (!strcasecmp(dot, ".mp3") || !strcasecmp(dot, ".m4a") ||
                   !strcasecmp(dot, ".m4b") || !strcasecmp(dot, ".wav") ||
                   !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4"));
}

/* Copy src to dst in 64 KiB blocks. Returns 0 on success, -1 when either
 * file cannot be opened or the copy fails (a partial dst is removed). */
static int copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb"), *out;
    char buf[65536];
    size_t n;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); unlink(dst); return -1; }
    if (fclose(in) || fclose(out)) { unlink(dst); return -1; }
    return 0;
}

/* Move every supported file from dir into dest, the library root. A rename
 * is used when both are on one file system, so the library never holds two
 * copies; across file systems the file is copied and the source removed.
 * A name already in the library keeps both files. Returns the number moved,
 * or -1 when dir cannot be read. */
static int ingest(const char *dir, const char *dest)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int moved = 0, clash = 0;
    if (!d) return -1;
    while ((e = readdir(d))) {
        char src[1200], dst[1300];
        if (e->d_name[0] == '.' || !supported(e->d_name)) continue;
        if (snprintf(src, sizeof src, "%s/%s", dir, e->d_name) >= (int)sizeof src) continue;
        if (snprintf(dst, sizeof dst, "%s/%s", dest, e->d_name) >= (int)sizeof dst) continue;
        if (access(dst, F_OK) == 0)
            snprintf(dst, sizeof dst, "%s/%u-%s", dest, (unsigned)++clash, e->d_name);
        if (rename(src, dst) == 0 ||
            (errno == EXDEV && copy_file(src, dst) == 0 && unlink(src) == 0))
            moved++;
    }
    closedir(d);
    return moved;
}

/* Resolve the iPod DB location (:...:) and manifest relative path for track t.
 * When tracks[i].path already lives under `disk` (an in-place vPod volume sync),
 * point iTunesDB straight at the existing file so sync avoids duplicating audio
 * into iPod_Control/Music. Tracks outside `disk` use Fnn/PODnnnn virtual paths. */
static void track_location(int i, const struct track *t, const char *disk,
                           size_t dlen, char *colon, size_t cn, char *slash, size_t sn)
{
    if (dlen > 0 && strncmp(t->path, disk, dlen) == 0 && t->path[dlen] == '/') {
        const char *rel = t->path + dlen + 1;
        snprintf(slash, sn, "%s", rel);
        colon[0] = ':';
        size_t o = 1;
        for (const char *p = rel; *p && o + 1 < cn; p++)
            colon[o++] = (*p == '/') ? ':' : *p;
        colon[o] = 0;
        return;
    }
    ipod_name(i, t, colon, cn, slash, sn);
}

/* True when the volume already carries an iTunesDB that this builder did
 * not write. iTunes/libgpod write version 0x30 or later with a signature;
 * this builder writes 0x0d. A Classic rejects the bare 0x0d file as "No
 * Music", so a scheduled scan must leave the synced database alone unless
 * the caller passes --force. */
static int native_db(const char *disk)
{
    char path[1200];
    unsigned char h[0x14];
    FILE *f;
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", disk);
    f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(h, 1, sizeof h, f);
    fclose(f);
    if (n < sizeof h || memcmp(h, "mhbd", 4)) return 0;
    uint32_t v = (uint32_t)h[0x10] | (uint32_t)h[0x11] << 8 |
                 (uint32_t)h[0x12] << 16 | (uint32_t)h[0x13] << 24;
    return v >= 0x30u;
}

/* Write the database and the manifest atomically (temporary file + rename). */
static int write_outputs(const char *disk, const char *manifest)
{
    uint32_t mac = (uint32_t)time(NULL) + MAC_EPOCH;
    struct buf b = { 0 };
    char colon[1024], slash[1024], path[1200], tmp[1300];
    FILE *mf;
    size_t dlen = strlen(disk);
    while (dlen > 1 && disk[dlen - 1] == '/') dlen--;

    size_t db = rec_start(&b, "mhbd", 0x68);
    u32(&b, 1); u32(&b, 0x0d); u32(&b, 2); u64(&b, 0x5eed5eed5eed5eedull); u16(&b, 2);
    rec_header_end(&b, db, 0x68);

    size_t sd = rec_start(&b, "mhsd", 0x60);
    u32(&b, 1);
    rec_header_end(&b, sd, 0x60);
    list_header(&b, "mhlt", (uint32_t)n_tracks);
    for (int i = 0; i < n_tracks; i++) {
        track_location(i, &tracks[i], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        mhit(&b, FIRST_TRACK_ID + (uint32_t)i, &tracks[i], colon, mac);
    }
    rec_end(&b, sd);

    sd = rec_start(&b, "mhsd", 0x60);
    u32(&b, 2);
    rec_header_end(&b, sd, 0x60);
    list_header(&b, "mhlp", 1);
    size_t pl = rec_start(&b, "mhyp", 0x6c);
    u32(&b, 1); u32(&b, (uint32_t)n_tracks); u32(&b, 1); u32(&b, mac);
    u64(&b, 0x2000000000000001ull); u32(&b, 0); u16(&b, 1); u16(&b, 0);
    rec_header_end(&b, pl, 0x6c);
    mhod_string(&b, 1, "iPod");
    for (int i = 0; i < n_tracks; i++) {
        size_t it = rec_start(&b, "mhip", 0x4c);
        u32(&b, 1); u16(&b, 0); u16(&b, 0); u32(&b, 0x1000 + (uint32_t)i + 1);
        u32(&b, FIRST_TRACK_ID + (uint32_t)i); u32(&b, mac); u32(&b, 0);
        rec_header_end(&b, it, 0x4c);
        mhod_position(&b, (uint32_t)i + 1);
        rec_end(&b, it);
    }
    rec_end(&b, pl);
    rec_end(&b, sd);
    rec_end(&b, db);

    snprintf(path, sizeof(path), "%s/iPod_Control", disk);
    mkdir(path, 0700);                               /* may already exist */
    snprintf(path, sizeof(path), "%s/iPod_Control/iTunes", disk);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/iPod_Control/iTunes/iTunesDB", disk);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f || fwrite(b.p, 1, b.n, f) != b.n || fclose(f) || rename(tmp, path)) {
        perror("podium-library: iTunesDB");
        return -1;
    }
    free(b.p);

    snprintf(tmp, sizeof(tmp), "%s.tmp", manifest);
    if (!(mf = fopen(tmp, "w"))) { perror("podium-library: manifest"); return -1; }
    for (int i = 0; i < n_tracks; i++) {
        track_location(i, &tracks[i], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        fprintf(mf, "%s\t%s\n", slash, tracks[i].path);
    }
    if (fclose(mf) || rename(tmp, manifest)) { perror("podium-library: manifest"); return -1; }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Change detection                                                    */
/* ------------------------------------------------------------------ */

/* FNV-1a over every candidate file's path, size and modification time.
 * Cheap: one stat per file, no file is opened. */
static uint64_t sig_hash = 1469598103934665603ull;
static void sig_mix(const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--) { sig_hash ^= *b++; sig_hash *= 1099511628211ull; }
}

/* Walk like walk() but only fold names, sizes and times into the hash. */
static void sig_walk(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d || depth > 8) { if (d) closedir(d); return; }
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "LOST.DIR")) continue;
        char p[1024];
        struct stat st;
        if (snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= (int)sizeof(p) || stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { sig_walk(p, depth + 1); continue; }
        if (!supported(e->d_name)) continue;
        sig_mix(p, strlen(p));
        sig_mix(&st.st_size, sizeof(st.st_size));
        sig_mix(&st.st_mtime, sizeof(st.st_mtime));
    }
    closedir(d);
}

/* Entry point: see the file comment for arguments and options. */
int main(int argc, char **argv)
{
    int force = 0, i = 1;
    const char *views = NULL, *drop = NULL, *state = NULL;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--views") && i + 1 < argc) views = argv[++i];
        else if (!strcmp(argv[i], "--ingest") && i + 1 < argc) drop = argv[++i];
        /* Accepted by the service's callers. The scan is in place by design,
         * and the manifest's .sig file is the only state needed. */
        else if (!strcmp(argv[i], "--in-place")) continue;
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) state = argv[++i];
        else { fprintf(stderr, "podium-library: unknown option %s\n", argv[i]); return 2; }
    }
    (void)state;
    if (argc - i < 3) {
        fprintf(stderr, "usage: %s [--force] [--ingest DIR] [--views DIR] "
                        "[--in-place] [--state FILE] DISK_DIR MANIFEST ROOT...\n", argv[0]);
        return 2;
    }
    const char *disk = argv[i], *manifest = argv[i + 1];
    int first_root = i + 2;
    char sigpath[1100], old[32] = { 0 }, now[32];

    /* Drops join the library before anything is read, so this run already
     * lists them. */
    if (drop) {
        int moved = ingest(drop, argv[first_root]);
        if (moved < 0) fprintf(stderr, "podium-library: cannot read %s\n", drop);
        else if (moved) printf("podium-library: %d files added from %s\n", moved, drop);
    }

    if (!force && native_db(disk)) {
        printf("podium-library: preserved native iTunesDB (version >= 0x30)\n");
        return 0;
    }

    for (i = first_root; i < argc; i++) sig_walk(argv[i], 0);
    sig_mix(argv[0], 1);                              /* format version marker */
    snprintf(now, sizeof(now), "%016llx", (unsigned long long)sig_hash);
    snprintf(sigpath, sizeof(sigpath), "%s.sig", manifest);
    FILE *s = fopen(sigpath, "r");
    if (s) { if (!fgets(old, sizeof(old), s)) old[0] = 0; fclose(s); }
    old[strcspn(old, "\n")] = 0;
    /* A requested view that is not there yet needs the tracks, so it forces a
     * rebuild; an existing one is still valid for the same library. */
    int views_missing = views && access(views, F_OK) != 0;
    if (!force && !views_missing && !strcmp(old, now) && access(manifest, R_OK) == 0) {
        printf("podium-library: unchanged (%s)\n", now);
        return 0;
    }

    tracks = calloc(MAX_TRACKS, sizeof(*tracks));
    if (!tracks) { perror("podium-library: memory"); return 1; }
    for (i = first_root; i < argc; i++) {
        /* An Audiobooks folder lists its MP3s as audiobooks too. */
        const char *base = strrchr(argv[i], '/');
        uint32_t media = (base && !strcasecmp(base + 1, "Audiobooks")) ? MEDIA_AUDIOBOOK : MEDIA_MUSIC;
        walk(argv[i], media, 0);
    }
    qsort(tracks, (size_t)n_tracks, sizeof(*tracks), by_path);
    if (write_outputs(disk, manifest)) return 1;
    if (views) {
        int made = write_views(views);
        if (made < 0) {
            fprintf(stderr, "podium-library: cannot write the view at %s\n", views);
            return 1;
        }
        printf("podium-library: %d links under %s\n", made, views);
    }
    if ((s = fopen(sigpath, "w"))) { fprintf(s, "%s\n", now); fclose(s); }
    printf("podium-library: %d tracks\n", n_tracks);
    return 0;
}
