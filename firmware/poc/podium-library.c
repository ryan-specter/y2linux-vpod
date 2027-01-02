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
 *   --views DIR    after a rebuild, write tag trees of symlinks:
 *                  DIR/Artists/<artist>/<album>/<nn title.ext>,
 *                  DIR/Album Artists/<album artist>/<album>/<nn title.ext>,
 *                  DIR/Albums/<album>/<nn title.ext> and
 *                  DIR/Genres/<genre>/<nn title.ext>. The library is
 *                  rebuilt when the tree is missing, so a start that
 *                  changes nothing leaves the last tree alone.
 *
 *   --beside DIR   for an iPod that is running, which alone may write its
 *                  drive then: leave the drive as it is and put the new
 *                  database, pictures and play counts into the one file
 *                  DIR/library (pack() below). The iPod writes them itself.
 *                  The hidden originals wait for the next plain run
 *
 * Covers and playlists: the iPod shows a cover only from iPod_Control/Artwork
 * (podium-artwork.h) and lists only the playlists in the iTunesDB, so each
 * .m3u8 of the card's Playlists folder is written there (podium-playlists.h).
 *
 * Usage: podium-library [--force] [--ingest DIR] [--views DIR] [--beside DIR]
 *            [--in-place] [--state FILE] DISK_DIR MANIFEST ROOT...
 *        podium-library --store LOCATION
 * --store makes vPod's own folder in LOCATION (vpod-store.h) and prints the
 * path of its drive. Given that drive as DISK_DIR, this program also lists
 * the media elsewhere in LOCATION, which it only reads, writes its manifest
 * beside the drive and ignores roots, --ingest and --views outside the store.
 * --in-place and --state are accepted for the library service, whose older
 * callers pass them: scanning is always in place, and the manifest's .sig
 * file is already the persistent state. Exit status: 0 built or unchanged,
 * 1 on an error writing the outputs.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
/* A build that copies this file alone has no store support. */
#if defined(__has_include)
#if __has_include("../runner/vpod-store.h")
#include "../runner/vpod-store.h"
#endif
#endif

#define MAX_TRACKS 20000
#define TEXT_MAX 256              /* bytes of UTF-8 kept per tag */
#define MUSIC_FOLDERS 50          /* F00..F49, as the iPod spreads its files */
#define MAC_EPOCH 2082844800u     /* seconds from 1904 (iPod dates) to 1970 */
#define FIRST_TRACK_ID 100
#define VAULT_DIR ".iridium-originals"
#define VAULT_STAMP "db.stamp"
#define VAULT_SPACE_MARGIN (1024u * 1024u) /* keep 1 MiB free headroom */

/* iTunesDB media-type bits (mhit+0xd0): the value picks the menu a track is
 * listed under. Values from libgpod 0.8.3 itdb.h (Itdb_Mediatype). */
enum { MEDIA_MUSIC = 1, MEDIA_MOVIE = 2, MEDIA_AUDIOBOOK = 8 };

/* One track as the database records it. Strings are UTF-8 here and are
 * converted to UTF-16 when written. */
struct track {
    char path[1024];              /* host file */
    char ext[5];                  /* upper-case short-name extension */
    char title[TEXT_MAX], artist[TEXT_MAX], album_artist[TEXT_MAX], album[TEXT_MAX], genre[TEXT_MAX];
    uint32_t size, ms, kbps, rate, number, year, media;
    const char *type_code;        /* 4-character file type, e.g. "MP3 " */
    const char *type_text;        /* the type name the iPod shows */
    int cover;                    /* the file carries a picture */
    uint32_t place;               /* where it stood in the library before (keep_places) */
    const char *shared;           /* media outside a store: the real file; `path` is where the guest sees it */
};

/* The host file that holds track t's bytes. */
#define TRACK_FILE(t) ((t)->shared ? (t)->shared : (t)->path)

static struct track *tracks;
static int n_tracks;
static int unfinished;            /* something waits for the next run: do not mark this one as done */
static volatile sig_atomic_t hurry;  /* SIGTERM: an iPod system wants the drive, finish what is begun */
static const char *beside;        /* --beside: the folder for what a running iPod writes to the drive itself */
static int keep_yt_originals = 1; /* 0 after --no-yt-originals: no hidden copy of Music/YTMusic */
static char made[8][64];          /* and its files so far, in the order the iPod has to write them */
static int n_made;
#ifdef VPOD_STORE_H
static char store_loc[STORE_PATH];        /* the location around a store's drive, "" otherwise */
static char store_disk[STORE_PATH], store_list[STORE_PATH];
static int store_shared;           /* 1 for legacy stores whose media sits outside the drive */
#endif

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* Where the drive's file `rel` is written: on the drive, or with --beside in
 * the folder for it. */
static const char *written(char *out, size_t n, const char *disk, const char *rel)
{
    if (!beside) {
        snprintf(out, n, "%s/%s", disk, rel);
        return out;
    }
    int i = 0;
    while (i < n_made && strcmp(made[i], rel)) i++;
    if (i == n_made && i < (int)(sizeof made / sizeof made[0])) snprintf(made[n_made++], sizeof made[0], "%s", rel);
    snprintf(out, n, "%s/%s", beside, strrchr(rel, '/') + 1);
    return out;
}

/* Put `n` bytes in the place of the file `path`, whole or not at all.
 * Returns 0, or -1 with errno. */
static int replace_file(const char *path, const void *b, size_t n)
{
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(b, 1, n, f) == n && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) == 0) return 0;
    int why = errno;
    unlink(tmp);
    errno = why;
    return -1;
}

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
        else if (!strcmp(id, "TPE2") || !strcmp(id, "TP2")) id3_text(t->album_artist, b, fs);
        else if (!strcmp(id, "TALB") || !strcmp(id, "TAL")) id3_text(t->album, b, fs);
        else if (!strcmp(id, "TCON") || !strcmp(id, "TCO")) id3_text(t->genre, b, fs);
        else if (!strcmp(id, "TRCK") || !strcmp(id, "TRK")) { id3_text(tmp, b, fs); t->number = (uint32_t)atoi(tmp); }
        else if (!strcmp(id, "TYER") || !strcmp(id, "TDRC") || !strcmp(id, "TYE")) { id3_text(tmp, b, fs); t->year = (uint32_t)atoi(tmp); }
        else if (!strcmp(id, "APIC") || !strcmp(id, "PIC")) t->cover = 1;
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
        if ((it = mp4_find(f, il, ie, "aART", &len))) mp4_text(f, it, len, t->album_artist);
        if ((it = mp4_find(f, il, ie, "\xa9" "alb", &len))) mp4_text(f, it, len, t->album);
        if ((it = mp4_find(f, il, ie, "\xa9gen", &len))) mp4_text(f, it, len, t->genre);
        if ((it = mp4_find(f, il, ie, "\xa9" "day", &len))) { char y[TEXT_MAX] = { 0 }; mp4_text(f, it, len, y); t->year = (uint32_t)atoi(y); }
        if ((it = mp4_find(f, il, ie, "trkn", &len))) t->number = mp4_number(f, it, len, 2);
        t->cover = mp4_find(f, il, ie, "covr", &len) != 0;
    }
    if (t->ms) t->kbps = (uint32_t)((uint64_t)t->size * 8 / t->ms);
    return 0;
}

/* True when the first track's sample entry is 'alac' (Apple Lossless). */
static int mp4_is_alac(FILE *f, struct track *t)
{
    uint32_t moov_n, n;
    long moov = mp4_find(f, 0, (long)t->size, "moov", &moov_n);
    if (!moov) return 0;
    long trak = mp4_find(f, moov, moov + moov_n, "trak", &n), e = trak + n;
    long a = trak ? mp4_find(f, trak, e, "mdia", &n) : 0;
    if (a) { e = a + n; a = mp4_find(f, a, e, "minf", &n); }
    if (a) { e = a + n; a = mp4_find(f, a, e, "stbl", &n); }
    if (a) { e = a + n; a = mp4_find(f, a, e, "stsd", &n); }
    if (!a) return 0;
    return mp4_find(f, a + 8, a + n, "alac", &n) != 0;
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
/* AIFF                                                                */
/* ------------------------------------------------------------------ */

/* 80-bit IEEE extended sample rate (the COMM chunk's last ten bytes). */
static uint32_t aiff_rate(const uint8_t *b)
{
    int exp = ((b[0] & 0x7f) << 8) | b[1];
    uint32_t mant = (uint32_t)b[2] << 24 | (uint32_t)b[3] << 16 | (uint32_t)b[4] << 8 | b[5];
    if (exp < 16383) return 0;
    int sh = exp - 16383;
    if (sh > 31) return 0;
    double v = (double)mant / (double)(1u << (31 - sh));
    return (uint32_t)(v + 0.5);
}

/* Duration, rate and channels of an AIFF/AIFC file from its COMM chunk. */
static int aiff_read(FILE *f, struct track *t)
{
    uint8_t h[12], c[8], b[18];
    uint32_t frames = 0, rate = 0;
    unsigned ch = 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "FORM", 4) ||
        (memcmp(h + 8, "AIFF", 4) && memcmp(h + 8, "AIFC", 4))) return -1;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t n = (uint32_t)c[4] << 24 | (uint32_t)c[5] << 16 | (uint32_t)c[6] << 8 | c[7];
        if (!memcmp(c, "COMM", 4) && n >= 18 && fread(b, 1, 18, f) == 18) {
            ch = (unsigned)b[0] << 8 | b[1];
            frames = (uint32_t)b[2] << 24 | (uint32_t)b[3] << 16 | (uint32_t)b[4] << 8 | b[5];
            rate = aiff_rate(b + 8);
            break;
        }
        if (!memcmp(c, "SSND", 4)) break;
        fseek(f, (long)n + (n & 1), SEEK_CUR);
    }
    if (!ch || !frames || !rate) return -1;
    t->rate = rate;
    t->ms = (uint32_t)((uint64_t)frames * 1000u / rate);
    t->kbps = 0;
    return 0;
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
        if (!book && ok && mp4_is_alac(f, t))
            t->type_text = "Apple Lossless audio file";
        if (book) t->media = MEDIA_AUDIOBOOK;
    } else if (!strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4")) {
        /* A video file is always listed under Videos > Movies. */
        ok = mp4_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, "M4V"); t->type_code = "M4V "; t->type_text = "MPEG-4 video file";
        t->media = MEDIA_MOVIE;
    } else if (!strcasecmp(dot, ".wav")) {
        ok = wav_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, "WAV"); t->type_code = "WAV "; t->type_text = "WAV audio file";
    } else if (!strcasecmp(dot, ".aif") || !strcasecmp(dot, ".aiff")) {
        ok = aiff_read(f, t) == 0 && t->ms > 0;
        strcpy(t->ext, "AIFF"); t->type_code = "AIFF"; t->type_text = "AIFF audio file";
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
#ifdef VPOD_STORE_H
        if (store_loc[0]) {
            /* Game sounds and voice memos are not music; inside iPod_Control
             * only Music becomes library records. */
            const char *base = strrchr(dir, '/');
            base = base ? base + 1 : dir;
            if (!strcasecmp(e->d_name, "Reprise") || !strcasecmp(e->d_name, "Recordings")) continue;
            if (!strcasecmp(base, "iPod_Control") && strcasecmp(e->d_name, "Music")) continue;
        }
        if (store_loc[0] ? store_lstat(p, &st) : stat(p, &st)) continue;
#else
        if (stat(p, &st)) continue;
#endif
        if (S_ISDIR(st.st_mode)) walk(p, media, depth + 1);
        else if (S_ISREG(st.st_mode) && st.st_size > 0)
            add_file(p, e->d_name, (uint32_t)st.st_size, media);
    }
    closedir(d);
}

/* Order tracks by path so the iPod names stay stable between rebuilds. Case
 * is ignored, as on the card: a location from the database, whose ending
 * track_location() lowers, finds its file. */
static int by_path(const void *a, const void *b)
{
    return strcasecmp(((const struct track *)a)->path, ((const struct track *)b)->path);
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

/* Bytes in a track record's header, as Finder writes it. A shorter one is
 * legal for the iPod's own software, but RepriseOS's Folder Sync reads fields
 * up to 0x268 and refuses the whole database ("iTunesDB track size bad") over
 * a single short record, so one song added here stopped every later import. */
#define MHIT_HEADER 0x270

/* One track record with its string records. dbid is the 64-bit persistent id
 * stored at mhit+0x70; callers pass a unique value when merging into an
 * existing database so new tracks never collide with computer-synced ids. */
static void mhit(struct buf *b, uint32_t id, uint64_t dbid, const struct track *t, const char *location, uint32_t mac)
{
    int mp3 = !strcmp(t->type_code, "MP3 ");
    uint32_t strings = 2 + !!t->album[0] + !!t->artist[0] + !!t->genre[0] + 1;
    size_t at = rec_start(b, "mhit", MHIT_HEADER);
    u32(b, strings); u32(b, id); u32(b, 1);
    /* the 4-character type is stored as a little-endian integer, i.e. reversed */
    for (int i = 3; i >= 0; i--) u8(b, (uint8_t)t->type_code[i]);
    u8(b, mp3); u8(b, mp3); u8(b, 0); u8(b, 0);      /* 0x1c: type flags, compilation, rating */
    u32(b, mac); u32(b, t->size); u32(b, t->ms); u32(b, t->number); u32(b, 0);
    u32(b, t->year); u32(b, t->kbps); u32(b, t->rate << 16);
    zero(b, 28);                                     /* 0x40: volume, times, play counts */
    u32(b, 0); u32(b, 0); u32(b, 0); u32(b, mac); u32(b, 0);   /* 0x5c: disc, discs, user, added, bookmark */
    u64(b, dbid);                                    /* 0x70: database id */
    zero(b, 4);                                      /* 0x78: checked, rating, BPM */
    u16(b, 0); u16(b, 0); u32(b, 0);                 /* 0x7c: artwork */
    zero(b, 0xa4 - 0x84);
    int spoken = t->media == MEDIA_AUDIOBOOK;
    u8(b, 2); u8(b, spoken); u8(b, spoken); u8(b, 0); /* 0xa4: no artwork, skip on shuffle, remember position */
    zero(b, 8);                                      /* 0xa8: second database id */
    u8(b, 0); u8(b, t->media == MEDIA_MOVIE);        /* 0xb0: lyrics flag, movie flag */
    zero(b, 0xd0 - 0xb2);
    u32(b, t->media);                                /* 0xd0: media type */
    rec_header_end(b, at, MHIT_HEADER);
    set32(b, at + 0x12c, t->size);                   /* the file's size once more, as Finder repeats it */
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

/* Remove everything under a derived view directory without following the
 * symlinks inside it. A view rebuild starts from empty, so removed tracks do
 * not leave dead links and two tracks with one name never gain extra copies. */
static void clear_dir(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[1500];
        if (snprintf(p, sizeof p, "%s/%s", path, e->d_name) >= (int)sizeof p) continue;
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            clear_dir(p);
            rmdir(p);
        } else {
            unlink(p);
        }
    }
    closedir(d);
}

/* Build the tag view under dir. Each track becomes one absolute symlink per
 * tree, so the view costs no space and follows every rebuild. Returns the
 * number of links made, -1 when a directory cannot be created. */
static int write_views(const char *dir)
{
    clear_dir(dir);
    int made = 0;
    for (int i = 0; i < n_tracks; i++) {
        const struct track *t = &tracks[i];
        char artist[128], album_artist[128], album[128], genre[128], title[128];
        char target[1200], path[1300];
        unsigned nn = t->number ? t->number : (unsigned)i + 1;
        path_component(artist, sizeof artist, t->artist[0] ? t->artist : "Unknown Artist", "Unknown Artist");
        path_component(album_artist, sizeof album_artist,
                       t->album_artist[0] ? t->album_artist : (t->artist[0] ? t->artist : "Unknown Artist"),
                       "Unknown Artist");
        path_component(album, sizeof album, t->album[0] ? t->album : "Unknown Album", "Unknown Album");
        path_component(genre, sizeof genre, t->genre[0] ? t->genre : "Unknown Genre", "Unknown Genre");
        path_component(title, sizeof title, t->title, "Track");
        if (!realpath(TRACK_FILE(t), target)) continue;
        snprintf(path, sizeof path, "%s/Artists/%s/%s", dir, artist, album);
        if (make_dirs(path)) return -1;
        if (put_link(path, nn, title, t->ext, i + 1, target)) made++;
        snprintf(path, sizeof path, "%s/Album Artists/%s/%s", dir, album_artist, album);
        if (make_dirs(path)) return -1;
        if (put_link(path, nn, title, t->ext, i + 1, target)) made++;
        snprintf(path, sizeof path, "%s/Albums/%s", dir, album);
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
                   !strcasecmp(dot, ".aif") || !strcasecmp(dot, ".aiff") ||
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
        while (access(dst, F_OK) == 0)              /* "1-name" may be taken too */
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
    } else
        ipod_name(i, t, colon, cn, slash, sn);
    /* The iPod's type check wants ".m4v", ".mp3" and so on and does not lower
     * every letter of a longer path, so FILM.MP4 and SONG.MP3 never started.
     * A FAT or HFS+ card finds the file under either spelling. */
    char *dot = strrchr(colon, '.');
    for (; dot && *dot; dot++)
        if (*dot >= 'A' && *dot <= 'Z') *dot += 'a' - 'A';
}

/* True when the volume already carries an iTunesDB that this builder did
 * not write, so a scheduled scan must leave it alone unless the caller passes
 * --force. iTunes and Finder write version 0x30 or later with a longer header
 * (0xbc or 0xf4 bytes); this builder's is always DB_HEADER bytes, signed or
 * not. */
#define DB_HEADER 0x6cu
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
    uint32_t header = (uint32_t)h[4] | (uint32_t)h[5] << 8 |
                      (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
    return v >= 0x30u && header != DB_HEADER;
}

/* ---- hash58 ---------------------------------------------------------
 *
 * Classic verifies the 20-byte HMAC-SHA1 at mhbd+0x58 over the whole DB
 * with db_id (0x18), the 20 bytes at 0x32 and the hash itself zeroed. The
 * 64-byte HMAC key is SHA-1(FIXED + y), where y comes from the first 8
 * bytes of the FireWire GUID. This mirrors firmware/poc/sign-db.py, which
 * documents and tests the algorithm against Finder's signed database. */
static const uint8_t HASH58_FIXED[18] = {
    0x67, 0x23, 0xfe, 0x30, 0x45, 0x33, 0xf8, 0x90, 0x99,
    0x21, 0x07, 0xc1, 0xd0, 0x12, 0xb2, 0xa1, 0x07, 0x81,
};
static const uint8_t HASH58_T1[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};
static const uint8_t HASH58_T2[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d,
};

typedef struct {
    uint32_t h[5];
    uint64_t len;
    uint8_t buf[64];
    size_t n;
} sha1_ctx;

static uint32_t rol32(uint32_t v, unsigned b) { return (v << b) | (v >> (32 - b)); }

static void sha1_block(sha1_ctx *c, const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t k, t;
        if (i < 20) { k = 0x5a827999u; t = (b & d) | (~b & e); }
        else if (i < 40) { k = 0x6ed9eba1u; t = b ^ d ^ e; }
        else if (i < 60) { k = 0x8f1bbcdcu; t = (b & d) | (b & e) | (d & e); }
        else { k = 0xca62c1d6u; t = b ^ d ^ e; }
        t += rol32(a, 5) + f + k + w[i];
        f = e; e = d; d = rol32(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}

static void sha1_init(sha1_ctx *c)
{
    c->h[0] = 0x67452301u; c->h[1] = 0xefcdab89u; c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u; c->h[4] = 0xc3d2e1f0u; c->len = 0; c->n = 0;
}

static void sha1_update(sha1_ctx *c, const void *data, size_t len)
{
    const uint8_t *p = data;
    c->len += len;
    if (c->n) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, p, take);
        c->n += take; p += take; len -= take;
        if (c->n < 64) return;
        sha1_block(c, c->buf);
        c->n = 0;
    }
    while (len >= 64) { sha1_block(c, p); p += 64; len -= 64; }
    if (len) { memcpy(c->buf, p, len); c->n = len; }
}

static void sha1_final(uint8_t md[20], sha1_ctx *c)
{
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80, zero = 0;
    sha1_update(c, &pad, 1);
    while (c->n != 56) sha1_update(c, &zero, 1);
    uint8_t tail[8];
    for (int i = 0; i < 8; i++) tail[i] = (uint8_t)(bits >> (56 - i * 8));
    memcpy(c->buf + 56, tail, 8);
    sha1_block(c, c->buf);
    for (int i = 0; i < 5; i++) {
        md[i * 4] = (uint8_t)(c->h[i] >> 24);
        md[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        md[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        md[i * 4 + 3] = (uint8_t)c->h[i];
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int guid_from_text(const char *s, uint8_t out[8])
{
    if (!s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (int i = 0; i < 8; i++) {
        int hi = hex_digit(s[i * 2]), lo = hex_digit(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

/* Read the FireWire GUID from SysInfo or SysInfoExtended (and the guest's
 * .fake.bak copies when the main files are empty). */
static int read_guid_file(const char *path, uint8_t out[8])
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 1024 * 1024) { fclose(f); return 0; }
    rewind(f);
    char *b = malloc((size_t)sz + 1);
    if (!b) { fclose(f); return 0; }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    b[got] = 0;
    int ok = 0;
    char *p = strcasestr(b, "firewireguid");
    if (p) {
        char *q = p + strlen("firewireguid");
        while (*q == ' ' || *q == '\t' || *q == ':') q++;
        if (guid_from_text(q, out)) {
            ok = 1;
        } else {
            char *s = strstr(q, "<string>");
            if (s) {
                s += strlen("<string>");
                while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
                if (guid_from_text(s, out)) ok = 1;
            }
        }
    }
    free(b);
    return ok;
}

static int read_device_guid(const char *disk, uint8_t out[8])
{
    static const char *const names[] = { "SysInfo", "SysInfo.fake.bak",
                                         "SysInfoExtended", "SysInfoExtended.fake.bak" };
    char path[1200];
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(path, sizeof path, "%s/iPod_Control/Device/%s", disk, names[i]);
        if (read_guid_file(path, out)) return 1;
    }
    return 0;
}

/* Sign a native iTunesDB with hash58, matching sign-db.py. */
static int hash58_sign(uint8_t *db, size_t n, const uint8_t guid[8])
{
    if (n < 0x6c || memcmp(db, "mhbd", 4) != 0) return 0;
    db[0x30] = 1; db[0x31] = 0;                /* hashing_scheme = 1 */
    uint8_t y[16];
    for (int i = 0; i < 4; i++) {
        unsigned a = guid[i * 2], b = guid[i * 2 + 1];
        unsigned cur;
        if (a == 0 || b == 0) {
            cur = 1;
        } else {
            unsigned x = a, yy = b;
            while (yy) { unsigned t = x % yy; x = yy; yy = t; }
            cur = (a / x) * b;
        }
        unsigned hi = (cur >> 8) & 0xff, lo = cur & 0xff;
        y[i * 4] = HASH58_T1[hi]; y[i * 4 + 1] = HASH58_T2[hi];
        y[i * 4 + 2] = HASH58_T1[lo]; y[i * 4 + 3] = HASH58_T2[lo];
    }
    uint8_t key[64] = { 0 };
    sha1_ctx c;
    sha1_init(&c);
    sha1_update(&c, HASH58_FIXED, sizeof HASH58_FIXED);
    sha1_update(&c, y, sizeof y);
    sha1_final(key, &c);
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) { ipad[i] = key[i] ^ 0x36; opad[i] = key[i] ^ 0x5c; }
    uint8_t zero[20] = { 0 };
    sha1_init(&c);
    sha1_update(&c, ipad, sizeof ipad);
    sha1_update(&c, db, 0x18);
    sha1_update(&c, zero, 8);
    sha1_update(&c, db + 0x20, 0x12);
    sha1_update(&c, zero, 20);
    sha1_update(&c, db + 0x46, 0x12);
    sha1_update(&c, zero, 20);
    sha1_update(&c, db + 0x6c, n - 0x6c);
    uint8_t inner[20];
    sha1_final(inner, &c);
    sha1_init(&c);
    sha1_update(&c, opad, sizeof opad);
    sha1_update(&c, inner, sizeof inner);
    sha1_final(db + 0x58, &c);
    return 1;
}

/* ---- vPod name ----------------------------------------------------
 *
 * The iPod's name is the master playlist title in iTunesDB. The database
 * carries two playlist datasets with a master playlist: type 2 (Finder/guest
 * playlists) and type 3 (the second playlist copy Finder uses for the device
 * name). Both must change together; a rename of only one leaves Finder and
 * the guest with different names. A small file next to iTunesDB keeps the
 * name when the database is missing or empty (a fresh card before its first
 * library build).
 */
static char vpod_name[128] = "iPod";

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* Structural check for an iTunesDB. A truncated write (the volume used to end
 * at 64 KiB while mhbd still claimed 160 KiB) leaves Finder offering only
 * Restore. Header, totals, every child record and the master-playlist list
 * must all fit the file exactly. */
static int itunesdb_valid(const uint8_t *b, size_t n)
{
    if (n < 0x6c || memcmp(b, "mhbd", 4) != 0)
        return 0;
    uint32_t hdr = rd32(b + 4), tot = rd32(b + 8);
    if (hdr < 0x68 || hdr > n || tot != n)
        return 0;
    uint32_t children = rd32(b + 0x14);
    if (children == 0 || children > 64)
        return 0;
    size_t o = hdr;
    int master = 0;
    for (uint32_t i = 0; i < children; i++) {
        if (o + 0x10 > n || memcmp(b + o, "mhsd", 4) != 0)
            return 0;
        uint32_t h = rd32(b + o + 4), t = rd32(b + o + 8);
        if (h < 0x60 || t < h || o + t > n)
            return 0;
        /* The Classic firmware reads dataset 3 (podcasts layout) before 2,
         * and libgpod accepts either as the playlist list. A database that
         * carries only one of them is still complete. */
        if (rd32(b + o + 0xc) == 2 || rd32(b + o + 0xc) == 3) {
            if (h < 0x5c || o + t < o + h + 0x5c || memcmp(b + o + h, "mhlp", 4) != 0)
                return 0;
            master = 1;
        }
        o += t;
    }
    return master && o == n;
}

static uint8_t *itunesdb_load(const char *path, size_t *n_out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0x6c || sz > 64 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    uint8_t *b = malloc((size_t)sz);
    if (!b) { fclose(f); return NULL; }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(b); return NULL; }
    *n_out = got;
    return b;
}

static int itunesdb_file_valid(const char *path)
{
    size_t n = 0;
    uint8_t *b = itunesdb_load(path, &n);
    if (!b) return 0;
    int ok = itunesdb_valid(b, n);
    free(b);
    return ok;
}

static size_t utf8_to_utf16le(const char *s, uint8_t *out, size_t max)
{
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t c = *p++;
        if (c >= 0xf0 && p[0] && p[1] && p[2]) { c = (c & 7) << 18 | (p[0] & 0x3f) << 12 | (p[1] & 0x3f) << 6 | (p[2] & 0x3f); p += 3; }
        else if (c >= 0xe0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 0x3f) << 6 | (p[1] & 0x3f); p += 2; }
        else if (c >= 0xc0 && p[0]) { c = (c & 31) << 6 | (p[0] & 0x3f); p += 1; }
        else if (c >= 0x80) c = '?';
        if (c >= 0x10000) {
            c -= 0x10000;
            uint32_t hi = 0xd800 + (c >> 10), lo = 0xdc00 + (c & 0x3ff);
            if (n + 4 > max) break;
            out[n++] = (uint8_t)hi; out[n++] = (uint8_t)(hi >> 8);
            out[n++] = (uint8_t)lo; out[n++] = (uint8_t)(lo >> 8);
        } else {
            if (n + 2 > max) break;
            out[n++] = (uint8_t)c; out[n++] = (uint8_t)(c >> 8);
        }
    }
    return n;
}

static void utf16le_to_utf8(const uint8_t *p, size_t bytes, char *out, size_t len)
{
    size_t o = 0;
    for (size_t i = 0; i + 1 < bytes && o + 4 < len; i += 2) {
        uint32_t c = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8;
        if (c >= 0xd800 && c <= 0xdbff && i + 3 < bytes) {
            uint32_t d = (uint32_t)p[i + 2] | (uint32_t)p[i + 3] << 8;
            if (d >= 0xdc00 && d <= 0xdfff) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i += 2; }
        }
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xc0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 0x3f)); }
        else if (c < 0x10000) { out[o++] = (char)(0xe0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3f)); out[o++] = (char)(0x80 | (c & 0x3f)); }
        else { out[o++] = (char)(0xf0 | (c >> 18)); out[o++] = (char)(0x80 | ((c >> 12) & 0x3f)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3f)); out[o++] = (char)(0x80 | (c & 0x3f)); }
    }
    out[o] = 0;
}

static int itunesdb_find_master_title(const uint8_t *b, size_t n, uint32_t want_type,
                                      size_t *mhod_off, size_t *mhod_len,
                                      size_t *mhyp_off, size_t *mhsd_off, size_t *str_off, uint32_t *str_bytes)
{
    if (n < 0x6c || memcmp(b, "mhbd", 4) != 0)
        return 0;
    uint32_t mhbd_hdr = rd32(b + 4), mhbd_tot = rd32(b + 8);
    if (mhbd_hdr < 0x68 || mhbd_hdr > n)
        return 0;
    if (mhbd_tot > n || mhbd_tot < mhbd_hdr)
        mhbd_tot = (uint32_t)n;
    size_t o = mhbd_hdr;
    while (o + 12 <= mhbd_tot) {
        if (memcmp(b + o, "mhsd", 4) != 0)
            break;
        uint32_t hdr = rd32(b + o + 4), tot = rd32(b + o + 8);
        if (hdr < 0x60 || tot < hdr || o + tot > mhbd_tot)
            break;
        if (rd32(b + o + 0xc) == want_type) {
            size_t mhlp = o + hdr;
            if (mhlp + 12 <= o + tot && memcmp(b + mhlp, "mhlp", 4) == 0) {
                uint32_t count = rd32(b + mhlp + 8);
                size_t mo = mhlp + rd32(b + mhlp + 4);
                for (uint32_t pi = 0; pi < count; pi++) {
                    if (mo + 12 > o + tot || memcmp(b + mo, "mhyp", 4) != 0)
                        break;
                    uint32_t mh = rd32(b + mo + 4), mt = rd32(b + mo + 8);
                    if (mh < 0x6c || mt < mh || mo + mt > o + tot)
                        break;
                    size_t ho = mo + mh;
                    while (ho + 12 <= mo + mt) {
                        if (memcmp(b + ho, "mhod", 4) != 0)
                            break;
                        uint32_t hh = rd32(b + ho + 4), ht = rd32(b + ho + 8);
                        if (hh < 0x18 || ht < hh || ho + ht > mo + mt)
                            break;
                        if (rd32(b + ho + 0xc) == 1) {
                            uint32_t bytes = rd32(b + ho + 0x1c);
                            if (0x28 + (size_t)bytes <= ht && (bytes % 2) == 0) {
                                *mhod_off = ho; *mhod_len = ht; *mhyp_off = mo; *mhsd_off = o;
                                *str_off = ho + 0x28; *str_bytes = bytes;
                                return 1;
                            }
                        }
                        ho += ht;
                    }
                    mo += mt;
                }
            }
        }
        o += tot;
    }
    return 0;
}

static int itunesdb_read_name_file(const char *path, char *out, size_t len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long sz = ftell(f);
    if (sz < 0x6c || sz > 64 * 1024 * 1024) { fclose(f); return 0; }
    rewind(f);
    uint8_t *b = malloc((size_t)sz);
    if (!b) { fclose(f); return 0; }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(b); return 0; }
    size_t mo, ml, po, so, stro;
    uint32_t bytes;
    int ok = itunesdb_find_master_title(b, got, 3, &mo, &ml, &po, &so, &stro, &bytes) ||
             itunesdb_find_master_title(b, got, 2, &mo, &ml, &po, &so, &stro, &bytes);
    if (ok)
        utf16le_to_utf8(b + stro, bytes, out, len);
    free(b);
    return ok && out[0] != 0;
}

/* Read the master playlist title. A card whose main iTunesDB is empty (the
 * guest has not written it yet) still carries its name in the backups the
 * guest keeps beside it; adopt that name instead of asking again. */
static int itunesdb_read_name(const char *disk, char *out, size_t len)
{
    static const char *const names[] = { "iTunesDB", "iTunesDB.fake.bak", "iTunesDB.rfs-old" };
    char path[1200];
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(path, sizeof path, "%s/iPod_Control/iTunes/%s", disk, names[i]);
        if (itunesdb_read_name_file(path, out, len))
            return 1;
    }
    return 0;
}

/* Rename the master playlist title in one playlist dataset (type 2 or 3).
 * Returns 1 when a title was replaced, 0 when that dataset is absent and -1
 * on allocation failure. Sizes of the containing records grow by the UTF-16
 * length difference; the caller validates and signs once, after both copies. */
static int itunesdb_rename_dataset(uint8_t **pb, size_t *pn, uint32_t ds_type, const char *name)
{
    uint8_t *b = *pb;
    size_t got = *pn;
    size_t mo, ml, po, so, stro;
    uint32_t bytes;
    if (!itunesdb_find_master_title(b, got, ds_type, &mo, &ml, &po, &so, &stro, &bytes))
        return 0;
    uint8_t u16[512];
    size_t u16n = utf8_to_utf16le(name, u16, sizeof u16);
    size_t new_len = 0x28 + u16n;
    long delta = (long)new_len - (long)ml;
    size_t new_size = (size_t)((long)got + delta);
    uint8_t *nb = malloc(new_size);
    if (!nb) return -1;
    memcpy(nb, b, mo);
    memcpy(nb + mo, "mhod", 4);
    wr32(nb + mo + 4, 0x18);
    wr32(nb + mo + 8, (uint32_t)new_len);
    wr32(nb + mo + 0xc, 1);
    wr32(nb + mo + 0x10, 0);
    wr32(nb + mo + 0x14, 0);
    wr32(nb + mo + 0x18, 1);
    wr32(nb + mo + 0x1c, (uint32_t)u16n);
    wr32(nb + mo + 0x20, 1);
    wr32(nb + mo + 0x24, 0);
    memcpy(nb + mo + 0x28, u16, u16n);
    memcpy(nb + mo + new_len, b + mo + ml, got - (mo + ml));
    wr32(nb + 8, (uint32_t)((long)rd32(b + 8) + delta));
    wr32(nb + so + 8, (uint32_t)((long)rd32(b + so + 8) + delta));
    wr32(nb + po + 8, (uint32_t)((long)rd32(b + po + 8) + delta));
    free(b);
    *pb = nb;
    *pn = new_size;
    return 1;
}

static int itunesdb_set_name_file(const char *path, const char *name, const uint8_t *guid)
{
    char tmp[1300];
    FILE *f = fopen(path, "rb");
    if (!f)
        return 1;                               /* no database yet: fallback file only */
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0x6c || sz > 64 * 1024 * 1024) { fclose(f); return 1; }
    rewind(f);
    uint8_t *b = malloc((size_t)sz);
    if (!b) { fclose(f); return -1; }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(b); return -1; }
    if (!itunesdb_valid(b, got)) { free(b); return 1; }
    int r3 = itunesdb_rename_dataset(&b, &got, 3, name);
    int r2 = itunesdb_rename_dataset(&b, &got, 2, name);
    if (r3 < 0 || r2 < 0) { free(b); return -1; }
    if (r3 == 0 && r2 == 0) { free(b); return 1; }
    /* A native (version >= 0x30) DB must be re-signed or Classic rejects it.
     * Re-check the structure first: each rename changes three total sizes. */
    if (!itunesdb_valid(b, got) ||
        (rd32(b + 0x10) >= 0x30 && (!guid || !hash58_sign(b, got, guid)))) {
        free(b);
        return -1;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *out = fopen(tmp, "wb");
    int rc = 0;
    if (!out || fwrite(b, 1, got, out) != got || fclose(out) != 0 || rename(tmp, path) != 0)
        rc = -1;
    free(b);
    return rc;
}

static int copy_file_atomic(const char *from, const char *to)
{
    size_t n = 0;
    uint8_t *b = itunesdb_load(from, &n);
    if (!b) return -1;
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *out = fopen(tmp, "wb");
    int rc = 0;
    if (!out || fwrite(b, 1, n, out) != n || fclose(out) != 0 || rename(tmp, to) != 0)
        rc = -1;
    free(b);
    return rc;
}

/* Give every track record of a valid database a header of MHIT_HEADER bytes.
 * The added fields are zero, except the repeated file size. Earlier builds of
 * this tool, and other sync programs, wrote shorter ones. The caller signs the
 * result. Returns how many records grew, or -1 without memory (*pb is then
 * unchanged). */
static int find_mhsd(const uint8_t *b, size_t n, uint32_t want_type,
                     size_t *off, uint32_t *hdr, uint32_t *tot);
static int widen_tracks(uint8_t **pb, size_t *pn)
{
    const uint8_t *b = *pb;
    size_t sd;
    uint32_t sd_hdr, sd_tot;
    if (!find_mhsd(b, *pn, 1, &sd, &sd_hdr, &sd_tot)) return 0;
    size_t list = sd + sd_hdr, end = sd + sd_tot;
    if (list + 0x0c > end || memcmp(b + list, "mhlt", 4) != 0) return 0;
    size_t first = list + rd32(b + list + 4), o = first;
    uint32_t count = rd32(b + list + 8);
    int grown = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (o + 0x28 > end || memcmp(b + o, "mhit", 4) != 0) return 0;
        uint32_t hdr = rd32(b + o + 4), tot = rd32(b + o + 8);
        if (hdr < 0x28 || tot < hdr || tot > end - o) return 0;   /* damaged: not ours to rewrite */
        grown += hdr < MHIT_HEADER;
        o += tot;
    }
    if (!grown) return 0;

    uint8_t *out = calloc(1, *pn + (size_t)grown * MHIT_HEADER);
    if (!out) return -1;
    memcpy(out, b, first);
    size_t w = first;
    o = first;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t hdr = rd32(b + o + 4), tot = rd32(b + o + 8);
        uint32_t wide = hdr < MHIT_HEADER ? MHIT_HEADER : hdr;
        memcpy(out + w, b + o, hdr);
        memcpy(out + w + wide, b + o + hdr, tot - hdr);
        wr32(out + w + 4, wide);
        wr32(out + w + 8, tot - hdr + wide);
        if (hdr <= 0x12c)
            wr32(out + w + 0x12c, rd32(b + o + 0x24));
        w += tot - hdr + wide;
        o += tot;
    }
    memcpy(out + w, b + o, *pn - o);
    uint32_t added = (uint32_t)(w - o);
    wr32(out + sd + 8, sd_tot + added);
    wr32(out + 8, rd32(b + 8) + added);
    *pn += added;
    free(*pb);
    *pb = out;
    return grown;
}

/* Make the main iTunesDB structurally sound and signed for the active GUID.
 * A damaged main database is restored from the guest's newest valid backup.
 * Returns 0 when the main database is valid at return, 1 when no valid copy
 * exists (the caller may then rebuild it from the music folders), -1 on I/O
 * or signing failure. */
static int itunesdb_repair(const char *disk, const char *guid_hex)
{
    static const char *const backups[] = { "iTunesDB.fake.bak", "iTunesDB.rfs-old" };
    char path[1200], bak[1200];
    uint8_t guid[8];
    /* The active identity's GUID (--guid) is the one the guest verifies
     * against; the card's SysInfo can be stale after a model change. */
    int have_guid = guid_hex && guid_from_text(guid_hex, guid);
    if (!have_guid)
        have_guid = read_device_guid(disk, guid);
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", disk);
    if (!itunesdb_file_valid(path)) {
        int restored = 0;
        for (size_t i = 0; i < sizeof backups / sizeof backups[0]; i++) {
            snprintf(bak, sizeof bak, "%s/iPod_Control/iTunes/%s", disk, backups[i]);
            if (itunesdb_file_valid(bak) && copy_file_atomic(bak, path) == 0) {
                restored = 1;
                break;
            }
        }
        if (!restored)
            return 1;
    }
    size_t n = 0;
    uint8_t *b = itunesdb_load(path, &n);
    if (!b) return -1;
    if (!itunesdb_valid(b, n)) { free(b); return 1; }
    int rc = 0;
    if (rd32(b + 0x10) >= 0x30) {
        if (!have_guid) { free(b); return -1; }
        int grown = widen_tracks(&b, &n);
        if (grown < 0) { free(b); return -1; }
        uint8_t old[20];
        memcpy(old, b + 0x58, 20);
        if (!hash58_sign(b, n, guid)) { free(b); return -1; }
        if (grown || memcmp(old, b + 0x58, 20) != 0) {
            char tmp[1300];
            snprintf(tmp, sizeof tmp, "%s.tmp", path);
            FILE *out = fopen(tmp, "wb");
            if (!out || fwrite(b, 1, n, out) != n || fclose(out) != 0 || rename(tmp, path) != 0)
                rc = -1;
        }
    }
    free(b);
    return rc;
}

static int itunesdb_set_name(const char *disk, const char *name, const char *guid_hex)
{
    static const char *const names[] = { "iTunesDB", "iTunesDB.fake.bak", "iTunesDB.rfs-old" };
    char path[1200];
    uint8_t guid[8];
    int have_guid = guid_hex && guid_from_text(guid_hex, guid);
    if (!have_guid)
        have_guid = read_device_guid(disk, guid);
    /* Repair first: if the main database was truncated, the rename must act
     * on a restored copy, not silently skip it and leave Finder a corrupt iPod. */
    (void)itunesdb_repair(disk, guid_hex);
    int rc = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(path, sizeof path, "%s/iPod_Control/iTunes/%s", disk, names[i]);
        int r = itunesdb_set_name_file(path, name, have_guid ? guid : NULL);
        if (r < 0)
            rc = -1;
    }
    return rc;
}

static int read_name_file(const char *disk, char *out, size_t len)
{
    char path[1200];
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/vpod-name", disk);
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    if (!fgets(out, (int)len, f)) { fclose(f); return 0; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    return out[0] != 0;
}

static int write_name_file(const char *disk, const char *name)
{
    char dir[1200], path[1300], tmp[1400];
    snprintf(dir, sizeof dir, "%s/iPod_Control", disk);
    mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/iPod_Control/iTunes", disk);
    mkdir(dir, 0700);
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/vpod-name", disk);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;
    int ok = fprintf(f, "%s\n", name) > 0 && fclose(f) == 0 && rename(tmp, path) == 0;
    return ok ? 0 : -1;
}

/* 1 when the card carries a chosen name (a custom iTunesDB title or the
 * fallback file); 0 for a fresh card whose title is still the default. */
static int load_vpod_name(const char *disk)
{
    char dbname[128] = "";
    int have_db = itunesdb_read_name(disk, dbname, sizeof dbname);
    if (have_db && dbname[0] && strcmp(dbname, "iPod") != 0) {
        snprintf(vpod_name, sizeof vpod_name, "%s", dbname);
        return 1;
    }
    if (read_name_file(disk, vpod_name, sizeof vpod_name))
        return 1;
    snprintf(vpod_name, sizeof vpod_name, "iPod");
    return 0;
}

/* Give a freshly made drive the identity files a properly synced iPod has:
 * Device/SysInfo and SysInfoExtended (model, serial, FireWire GUID) and
 * iTunes/iTunesPrefs with disk use enabled (byte 0x1F), so Finder, Music,
 * iTunes, Apple Devices and libgpod see an iPod and keep it mounted. Never
 * replaces a file that is already there and not empty. */
static int ensure_drive_identity(const char *disk, const char *guid_hex)
{
    char dir[1200], path[1300];
    uint8_t g[8];
    int have_guid = (guid_hex && guid_from_text(guid_hex, g)) || read_device_guid(disk, g);
    snprintf(dir, sizeof dir, "%s/iPod_Control", disk);
    (void)mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/iPod_Control/Device", disk);
    (void)mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/iPod_Control/iTunes", disk);
    (void)mkdir(dir, 0700);

    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesPrefs", disk);
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < 32) {
        uint8_t prefs[128] = { 0 };
        memcpy(prefs, "frpd", 4);
        prefs[0x1f] = 1;                            /* Enable Disk Use */
        if (replace_file(path, prefs, sizeof prefs) != 0) return -1;
    }
    if (!have_guid) return 0;
    char guid[17], serial[16];
    snprintf(guid, sizeof guid, "%02X%02X%02X%02X%02X%02X%02X%02X",
             g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7]);
    snprintf(serial, sizeof serial, "VP%02X%02X%02X%02X%X", g[4], g[5], g[6], g[7], g[3] & 0xf);
    snprintf(path, sizeof path, "%s/iPod_Control/Device/SysInfo", disk);
    if (stat(path, &st) != 0 || st.st_size == 0) {
        char text[768];
        int n = snprintf(text, sizeof text,
            "BoardHwName: iPod P39\n"
            "pszSerialNumber: %s\n"
            "ModelNumStr: xB565\n"
            "FireWireGuid: 0x%s\n"
            "BoardHwSwInterfaceRev: 0x00130100 (2.0.5)\n"
            "policyFlags: 0x00000001\n"
            "visibleBuildID: 2.0.5\n"
            "FireWireVersion: 1.62\n"
            "FamilyID: 11\n"
            "UpdaterFamilyID: 38\n"
            "ModelFamily: iPod Classic\n"
            "Generation: 6.5th Gen\n"
            "Capacity: 120GB\n"
            "Color: Black\n"
            "USBProductID: 0x1261\n", serial, guid);
        if (n <= 0 || n >= (int)sizeof text || replace_file(path, text, (size_t)n) != 0) return -1;
    }
    snprintf(path, sizeof path, "%s/iPod_Control/Device/SysInfoExtended", disk);
    if (stat(path, &st) != 0 || st.st_size == 0) {
        char plist[1400];
        int n = snprintf(plist, sizeof plist,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\">\n<dict>\n"
            "\t<key>FireWireGUID</key>\n\t<string>%s</string>\n"
            "\t<key>SerialNumber</key>\n\t<string>%s</string>\n"
            "\t<key>FamilyID</key>\n\t<integer>11</integer>\n"
            "\t<key>UpdaterFamilyID</key>\n\t<integer>38</integer>\n"
            "\t<key>BuildID</key>\n\t<integer>33882112</integer>\n"
            "\t<key>VisibleBuildID</key>\n\t<string>2.0.5</string>\n"
            "\t<key>DBVersion</key>\n\t<integer>48</integer>\n"
            "\t<key>ProductType</key>\n\t<string>iPod Classic</string>\n"
            "\t<key>VolumeFormat</key>\n\t<string>FAT32</string>\n"
            "</dict>\n</plist>\n", guid, serial);
        if (n <= 0 || n >= (int)sizeof plist || replace_file(path, plist, (size_t)n) != 0) return -1;
    }
    return 0;
}

/* Write the database and the manifest atomically (temporary file + rename).
 * With the iPod's GUID (guid_hex, else the card's SysInfo) the database is
 * signed for it, as version 0x30: without that a Classic shows "No Music" and
 * Finder and iTunes say that the iPod's contents could not be read and offer
 * only Restore (Y2 and macOS, 2026-12-22). */
static int artwork_apply(const char *disk, uint8_t *db, size_t n, int ours);
static int playlists_apply(const char *disk, uint8_t **pdb, size_t *pn);
static void playcounts_follow(const char *disk, const uint8_t *db, size_t n);
static int write_outputs(const char *disk, const char *manifest, const char *guid_hex)
{
    uint8_t guid[8];
    uint32_t mac = (uint32_t)time(NULL) + MAC_EPOCH;
    struct buf b = { 0 };
    char colon[1024], slash[1024], path[1200], tmp[1300];
    FILE *mf;
    size_t dlen = strlen(disk);
    while (dlen > 1 && disk[dlen - 1] == '/') dlen--;
    int named = load_vpod_name(disk);

    size_t db = rec_start(&b, "mhbd", DB_HEADER);
    u32(&b, 1); u32(&b, 0x0d); u32(&b, 2); u64(&b, 0x5eed5eed5eed5eedull); u16(&b, 2);
    rec_header_end(&b, db, DB_HEADER);

    size_t sd = rec_start(&b, "mhsd", 0x60);
    u32(&b, 1);
    rec_header_end(&b, sd, 0x60);
    list_header(&b, "mhlt", (uint32_t)n_tracks);
    for (int i = 0; i < n_tracks; i++) {
        track_location(i, &tracks[i], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        uint32_t tid = FIRST_TRACK_ID + (uint32_t)i;
        mhit(&b, tid, 0x1000000000000000ull + tid, &tracks[i], colon, mac);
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
    mhod_string(&b, 1, vpod_name);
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
    (void)artwork_apply(disk, b.p, b.n, 1);
    (void)playlists_apply(disk, &b.p, &b.n);
    if (!beside) (void)ensure_drive_identity(disk, guid_hex);
    if ((guid_hex && guid_from_text(guid_hex, guid)) || read_device_guid(disk, guid)) {
        b.p[db + 0x10] = 0x30;
        hash58_sign(b.p + db, b.n - db, guid);
    } else
        fprintf(stderr, "podium-library: no GUID; a computer will not accept this iTunesDB\n");

    if (!beside) {
        snprintf(path, sizeof(path), "%s/iPod_Control", disk);
        mkdir(path, 0700);                           /* may already exist */
        snprintf(path, sizeof(path), "%s/iPod_Control/iTunes", disk);
        mkdir(path, 0700);
    }
    playcounts_follow(disk, b.p, b.n);
    if (replace_file(written(path, sizeof path, disk, "iPod_Control/iTunes/iTunesDB"), b.p, b.n) != 0) {
        perror("podium-library: iTunesDB");
        return -1;
    }
    free(b.p);

    snprintf(tmp, sizeof(tmp), "%s.tmp", manifest);
    if (!(mf = fopen(tmp, "w"))) { perror("podium-library: manifest"); return -1; }
    for (int i = 0; i < n_tracks; i++) {
        track_location(i, &tracks[i], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        fprintf(mf, "%s\t%s\n", slash, TRACK_FILE(&tracks[i]));
    }
    if (fclose(mf) || rename(tmp, manifest)) { perror("podium-library: manifest"); return -1; }
    if (named && !beside)
        write_name_file(disk, vpod_name);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Change detection                                                    */
/* ------------------------------------------------------------------ */

/* FNV-1a over every candidate file's path, size and modification time.
 * Cheap: one stat per file, no file is opened. The service comes by every five
 * seconds, so a card on which nothing changed must cost next to nothing. */
static uint64_t sig_hash;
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
        const char *dot = strrchr(e->d_name, '.');
        if (!supported(e->d_name) && (!dot || strcasecmp(dot, ".m3u8"))) continue;
        sig_mix(p, strlen(p));
        sig_mix(&st.st_size, sizeof(st.st_size));
        sig_mix(&st.st_mtime, sizeof(st.st_mtime));
    }
    closedir(d);
}

#ifdef VPOD_STORE_H
/* 1 when a media file from outside the store belongs to the music library.
 * On an iPod volume a computer synced, its native database already lists the
 * music; game sounds and voice memos are files of the drive, not songs. */
static int shared_library_path(const char *vol)
{
    if (store_loc[0] && store_native_ipod(store_loc)) {
        if (!strncasecmp(vol, "iPod_Control/Music/", 19)) return 1;
        if (!strncasecmp(vol, "iPod_Control/", 13) || !strncasecmp(vol, "Reprise/", 8) ||
            !strncasecmp(vol, "Recordings/", 11)) return 0;
        return 1;
    }
    if (!strncasecmp(vol, "Reprise/", 8) || !strncasecmp(vol, "Shared/Reprise/", 15) ||
        !strncasecmp(vol, "Recordings/", 11)) return 0;
    return 1;
}

/* Fold one media file from outside the store into the signature. */
static void shared_sig(void *ctx, const char *host, const char *vol, const struct stat *st)
{
    (void)ctx;
    if (!shared_library_path(vol) || !supported(host)) return;
    sig_mix(host, strlen(host));
    sig_mix(&st->st_size, sizeof(st->st_size));
    sig_mix(&st->st_mtime, sizeof(st->st_mtime));
}

/* Add one media file from outside the store at the place where vdisk.c
 * shows it. A file of the drive itself keeps that place. */
static void shared_add(void *ctx, const char *host, const char *vol, const struct stat *st)
{
    char at[STORE_PATH];
    struct stat own;
    (void)ctx;
    if (!shared_library_path(vol) || !supported(host)) return;
    if (store_join(at, sizeof at, store_disk, vol) || lstat(at, &own) == 0) return;
    const char *base = strrchr(host, '/');
    int before = n_tracks;
    add_file(host, base ? base + 1 : host, (uint32_t)st->st_size,
             strncasecmp(vol, "Audiobooks/", 11) ? MEDIA_MUSIC : MEDIA_AUDIOBOOK);
    if (n_tracks == before) return;
    struct track *t = &tracks[before];
    if (!(t->shared = strdup(host))) { n_tracks--; return; }
    snprintf(t->path, sizeof t->path, "%s", at);
}

/* 1 when `path` lies inside the folder `dir`, with no way back out. */
static int inside(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    return !strncmp(path, dir, n) && path[n] == '/' && !strstr(path + n, "/..");
}
#endif

/* ---- Native iTunesDB merge -----------------------------------------
 *
 * When a computer syncs the iPod, it writes a native iTunesDB (version >= 0x30,
 * longer mhbd header) containing only the computer's library, while leaving
 * files outside iPod_Control/ (such as Music/YTMusic/ downloaded on the player)
 * untouched on disk. To make those player-downloaded songs survive a sync
 * without losing any computer track, playlist, smart playlist, or play count,
 * this merges only non-iPod_Control/ tracks that are absent from mhsd type 1
 * (mhlt), appends matching mhip entries to the master playlist in mhsd type 2
 * (and type 3 when it carries an explicit master playlist), leaves every other
 * record byte-for-byte intact, and re-signs with hash58. */

/* Replace [off, off + old_len) in *pb (length *pn) with ins[0..ins_len). */
static int buf_splice(uint8_t **pb, size_t *pn, size_t off, size_t old_len,
                      const uint8_t *ins, size_t ins_len)
{
    if (off > *pn || old_len > *pn - off) return -1;
    if (ins_len > old_len && ins_len - old_len > SIZE_MAX - *pn) return -1;
    size_t new_n = *pn - old_len + ins_len;
    uint8_t *nb = malloc(new_n ? new_n : 1);
    if (!nb) return -1;
    if (off) memcpy(nb, *pb, off);
    if (ins_len) memcpy(nb + off, ins, ins_len);
    size_t tail = *pn - (off + old_len);
    if (tail) memcpy(nb + off + ins_len, *pb + off + old_len, tail);
    free(*pb);
    *pb = nb;
    *pn = new_n;
    return 0;
}

/* Locate the mhsd dataset matching want_type in a validated iTunesDB. */
static int find_mhsd(const uint8_t *b, size_t n, uint32_t want_type,
                     size_t *off_out, uint32_t *hdr_out, uint32_t *tot_out)
{
    size_t o = rd32(b + 4);
    uint32_t children = rd32(b + 0x14);
    for (uint32_t i = 0; i < children && o + 0x10 <= n; i++) {
        uint32_t h = rd32(b + o + 4), t = rd32(b + o + 8);
        if (memcmp(b + o, "mhsd", 4) != 0 || h < 0x60 || t < h || t > n - o)
            return 0;
        if (rd32(b + o + 0xc) == want_type) {
            *off_out = o;
            *hdr_out = h;
            *tot_out = t;
            return 1;
        }
        o += t;
    }
    return 0;
}

/* Growable list of existing track location strings from mhlt. */
struct loc_list {
    char **items;
    size_t n, cap;
};

static int loc_list_add(struct loc_list *l, const char *s)
{
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 64;
        char **ni = realloc(l->items, nc * sizeof(*ni));
        if (!ni) return -1;
        l->items = ni;
        l->cap = nc;
    }
    char *copy = strdup(s);
    if (!copy) return -1;
    l->items[l->n++] = copy;
    return 0;
}

static int loc_list_has(const struct loc_list *l, const char *s)
{
    for (size_t i = 0; i < l->n; i++) {
        if (strcasecmp(l->items[i], s) == 0) return 1;
    }
    return 0;
}

static void loc_list_free(struct loc_list *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->n = l->cap = 0;
}

/* The text record of `kind` (2: location) of the track record t of `len` bytes. */
static int mhit_text(const uint8_t *t, uint32_t len, uint32_t kind, char *out, size_t n)
{
    for (uint32_t o = rd32(t + 4); o + 0x28 <= len && rd32(t + o + 8) >= 0x18 && rd32(t + o + 8) <= len - o; o += rd32(t + o + 8)) {
        uint32_t bytes = rd32(t + o + 0x1c);
        if (rd32(t + o + 0xc) != kind || bytes > rd32(t + o + 8) - 0x28) continue;
        if (rd32(t + o + 0x20) == 2) snprintf(out, n, "%.*s", (int)bytes, (const char *)t + o + 0x28);
        else utf16le_to_utf8(t + o + 0x28, bytes, out, n);
        return out[0] != 0;
    }
    return 0;
}

#include "podium-artwork.h"
#include "podium-playlists.h"

/* Walk mhsd type 1 (mhlt) to collect existing location strings, highest
 * track id, highest 64-bit dbid, track count, and byte offset right after the
 * last mhit where new mhit records can be inserted. */
static int scan_mhlt(const uint8_t *b, size_t n, struct loc_list *locs,
                     uint32_t *count_out, uint32_t *max_tid_out,
                     uint64_t *max_dbid_out, size_t *ins_off_out)
{
    size_t sd_off;
    uint32_t sd_hdr, sd_tot;
    if (!find_mhsd(b, n, 1, &sd_off, &sd_hdr, &sd_tot)) return 0;
    size_t sd_end = sd_off + sd_tot;
    size_t mhlt = sd_off + sd_hdr;
    if (mhlt + 0x0c > sd_end || memcmp(b + mhlt, "mhlt", 4) != 0) return 0;
    uint32_t mhlt_hdr = rd32(b + mhlt + 4);
    uint32_t count = rd32(b + mhlt + 8);
    if (mhlt_hdr < 0x5c || mhlt_hdr > sd_end - mhlt) return 0;

    uint32_t max_tid = FIRST_TRACK_ID - 1;
    uint64_t max_dbid = 0x1000000000000000ull;
    size_t mo = mhlt + mhlt_hdr;
    for (uint32_t ti = 0; ti < count; ti++) {
        if (mo + 0x14 > sd_end || memcmp(b + mo, "mhit", 4) != 0) return 0;
        uint32_t mh = rd32(b + mo + 4), mt = rd32(b + mo + 8);
        uint32_t n_mhod = rd32(b + mo + 0x0c);
        if (mh < 0x14 || mt < mh || mt > sd_end - mo) return 0;
        uint32_t tid = rd32(b + mo + 0x10);
        if (tid > max_tid) max_tid = tid;
        if (mh >= 0x78) {
            uint64_t dbid = rd64(b + mo + 0x70);
            if (dbid > max_dbid) max_dbid = dbid;
        }
        size_t ho = mo + mh, mhit_end = mo + mt;
        for (uint32_t hi = 0; hi < n_mhod && ho + 0x18 <= mhit_end; hi++) {
            if (memcmp(b + ho, "mhod", 4) != 0) return 0;
            uint32_t hh = rd32(b + ho + 4), ht = rd32(b + ho + 8);
            if (hh < 0x18 || ht < hh || ht > mhit_end - ho) return 0;
            if (rd32(b + ho + 0x0c) == 2 && ht >= 0x28) {
                uint32_t enc = rd32(b + ho + 0x20);
                uint32_t bytes = rd32(b + ho + 0x1c);
                if (bytes <= ht - 0x28) {
                    char loc[1024];
                    loc[0] = 0;
                    if (enc == 2) {
                        size_t cpy = bytes < sizeof(loc) - 1 ? bytes : sizeof(loc) - 1;
                        memcpy(loc, b + ho + 0x28, cpy);
                        loc[cpy] = 0;
                    } else if ((bytes % 2) == 0) {
                        utf16le_to_utf8(b + ho + 0x28, bytes, loc, sizeof(loc));
                    }
                    if (loc[0] && loc_list_add(locs, loc) != 0) return -1;
                }
            }
            ho += ht;
        }
        mo = mhit_end;
    }
    *count_out = count;
    *max_tid_out = max_tid;
    *max_dbid_out = max_dbid;
    *ins_off_out = mo;
    return 1;
}

#include "podium-playcounts.h"

/* Append new_ids[0..n_add-1] as mhip entries to the master playlist inside
 * mhsd ds_type (2 or 3). Every non-master playlist (user, smart, podcast) and
 * every existing mhip is preserved byte-for-byte. Stale master-playlist sort
 * index / jump table records (mhod 52 and 53) are dropped because their array
 * lengths would no longer match the updated mhip count. Returns 1 when updated,
 * 0 when no matching master playlist is present, -1 on error. */
static int merge_master_playlist(uint8_t **pb, size_t *pn, uint32_t ds_type,
                                 const uint32_t *new_ids, int n_add, uint32_t mac)
{
    uint8_t *b = *pb;
    size_t n = *pn;
    size_t sd_off;
    uint32_t sd_hdr, sd_tot;
    if (!find_mhsd(b, n, ds_type, &sd_off, &sd_hdr, &sd_tot)) return 0;
    size_t sd_end = sd_off + sd_tot;
    size_t mhlp = sd_off + sd_hdr;
    if (mhlp + 0x0c > sd_end || memcmp(b + mhlp, "mhlp", 4) != 0) return 0;
    uint32_t mhlp_hdr = rd32(b + mhlp + 4);
    uint32_t pl_count = rd32(b + mhlp + 8);
    if (mhlp_hdr < 0x5c || mhlp_hdr > sd_end - mhlp) return 0;

    size_t po = mhlp + mhlp_hdr;
    size_t master_off = 0, first_off = 0;
    int found_master = 0, found_first = 0;
    for (uint32_t pi = 0; pi < pl_count; pi++) {
        if (po + 0x18 > sd_end || memcmp(b + po, "mhyp", 4) != 0) return -1;
        uint32_t ph = rd32(b + po + 4), pt = rd32(b + po + 8);
        if (ph < 0x6c || pt < ph || pt > sd_end - po) return -1;
        if (!found_first) { first_off = po; found_first = 1; }
        if (b[po + 0x14] == 1) { master_off = po; found_master = 1; break; }
        po += pt;
    }
    if (!found_master) {
        if (ds_type == 2 && found_first) master_off = first_off;
        else return 0;
    }

    uint32_t ph = rd32(b + master_off + 4);
    uint32_t pt = rd32(b + master_off + 8);
    uint32_t mhod_cnt = rd32(b + master_off + 0x0c);
    uint32_t mhip_cnt = rd32(b + master_off + 0x10);
    size_t master_end = master_off + pt;

    struct buf nb = { 0 };
    put(&nb, b + master_off, ph);

    uint32_t kept_mhods = 0;
    size_t ho = master_off + ph;
    for (uint32_t hi = 0; hi < mhod_cnt; hi++) {
        if (ho + 0x18 > master_end || memcmp(b + ho, "mhod", 4) != 0) { free(nb.p); return -1; }
        uint32_t hh = rd32(b + ho + 4), ht = rd32(b + ho + 8);
        if (hh < 0x18 || ht < hh || ht > master_end - ho) { free(nb.p); return -1; }
        uint32_t kind = rd32(b + ho + 0x0c);
        if (kind == 52 || kind == 53) {
            /* Drop precomputed sort index / jump table; entry count is now stale. */
            ho += ht;
            continue;
        }
        put(&nb, b + ho, ht);
        kept_mhods++;
        ho += ht;
    }

    uint32_t max_gid = 0x1000u;
    size_t io = ho;
    for (uint32_t ii = 0; ii < mhip_cnt; ii++) {
        if (io + 0x24 > master_end || memcmp(b + io, "mhip", 4) != 0) { free(nb.p); return -1; }
        uint32_t ih = rd32(b + io + 4), it = rd32(b + io + 8);
        if (ih < 0x24 || it < ih || it > master_end - io) { free(nb.p); return -1; }
        uint32_t gid = rd32(b + io + 0x14);
        if (gid > max_gid) max_gid = gid;
        put(&nb, b + io, it);
        io += it;
    }

    if (io != master_end) {
        free(nb.p);
        return -1;
    }

    for (int k = 0; k < n_add; k++) {
        size_t it_at = rec_start(&nb, "mhip", 0x4c);
        u32(&nb, 1); u16(&nb, 0); u16(&nb, 0);
        u32(&nb, max_gid + 1u + (uint32_t)k);
        u32(&nb, new_ids[k]);
        u32(&nb, mac);
        u32(&nb, 0);
        rec_header_end(&nb, it_at, 0x4c);
        mhod_position(&nb, mhip_cnt + (uint32_t)k + 1u);
        rec_end(&nb, it_at);
    }

    if (nb.n > UINT32_MAX) { free(nb.p); return -1; }
    int64_t delta = (int64_t)nb.n - (int64_t)pt;
    int64_t new_sd = (int64_t)sd_tot + delta;
    int64_t new_db = (int64_t)rd32(b + 8) + delta;
    if (new_sd < 0 || new_sd > UINT32_MAX || new_db < 0 || new_db > UINT32_MAX) {
        free(nb.p);
        return -1;
    }

    set32(&nb, 8, (uint32_t)nb.n);
    set32(&nb, 0x0c, kept_mhods);
    set32(&nb, 0x10, mhip_cnt + (uint32_t)n_add);

    if (buf_splice(pb, pn, master_off, pt, nb.p, nb.n) != 0) {
        free(nb.p);
        return -1;
    }
    free(nb.p);
    wr32(*pb + sd_off + 8, (uint32_t)new_sd);
    wr32(*pb + 8, (uint32_t)new_db);
    return 1;
}

/* True when t lives under disk and outside iPod_Control/ (so computer-managed
 * files in iPod_Control/Music/ and non-disk virtual paths are never merged). */
static int track_is_player_local(const struct track *t, const char *disk, size_t dlen)
{
    if (dlen == 0 || strncmp(t->path, disk, dlen) != 0 || t->path[dlen] != '/')
        return 0;
    const char *rel = t->path + dlen + 1;
    if (strncasecmp(rel, "iPod_Control/", 13) == 0)
        return 0;
    return 1;
}

/* A song that was fetched again has another size than its record tells: renew
 * what the record says about the file and let it ask for its cover again. Its
 * play count, rating and playlists stay. Only the tracks of the last walk are
 * looked at, the player's own. Returns how many records changed. */
static int renew_records(const char *disk, uint8_t *db, size_t n)
{
    static struct track key;
    char loc[1024];
    size_t sd;
    uint32_t head, len;
    int renewed = 0;
    if (!find_mhsd(db, n, 1, &sd, &head, &len)) return 0;
    size_t end = sd + len, o = sd + head;
    uint32_t count = rd32(db + o + 8);
    for (o += rd32(db + o + 4); count-- && o + 0x40 <= end; o += rd32(db + o + 8)) {
        uint8_t *t = db + o;
        uint32_t th = rd32(t + 4), tl = rd32(t + 8);
        if (tl < th || tl > end - o || th < 0x40) break;
        if (!rd32(t + 0x24) || !mhit_text(t, tl, 2, loc, sizeof loc)) continue;
        snprintf(key.path, sizeof key.path, "%s%s", disk, loc);
        for (char *c = key.path + strlen(disk); *c; c++) if (*c == ':') *c = '/';
        const struct track *song = bsearch(&key, tracks, (size_t)n_tracks, sizeof *tracks, by_path);
        if (!song || song->size == rd32(t + 0x24)) continue;
        wr32(t + 0x24, song->size);
        wr32(t + 0x28, song->ms);
        wr32(t + 0x38, song->kbps);
        wr32(t + 0x3c, song->rate << 16);
        if (th >= 0x130) wr32(t + 0x12c, song->size);
        if (th >= 0x164 && song->cover) { t[0xa4] = 2; wr32(t + 0x160, 0); }
        renewed++;
    }
    return renewed;
}

/* Count the locations in `active` that the valid iTunesDB at dbpath does not
 * list (paths relative to the disk: "Music/YTMusic/Song.m4a"). Returns 0 when
 * every one is listed or there is nothing to check, -1 when the database
 * cannot be read. */
static int db_unlisted(const char *dbpath, const struct loc_list *active)
{
    if (active->n == 0) return 0;
    size_t n = 0;
    uint8_t *db = itunesdb_load(dbpath, &n);
    struct loc_list locs = { 0 };
    uint32_t count, tid;
    uint64_t dbid;
    size_t end;
    int ok = db && itunesdb_valid(db, n) &&
             scan_mhlt(db, n, &locs, &count, &tid, &dbid, &end) == 1;
    int missing = 0;
    for (size_t i = 0; ok && i < active->n; i++) {
        char colon[1100];
        size_t o = 1;
        colon[0] = ':';
        for (const char *p = active->items[i]; *p && o + 1 < sizeof colon; p++)
            colon[o++] = (*p == '/') ? ':' : *p;
        colon[o] = 0;
        if (!loc_list_has(&locs, colon)) missing++;
    }
    loc_list_free(&locs);
    free(db);
    return ok ? missing : -1;
}

/* Merge player-downloaded tracks (outside iPod_Control/) into a valid native
 * iTunesDB and re-sign with hash58. Returns 1 if tracks were merged, 0 if the
 * DB was left untouched with no player song waiting, -1 on fatal write/memory
 * error or when player-local songs exist and the database cannot take them. */
static int merge_native_db(const char *disk, const char *guid_hex,
                           int first_root, int argc, char **argv, const char *views)
{
    char dbpath[1200];
    snprintf(dbpath, sizeof dbpath, "%s/iPod_Control/iTunes/iTunesDB", disk);
    size_t db_n = 0;
    uint8_t *db = itunesdb_load(dbpath, &db_n);
    int valid = db && itunesdb_valid(db, db_n);
    if (!valid) {
        free(db);
        db = NULL;
    }

    size_t dlen = strlen(disk);
    while (dlen > 1 && disk[dlen - 1] == '/') dlen--;

    tracks = calloc(MAX_TRACKS, sizeof(*tracks));
    if (!tracks) {
        free(db);
        perror("podium-library: memory");
        return -1;
    }
    n_tracks = 0;
    for (int i = first_root; i < argc; i++) {
        /* Skip iPod_Control/ roots outright; Finder owns those files. */
        if (dlen > 0 && strncmp(argv[i], disk, dlen) == 0 && argv[i][dlen] == '/') {
            const char *rel = argv[i] + dlen + 1;
            if (strcasecmp(rel, "iPod_Control") == 0 ||
                strncasecmp(rel, "iPod_Control/", 13) == 0)
                continue;
        }
        const char *base = strrchr(argv[i], '/');
        uint32_t media = (base && !strcasecmp(base + 1, "Audiobooks")) ? MEDIA_AUDIOBOOK : MEDIA_MUSIC;
        walk(argv[i], media, 0);
    }
#ifdef VPOD_STORE_H
    if (store_loc[0]) {
        if (store_shared) (void)store_scan(store_loc, shared_add, NULL);
        /* The list tells the next run which records came from outside. */
        struct buf list = { 0 };
        for (int i = 0; i < n_tracks; i++) {
            char line[2 * STORE_PATH + 2];
            int len = snprintf(line, sizeof line, "%s\t%s\n", tracks[i].path + dlen + 1, TRACK_FILE(&tracks[i]));
            put(&list, line, (size_t)len);
        }
        if (db && replace_file(store_list, list.p ? (void *)list.p : "", list.n)) unfinished = 1;
        free(list.p);
    }
#endif

    /* Player-local songs are waiting but the database cannot take them:
     * leave it alone, say so, and let the caller retry. Nothing is stamped
     * as done, so a later pass cannot take them for an owner deletion. */
    if (!db) {
        int waiting = n_tracks;
        free(tracks);
        tracks = NULL;
        if (waiting) {
            fprintf(stderr, "podium-library: native iTunesDB is not valid; %d player song(s) wait for a good one\n", waiting);
            return -1;
        }
        return 0;
    }

    struct loc_list locs = { 0 };
    uint32_t mhlt_count = 0, max_tid = 0;
    uint64_t max_dbid = 0;
    size_t mhlt_ins = 0;
    int sr = scan_mhlt(db, db_n, &locs, &mhlt_count, &max_tid, &max_dbid, &mhlt_ins);
    if (sr <= 0) {
        int waiting = n_tracks;
        loc_list_free(&locs);
        free(db);
        free(tracks);
        tracks = NULL;
        if (waiting)
            fprintf(stderr, "podium-library: cannot merge into this native iTunesDB layout; %d player song(s) wait\n", waiting);
        return sr < 0 || waiting ? -1 : 0;
    }

    qsort(tracks, (size_t)n_tracks, sizeof(*tracks), by_path);

    int *add_idx = malloc((size_t)n_tracks * sizeof(*add_idx));
    uint32_t *new_ids = malloc((size_t)n_tracks * sizeof(*new_ids));
    if (!add_idx || !new_ids) {
        free(add_idx);
        free(new_ids);
        loc_list_free(&locs);
        free(db);
        free(tracks);
        tracks = NULL;
        perror("podium-library: memory");
        return -1;
    }

    int n_add = 0;
    char colon[1024], slash[1024];
    for (int i = 0; i < n_tracks; i++) {
        if (!track_is_player_local(&tracks[i], disk, dlen)) continue;
        track_location(i, &tracks[i], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        if (loc_list_has(&locs, colon)) continue;
        if (loc_list_add(&locs, colon) != 0) {
            free(add_idx); free(new_ids); loc_list_free(&locs); free(db); free(tracks); tracks = NULL;
            return -1;
        }
        add_idx[n_add++] = i;
    }
    loc_list_free(&locs);

    uint8_t guid[8];
    /* A native database is signed for the drive's own SysInfo GUID; a host's
     * --guid can be a fresh identity that does not match this drive yet. */
    int have_guid = read_device_guid(disk, guid) || (guid_hex && guid_from_text(guid_hex, guid));
    if (!have_guid) {
        if (n_add) fprintf(stderr, "podium-library: no GUID; cannot re-sign merged native iTunesDB\n");
        unfinished = 1;
        free(add_idx);
        free(new_ids);
        free(db);
        free(tracks);
        tracks = NULL;
        return 0;
    }

    if ((uint64_t)mhlt_count + (uint64_t)n_add > UINT32_MAX ||
        (uint64_t)max_tid + (uint64_t)n_add > UINT32_MAX) {
        free(add_idx); free(new_ids); free(db); free(tracks); tracks = NULL;
        return -1;
    }

    uint32_t mac = (uint32_t)time(NULL) + MAC_EPOCH;
    struct buf new_mhits = { 0 };
    for (int k = 0; k < n_add; k++) {
        int ti = add_idx[k];
        uint32_t tid = max_tid + 1u + (uint32_t)k;
        uint64_t dbid = max_dbid + 1u + (uint64_t)k;
        new_ids[k] = tid;
        track_location(ti, &tracks[ti], disk, dlen, colon, sizeof(colon), slash, sizeof(slash));
        mhit(&new_mhits, tid, dbid, &tracks[ti], colon, mac);
    }

    size_t sd1_off;
    uint32_t sd1_hdr, sd1_tot;
    if (!find_mhsd(db, db_n, 1, &sd1_off, &sd1_hdr, &sd1_tot)) {
        free(new_mhits.p); free(add_idx); free(new_ids); free(db); free(tracks); tracks = NULL;
        return -1;
    }
    int64_t new_sd1 = (int64_t)sd1_tot + (int64_t)new_mhits.n;
    int64_t new_db = (int64_t)rd32(db + 8) + (int64_t)new_mhits.n;
    if (new_sd1 > UINT32_MAX || new_db > UINT32_MAX ||
        buf_splice(&db, &db_n, mhlt_ins, 0, new_mhits.p, new_mhits.n) != 0) {
        free(new_mhits.p); free(add_idx); free(new_ids); free(db); free(tracks); tracks = NULL;
        return -1;
    }
    free(new_mhits.p);
    wr32(db + sd1_off + sd1_hdr + 8, mhlt_count + (uint32_t)n_add);
    wr32(db + sd1_off + 8, (uint32_t)new_sd1);
    wr32(db + 8, (uint32_t)new_db);

    int r2 = n_add ? merge_master_playlist(&db, &db_n, 2, new_ids, n_add, mac) : 0;
    int r3 = n_add ? merge_master_playlist(&db, &db_n, 3, new_ids, n_add, mac) : 0;
    free(add_idx);
    free(new_ids);
    int renewed = r2 < 0 || r3 < 0 ? 0 : renew_records(disk, db, db_n);
    int covers = r2 < 0 || r3 < 0 ? 0 : artwork_apply(disk, db, db_n, 0);
    int lists = r2 < 0 || r3 < 0 ? 0 : playlists_apply(disk, &db, &db_n);
    if (!n_add && !renewed && !covers && !lists) {                /* nothing changed: leave the file alone */
        if (views) {
            int made = write_views(views);
            if (made < 0) fprintf(stderr, "podium-library: cannot write the view at %s\n", views);
        }
        free(db);
        free(tracks);
        tracks = NULL;
        return 0;
    }
    if (r2 < 0 || r3 < 0 || !itunesdb_valid(db, db_n) || !hash58_sign(db, db_n, guid)) {
        fprintf(stderr, "podium-library: failed to merge into native iTunesDB\n");
        free(db);
        free(tracks);
        tracks = NULL;
        return -1;
    }

    playcounts_follow(disk, db, db_n);
    if (replace_file(written(dbpath, sizeof dbpath, disk, "iPod_Control/iTunes/iTunesDB"), db, db_n) != 0) {
        perror("podium-library: iTunesDB");
        free(db);
        free(tracks);
        tracks = NULL;
        return -1;
    }
    free(db);

    if (views) {
        int made = write_views(views);
        if (made < 0)
            fprintf(stderr, "podium-library: cannot write the view at %s\n", views);
    }
    free(tracks);
    tracks = NULL;
    if (n_add) printf("podium-library: merged %d track(s) into native iTunesDB\n", n_add);
    return 1;
}

/* ---- Vault + working-copy survival across repeated computer syncs ---
 *
 * A computer sync (Finder/iTunes) removes BOTH the iTunesDB entry and the file
 * on disk for any song listed in iTunesDB that is absent from the computer's
 * library — even for files stored outside iPod_Control/. To keep
 * player-downloaded songs alive across every sync:
 *
 *   - Originals live in <disk>/.iridium-originals/<relpath>, a dot-prefixed
 *     vault folder that no iTunesDB entry ever points to.
 *   - Only songs the player itself put there get a hidden original: YouTube
 *     Music downloads (Music/YTMusic/) and files dropped into Import, which
 *     iridium-library moves to Music/Imported/. Everything else (a Rockbox
 *     library in /Music, music copied from a computer, Audiobooks, synced
 *     files in iPod_Control/Music) is listed where it stands and never
 *     duplicated into the vault. Copies older builds kept for those paths are
 *     removed on the first pass, without touching their working files.
 *   - Working copies live at <disk>/<relpath>, which iTunesDB references.
 *   - <disk>/.iridium-originals/db.stamp stores the last seen iTunesDB byte
 *     size, SHA-1 digest, and active working-copy relative paths.
 *   - If iTunesDB changed since db.stamp (a computer sync), missing working
 *     copies are restored from the vault (when free space allows) and merged.
 *   - If iTunesDB did NOT change since db.stamp and a previously active
 *     working copy is missing, the owner deleted it on the player: remove its
 *     vault original and prune any DB entry so it stays deleted.
 *   - When free space is insufficient for a working copy, keep the original in
 *     the vault, leave the song out of iTunesDB, and report it on stderr. */

struct vault_stamp {
    int has_stamp;
    uint64_t db_size;
    uint8_t db_sha1[20];
    struct loc_list active;
};

static int db_fingerprint(const char *path, uint64_t *size_out, uint8_t sha1_out[20])
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    sha1_ctx c;
    sha1_init(&c);
    uint8_t buf[8192];
    uint64_t total = 0;
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        sha1_update(&c, buf, n);
        total += n;
    }
    int err = ferror(f);
    fclose(f);
    if (err || total == 0) return 0;
    sha1_final(sha1_out, &c);
    *size_out = total;
    return 1;
}

static int hex_decode(const char *s, uint8_t *out, size_t nbytes)
{
    for (size_t i = 0; i < nbytes; i++) {
        int hi = hex_digit(s[i * 2]), lo = hex_digit(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

static void stamp_load(const char *disk, struct vault_stamp *st)
{
    memset(st, 0, sizeof(*st));
    char path[1200];
    snprintf(path, sizeof path, "%s/" VAULT_DIR "/" VAULT_STAMP, disk);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1200];
    if (fgets(line, sizeof line, f)) {
        char *sp = strchr(line, ' ');
        if (sp) {
            *sp++ = 0;
            uint64_t sz = strtoull(line, NULL, 10);
            sp[strcspn(sp, "\r\n")] = 0;
            if (strlen(sp) == 40 && hex_decode(sp, st->db_sha1, 20)) {
                st->has_stamp = 1;
                st->db_size = sz;
            }
        }
    }
    if (st->has_stamp) {
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0]) (void)loc_list_add(&st->active, line);
        }
    }
    fclose(f);
}

static int stamp_save(const char *disk, const struct loc_list *active)
{
    char dir[1200], path[1300], tmp[1400], dbpath[1200];
    uint64_t sz = 0;
    uint8_t sha1[20] = { 0 };
    snprintf(dbpath, sizeof dbpath, "%s/iPod_Control/iTunes/iTunesDB", disk);
    int have = db_fingerprint(dbpath, &sz, sha1);
    if (!have) sz = 0;

    snprintf(dir, sizeof dir, "%s/" VAULT_DIR, disk);
    if (make_dirs(dir) != 0) return -1;
    snprintf(path, sizeof path, "%s/" VAULT_DIR "/" VAULT_STAMP, disk);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "%llu ", (unsigned long long)sz);
    for (int i = 0; i < 20; i++) fprintf(f, "%02x", sha1[i]);
    fputc('\n', f);
    for (size_t i = 0; i < active->n; i++)
        fprintf(f, "%s\n", active->items[i]);
    if (fclose(f) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int vault_dir_exists(const char *disk)
{
    char dir[1200];
    struct stat st;
    snprintf(dir, sizeof dir, "%s/" VAULT_DIR, disk);
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static int make_parent_dirs(const char *path)
{
    char tmp[1200];
    if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return -1;
    char *slash = strrchr(tmp, '/');
    if (!slash || slash == tmp) return 0;
    *slash = 0;
    return make_dirs(tmp);
}

/* Best-effort cleanup of empty parent directories strictly under vault_root. */
static void prune_empty_parents(const char *path, const char *vault_root)
{
    char tmp[1200];
    size_t vlen = strlen(vault_root);
    if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return;
    for (;;) {
        char *slash = strrchr(tmp, '/');
        if (!slash || (size_t)(slash - tmp) <= vlen) break;
        *slash = 0;
        if (rmdir(tmp) != 0) break;
    }
}

/* Available bytes on disk, optionally capped by PODIUM_LIBRARY_MAX_FREE_BYTES
 * for deterministic low-space testing. */
static uint64_t avail_bytes(const char *disk)
{
    const char *cap = getenv("PODIUM_LIBRARY_MAX_FREE_BYTES");
    uint64_t limit = UINT64_MAX;
    if (cap && cap[0]) limit = strtoull(cap, NULL, 10);
    struct statvfs sv;
    if (statvfs(disk, &sv) != 0) return limit;
    uint64_t fs_free = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
    return fs_free < limit ? fs_free : limit;
}

static int move_to_vault(const char *work, const char *orig)
{
    if (make_parent_dirs(orig) != 0) return -1;
    if (rename(work, orig) == 0) return 0;
    if (errno == EXDEV && copy_file(work, orig) == 0 && unlink(work) == 0) return 0;
    return -1;
}

/* Copy vault original -> working copy only if free space covers file + margin.
 * Returns 1 when copied, 0 when skipped for low space, -1 on I/O error. */
static int materialize_from_vault(const char *disk, const char *rel,
                                  const char *orig, const char *work, uint64_t fsize)
{
    uint64_t avail = avail_bytes(disk);
    if (fsize > UINT64_MAX - VAULT_SPACE_MARGIN || avail < fsize + VAULT_SPACE_MARGIN) {
        fprintf(stderr,
                "podium-library: low space: kept %s in vault (%llu bytes free, need %llu)\n",
                rel, (unsigned long long)avail,
                (unsigned long long)(fsize <= UINT64_MAX - VAULT_SPACE_MARGIN
                                         ? fsize + VAULT_SPACE_MARGIN
                                         : UINT64_MAX));
        unfinished = 1;
        return 0;
    }
    if (make_parent_dirs(work) != 0 || copy_file(orig, work) != 0) {
        fprintf(stderr, "podium-library: could not restore %s from vault; original kept\n", rel);
        unfinished = 1;
        return -1;
    }
    return 1;
}

/* Only what the player itself added to the card gets a hidden original:
 * YouTube Music downloads (Music/YTMusic/) and files dropped into Import
 * (Music/Imported/). Music copied from a computer, iTunes/Finder-synced
 * tracks, Audiobooks and Rockbox libraries in /Music stay in one place. */
static int rel_is_vaulted(const char *rel)
{
    return strncmp(rel, "Music/YTMusic/", 14) == 0 ||
           strncmp(rel, "Music/Imported/", 15) == 0;
}

/* Walk a player-local working tree root, vaulting any new player-added file
 * and recording active working copies (and every vaulted relpath visited in
 * this pass so vault_scan_orig does not retry a file just deferred for low
 * space). */
static void vault_scan_work(const char *disk, size_t dlen, const char *dir, int depth,
                            struct loc_list *active, struct loc_list *seen,
                            const char *vault_root)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d || depth > 8) { if (d) closedir(d); return; }
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "LOST.DIR")) continue;
        char p[1024];
        struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            vault_scan_work(disk, dlen, p, depth + 1, active, seen, vault_root);
            continue;
        }
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 || !supported(e->d_name)) continue;
        if (strncmp(p, disk, dlen) != 0 || p[dlen] != '/') continue;
        const char *rel = p + dlen + 1;
        if (strncasecmp(rel, "iPod_Control/", 13) == 0) continue;
        char orig[1200];
        if (snprintf(orig, sizeof orig, "%s/" VAULT_DIR "/%s", disk, rel) >= (int)sizeof orig)
            continue;
        if (!rel_is_vaulted(rel)) {
            /* A copy an older build kept for a computer-added song is a
             * duplicate now: drop it, the working file here is the song. */
            struct stat ost;
            if (stat(orig, &ost) == 0 && S_ISREG(ost.st_mode) && unlink(orig) == 0)
                prune_empty_parents(orig, vault_root);
            continue;
        }
        if (!loc_list_has(seen, rel))
            (void)loc_list_add(seen, rel);
        /* An owner who opted out keeps the song only once, where it is indexed. */
        if (!keep_yt_originals) continue;
        struct stat ost;
        if (stat(orig, &ost) != 0) {
            if (move_to_vault(p, orig) != 0) {
                fprintf(stderr, "podium-library: could not vault %s\n", rel);
                unfinished = 1;
                continue;
            }
            if (materialize_from_vault(disk, rel, orig, p, (uint64_t)st.st_size) == 1)
                (void)loc_list_add(active, rel);
        } else {
            /* Another size: it was fetched again on the player, perhaps because
             * the first one was damaged. That file is the original now. */
            if (st.st_size != ost.st_size &&
                (avail_bytes(disk) < (uint64_t)st.st_size + VAULT_SPACE_MARGIN || copy_file(p, orig) != 0))
                unfinished = 1;
            if (!loc_list_has(active, rel))
                (void)loc_list_add(active, rel);
        }
    }
    closedir(d);
}

/* Walk the vault directory to restore Finder-removed copies (db_changed) or
 * finalize owner deletions (!db_changed and rel was previously active). */
static void vault_scan_orig(const char *disk, const char *vault_root, const char *dir, int depth,
                            int db_changed, const struct vault_stamp *prev,
                            const struct loc_list *seen,
                            struct loc_list *active, struct loc_list *deleted, int *kept)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d || depth > 8) { if (d) closedir(d); return; }
    size_t vlen = strlen(vault_root);
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || (depth == 0 && !strcmp(e->d_name, VAULT_STAMP))) continue;
        char orig[1200];
        struct stat st;
        if (snprintf(orig, sizeof orig, "%s/%s", dir, e->d_name) >= (int)sizeof orig) continue;
        if (stat(orig, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            vault_scan_orig(disk, vault_root, orig, depth + 1, db_changed, prev, seen, active, deleted, kept);
            continue;
        }
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 || !supported(e->d_name)) continue;
        if (strncmp(orig, vault_root, vlen) != 0 || orig[vlen] != '/') continue;
        const char *rel = orig + vlen + 1;
        if (!rel_is_vaulted(rel)) {
            /* A duplicate an older build kept for a computer-added song. Drop
             * the hidden copy. If its working file is also gone while iTunesDB
             * is unchanged, the owner deleted it on the player: prune the
             * record so it does not stay as a dead entry. */
            char work[1200];
            struct stat wst;
            int gone = 1;
            if (snprintf(work, sizeof work, "%s/%s", disk, rel) < (int)sizeof work)
                gone = stat(work, &wst) != 0;
            if (unlink(orig) == 0) {
                prune_empty_parents(orig, vault_root);
                if (gone && !db_changed && loc_list_has(&prev->active, rel) &&
                    !loc_list_has(deleted, rel))
                    (void)loc_list_add(deleted, rel);
            } else {
                (*kept)++;
            }
            continue;
        }
        if (!keep_yt_originals) {
            if (unlink(orig) == 0) prune_empty_parents(orig, vault_root);
            continue;
        }
        if (loc_list_has(seen, rel)) {
            (*kept)++;
            continue;
        }
        char work[1200];
        if (snprintf(work, sizeof work, "%s/%s", disk, rel) >= (int)sizeof work) {
            (*kept)++;
            continue;
        }
        struct stat wst;
        if (stat(work, &wst) == 0) {
            if (!loc_list_has(active, rel)) (void)loc_list_add(active, rel);
            (*kept)++;
            continue;
        }
        if (!db_changed && loc_list_has(&prev->active, rel)) {
            /* iTunesDB is unchanged since db.stamp, so the owner removed this
             * working copy on the player: delete the vault original too. */
            if (unlink(orig) == 0) {
                prune_empty_parents(orig, vault_root);
                (void)loc_list_add(deleted, rel);
            } else {
                (*kept)++;
            }
        } else {
            /* Computer sync changed iTunesDB (or file was previously held back
             * for low space): restore the working copy if space allows. */
            if (materialize_from_vault(disk, rel, orig, work, (uint64_t)st.st_size) == 1) {
                if (!loc_list_has(active, rel)) (void)loc_list_add(active, rel);
            }
            (*kept)++;
        }
    }
    closedir(d);
}

static void sync_vault(const char *disk, int first_root, int argc, char **argv,
                       struct vault_stamp *prev, struct loc_list *active, struct loc_list *deleted)
{
    size_t dlen = strlen(disk);
    while (dlen > 1 && disk[dlen - 1] == '/') dlen--;

    char dbpath[1200], vault_root[1200];
    snprintf(dbpath, sizeof dbpath, "%s/iPod_Control/iTunes/iTunesDB", disk);
    snprintf(vault_root, sizeof vault_root, "%s/" VAULT_DIR, disk);

    uint64_t cur_size = 0;
    uint8_t cur_sha1[20];
    int have_db = db_fingerprint(dbpath, &cur_size, cur_sha1);
    stamp_load(disk, prev);
    int db_changed = !prev->has_stamp || !have_db ||
                     prev->db_size != cur_size ||
                     memcmp(prev->db_sha1, cur_sha1, 20) != 0;

    struct loc_list seen = { 0 };
    for (int i = first_root; i < argc; i++) {
#ifdef VPOD_STORE_H
        if (store_loc[0] && !strcmp(argv[i], disk)) {
            vault_scan_work(disk, dlen, argv[i], 0, active, &seen, vault_root);
            continue;
        }
#endif
        if (dlen == 0 || strncmp(argv[i], disk, dlen) != 0 || argv[i][dlen] != '/')
            continue;
        const char *rel = argv[i] + dlen + 1;
        if (strcasecmp(rel, "iPod_Control") == 0 ||
            strncasecmp(rel, "iPod_Control/", 13) == 0)
            continue;
        vault_scan_work(disk, dlen, argv[i], 0, active, &seen, vault_root);
    }
    int kept = 0;
    if (vault_dir_exists(disk))
        vault_scan_orig(disk, vault_root, vault_root, 0, db_changed, prev, &seen, active, deleted, &kept);
    loc_list_free(&seen);

    /* Nothing left to keep: take the hidden folder and its stamp away, so a
     * card with only computer-managed music has no .iridium-originals at all. */
    if (kept == 0 && active->n == 0 && vault_dir_exists(disk)) {
        char stamp[1300];
        snprintf(stamp, sizeof stamp, "%s/" VAULT_STAMP, vault_root);
        unlink(stamp);
        rmdir(vault_root);
    }
}

/* Remove any track whose location matches one of the colon paths in del_locs
 * from a validated native iTunesDB (mhsd 1, plus referencing mhips in mhsd 2
 * and 3), re-validate, and re-sign with hash58. Returns 1 when pruned, 0 when
 * untouched, -1 on error. */
static int tid_in_list(uint32_t tid, const uint32_t *list, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (list[i] == tid) return 1;
    return 0;
}

static int prune_mhlp(uint8_t **pb, size_t *pn, uint32_t ds_type,
                      const uint32_t *rm_tids, size_t n_rm)
{
    size_t sd_off;
    uint32_t sd_hdr, sd_tot;
    if (!find_mhsd(*pb, *pn, ds_type, &sd_off, &sd_hdr, &sd_tot)) return 0;
    size_t sd_end = sd_off + sd_tot;
    size_t mhlp = sd_off + sd_hdr;
    if (mhlp + 0x0c > sd_end || memcmp(*pb + mhlp, "mhlp", 4) != 0) return 0;
    uint32_t mhlp_hdr = rd32(*pb + mhlp + 4);
    uint32_t pl_count = rd32(*pb + mhlp + 8);
    if (mhlp_hdr < 0x5c || mhlp_hdr > sd_end - mhlp) return 0;

    int touched = 0;
    size_t po = mhlp + mhlp_hdr;
    for (uint32_t pi = 0; pi < pl_count; pi++) {
        uint8_t *b = *pb;
        if (po + 0x18 > sd_end || memcmp(b + po, "mhyp", 4) != 0) return -1;
        uint32_t ph = rd32(b + po + 4), pt = rd32(b + po + 8);
        uint32_t mhod_cnt = rd32(b + po + 0x0c), mhip_cnt = rd32(b + po + 0x10);
        if (ph < 0x6c || pt < ph || pt > sd_end - po) return -1;
        size_t pl_end = po + pt;
        size_t ho = po + ph;
        for (uint32_t hi = 0; hi < mhod_cnt; hi++) {
            if (ho + 0x18 > pl_end || memcmp(b + ho, "mhod", 4) != 0) return -1;
            uint32_t hh = rd32(b + ho + 4), ht = rd32(b + ho + 8);
            if (hh < 0x18 || ht < hh || ht > pl_end - ho) return -1;
            ho += ht;
        }
        size_t mhips_start = ho, io = ho;
        int has_rm = 0;
        for (uint32_t ii = 0; ii < mhip_cnt; ii++) {
            if (io + 0x24 > pl_end || memcmp(b + io, "mhip", 4) != 0) return -1;
            uint32_t ih = rd32(b + io + 4), it = rd32(b + io + 8);
            if (ih < 0x24 || it < ih || it > pl_end - io) return -1;
            if (tid_in_list(rd32(b + io + 0x18), rm_tids, n_rm)) has_rm = 1;
            io += it;
        }
        if (!has_rm) { po = pl_end; continue; }
        if (io != pl_end) return -1;

        struct buf nb = { 0 };
        put(&nb, b + po, ph);
        uint32_t kept_mhods = 0, kept_mhips = 0;
        ho = po + ph;
        for (uint32_t hi = 0; hi < mhod_cnt; hi++) {
            uint32_t ht = rd32(b + ho + 8);
            uint32_t kind = rd32(b + ho + 0x0c);
            if (kind == 52 || kind == 53) { ho += ht; continue; }
            put(&nb, b + ho, ht);
            kept_mhods++;
            ho += ht;
        }
        io = mhips_start;
        for (uint32_t ii = 0; ii < mhip_cnt; ii++) {
            uint32_t it = rd32(b + io + 8);
            if (!tid_in_list(rd32(b + io + 0x18), rm_tids, n_rm)) {
                put(&nb, b + io, it);
                kept_mhips++;
            }
            io += it;
        }
        set32(&nb, 8, (uint32_t)nb.n);
        set32(&nb, 0x0c, kept_mhods);
        set32(&nb, 0x10, kept_mhips);
        int64_t delta = (int64_t)nb.n - (int64_t)pt;
        if (buf_splice(pb, pn, po, pt, nb.p, nb.n) != 0) { free(nb.p); return -1; }
        size_t new_pl_len = nb.n;
        free(nb.p);
        sd_tot = (uint32_t)((int64_t)sd_tot + delta);
        sd_end = sd_off + sd_tot;
        wr32(*pb + sd_off + 8, sd_tot);
        wr32(*pb + 8, (uint32_t)((int64_t)rd32(*pb + 8) + delta));
        po += new_pl_len;
        touched = 1;
    }
    return touched;
}

static int prune_native_db(const char *disk, const char *guid_hex, const struct loc_list *deleted)
{
    if (deleted->n == 0) return 0;
    char dbpath[1200];
    snprintf(dbpath, sizeof dbpath, "%s/iPod_Control/iTunes/iTunesDB", disk);
    size_t db_n = 0;
    uint8_t *db = itunesdb_load(dbpath, &db_n);
    if (!db || !itunesdb_valid(db, db_n)) { free(db); return 0; }

    uint8_t guid[8];
    int have_guid = read_device_guid(disk, guid) || (guid_hex && guid_from_text(guid_hex, guid));
    if (!have_guid) { free(db); return 0; }

    struct loc_list del_colons = { 0 };
    for (size_t i = 0; i < deleted->n; i++) {
        char colon[1024];
        colon[0] = ':';
        size_t o = 1;
        for (const char *p = deleted->items[i]; *p && o + 1 < sizeof colon; p++)
            colon[o++] = (*p == '/') ? ':' : *p;
        colon[o] = 0;
        if (loc_list_add(&del_colons, colon) != 0) { loc_list_free(&del_colons); free(db); return -1; }
    }

    size_t sd1_off;
    uint32_t sd1_hdr, sd1_tot;
    if (!find_mhsd(db, db_n, 1, &sd1_off, &sd1_hdr, &sd1_tot)) {
        loc_list_free(&del_colons); free(db); return 0;
    }
    size_t sd1_end = sd1_off + sd1_tot;
    size_t mhlt = sd1_off + sd1_hdr;
    if (mhlt + 0x0c > sd1_end || memcmp(db + mhlt, "mhlt", 4) != 0) {
        loc_list_free(&del_colons); free(db); return 0;
    }
    uint32_t mhlt_hdr = rd32(db + mhlt + 4), count = rd32(db + mhlt + 8);
    if (mhlt_hdr < 0x5c || mhlt_hdr > sd1_end - mhlt) {
        loc_list_free(&del_colons); free(db); return 0;
    }

    struct buf kept = { 0 };
    uint32_t *rm_tids = malloc((count ? count : 1) * sizeof(*rm_tids));
    if (!rm_tids) { loc_list_free(&del_colons); free(db); return -1; }
    size_t n_rm = 0;
    uint32_t n_kept = 0;
    size_t mo = mhlt + mhlt_hdr, items_start = mo;
    for (uint32_t ti = 0; ti < count; ti++) {
        if (mo + 0x14 > sd1_end || memcmp(db + mo, "mhit", 4) != 0) {
            free(rm_tids); free(kept.p); loc_list_free(&del_colons); free(db); return -1;
        }
        uint32_t mh = rd32(db + mo + 4), mt = rd32(db + mo + 8), n_mhod = rd32(db + mo + 0x0c);
        if (mh < 0x14 || mt < mh || mt > sd1_end - mo) {
            free(rm_tids); free(kept.p); loc_list_free(&del_colons); free(db); return -1;
        }
        int drop_it = 0;
        size_t ho = mo + mh, mhit_end = mo + mt;
        for (uint32_t hi = 0; hi < n_mhod && ho + 0x18 <= mhit_end; hi++) {
            uint32_t hh = rd32(db + ho + 4), ht = rd32(db + ho + 8);
            if (hh < 0x18 || ht < hh || ht > mhit_end - ho) break;
            if (rd32(db + ho + 0x0c) == 2 && ht >= 0x28) {
                uint32_t enc = rd32(db + ho + 0x20), bytes = rd32(db + ho + 0x1c);
                if (bytes <= ht - 0x28) {
                    char loc[1024];
                    loc[0] = 0;
                    if (enc == 2) {
                        size_t cpy = bytes < sizeof(loc) - 1 ? bytes : sizeof(loc) - 1;
                        memcpy(loc, db + ho + 0x28, cpy);
                        loc[cpy] = 0;
                    } else if ((bytes % 2) == 0) {
                        utf16le_to_utf8(db + ho + 0x28, bytes, loc, sizeof(loc));
                    }
                    if (loc[0] && loc_list_has(&del_colons, loc)) drop_it = 1;
                }
            }
            ho += ht;
        }
        if (drop_it) rm_tids[n_rm++] = rd32(db + mo + 0x10);
        else { put(&kept, db + mo, mt); n_kept++; }
        mo = mhit_end;
    }
    loc_list_free(&del_colons);

    if (n_rm == 0) {
        free(rm_tids); free(kept.p); free(db); return 0;
    }

    size_t old_len = mo - items_start;
    int64_t delta = (int64_t)kept.n - (int64_t)old_len;
    if (buf_splice(&db, &db_n, items_start, old_len, kept.p, kept.n) != 0) {
        free(rm_tids); free(kept.p); free(db); return -1;
    }
    free(kept.p);
    wr32(db + mhlt + 8, n_kept);
    wr32(db + sd1_off + 8, (uint32_t)((int64_t)sd1_tot + delta));
    wr32(db + 8, (uint32_t)((int64_t)rd32(db + 8) + delta));

    int r2 = prune_mhlp(&db, &db_n, 2, rm_tids, n_rm);
    int r3 = prune_mhlp(&db, &db_n, 3, rm_tids, n_rm);
    free(rm_tids);
    if (r2 < 0 || r3 < 0 || !itunesdb_valid(db, db_n) || !hash58_sign(db, db_n, guid)) {
        free(db); return -1;
    }
    playcounts_follow(disk, db, db_n);
    if (replace_file(dbpath, db, db_n) != 0) {
        perror("podium-library: iTunesDB");
        free(db);
        return -1;
    }
    free(db);
    printf("podium-library: removed %zu deleted track(s) from native iTunesDB\n", n_rm);
    return 1;
}

/* The files a library is made from: its folders and the playlists. A synced
 * library's own files are left out; its database tells when they change. */
static uint64_t library_files(const char *disk, int native, int first_root, int argc, char **argv)
{
    char p[1100];
    sig_hash = 1469598103934665603ull;
    sig_mix("lower-case endings", 18);              /* what this version writes: a new one looks again */
    sig_mix("yt originals", (uint64_t)keep_yt_originals);
    for (int i = first_root; i < argc; i++)
        if (!native || !strstr(argv[i], "/iPod_Control")) sig_walk(argv[i], 0);
    snprintf(p, sizeof(p), "%s/Playlists", disk);
    sig_walk(p, 0);
#ifdef VPOD_STORE_H
    if (store_loc[0] && store_shared) (void)store_scan(store_loc, shared_sig, NULL);
#endif
    return sig_hash;
}

/* Those files and the database as it stands now, as text. */
static void library_state(const char *disk, uint64_t files, char out[32])
{
    char p[1100];
    struct stat st;
    snprintf(p, sizeof(p), "%s/iPod_Control/iTunes/iTunesDB", disk);
    sig_hash = files;
    if (stat(p, &st) == 0) {
        sig_mix(&st.st_size, sizeof(st.st_size));
        sig_mix(&st.st_mtime, sizeof(st.st_mtime));
    }
    snprintf(out, 32, "%016llx", (unsigned long long)sig_hash);
}

/* Remember the state a complete run left, unless something still waits. */
static void library_done(const char *sigpath, const char *disk, uint64_t files)
{
    char now[32];
    FILE *s;
    if (unfinished) { (void)unlink(sigpath); return; }
    library_state(disk, files, now);
    if ((s = fopen(sigpath, "w"))) { fprintf(s, "%s\n", now); fclose(s); }
}

/* In the player's own library the songs stand by path. One that is there
 * already keeps its place and what is new comes after it: a running iPod knows
 * its play counts, its On-The-Go lists and the song it plays by place. */
static int by_place(const void *a, const void *b)
{
    const struct track *x = a, *y = b;
    return x->place != y->place ? (x->place < y->place ? -1 : 1) : by_path(a, b);
}

static void keep_places(const char *disk)
{
    char path[1200], colon[1024], slash[1024];
    struct loc_list was = { 0 };
    size_t n = 0, dlen = strlen(disk);
    while (dlen > 1 && disk[dlen - 1] == '/') dlen--;
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", disk);
    uint8_t *old = itunesdb_load(path, &n);
    struct place *places = old && itunesdb_valid(old, n) ? places_of(old, n, &was) : NULL;
    for (int i = 0; places && i < n_tracks; i++) {
        track_location(i, &tracks[i], disk, dlen, colon, sizeof colon, slash, sizeof slash);
        struct place key = { colon, 0 }, *at = bsearch(&key, places, was.n, sizeof key, by_song);
        tracks[i].place = at ? at->at : UINT32_MAX;
    }
    if (places) qsort(tracks, (size_t)n_tracks, sizeof *tracks, by_place);
    free(places); free(old); loc_list_free(&was);
}

/* The files of a --beside run as one, which the iPod can read in pieces: 4096
 * bytes of text with a line "PATH<tab>OFFSET<tab>BYTES" for each file, in the
 * order in which it has to write them, then the files. Says "ok" and the file's
 * name, or only "ok" when there is nothing to write. Returns the exit status. */
static int pack(void)
{
    char path[1200], part[1200], head[4096] = "", block[65536];
    size_t used = 0, got;
    unsigned long at = sizeof head;
    FILE *out, *in;

    if (!n_made) { printf("ok\n"); return 0; }
    /* The iPod puts them in place in this order, and finish_beside() counts on it:
     * what the iPod counted goes after the library it belongs to. */
    for (int i = 0; i < n_made - 1; i++)
        if (!strcmp(made[i], PLAY_COUNTS)) {
            memmove(made[i], made[i + 1], (size_t)(n_made - 1 - i) * sizeof made[0]);
            strcpy(made[n_made - 1], PLAY_COUNTS);
        }
    snprintf(path, sizeof path, "%s/library", beside);
    int ok = (out = fopen(path, "wb")) && fwrite(head, 1, sizeof head, out) == sizeof head;
    for (int i = 0; ok && i < n_made; i++) {
        unsigned long bytes = 0;
        snprintf(part, sizeof part, "%s/%s", beside, strrchr(made[i], '/') + 1);
        if (!(ok = (in = fopen(part, "rb")) != NULL)) break;
        for (; ok && (got = fread(block, 1, sizeof block, in)) > 0; bytes += got) ok = fwrite(block, 1, got, out) == got;
        ok = ok && !ferror(in);
        fclose(in);
        unlink(part);
        used += (size_t)snprintf(head + used, sizeof head - used, "/%s\t%lu\t%lu\n", made[i], at, bytes);
        at += bytes;
    }
    ok = ok && fseek(out, 0, SEEK_SET) == 0 && fwrite(head, 1, sizeof head, out) == sizeof head;
    if (out && fclose(out) != 0) ok = 0;
    if (!ok) { perror("podium-library: the new library"); return 1; }
    printf("ok\t%s\n", path);
    return 0;
}

/* 1 when the database at `path` is all there: its head tells how long it is. */
static int whole_db(const char *path)
{
    uint8_t head[12];
    struct stat st;
    FILE *f = fopen(path, "rb");
    int whole = f && fread(head, 1, sizeof head, f) == sizeof head && fstat(fileno(f), &st) == 0 &&
                rd32(head + 8) == st.st_size;
    if (f) fclose(f);
    return whole;
}

/* An iPod puts the files of --beside in place itself: it writes each one as NAME.new,
 * and when all are whole it takes them in turn, removes the old file and gives the new
 * one its name. If it lost its power on the way, finish what it began. A computer may
 * have written a library of its own since, so only a missing file is replaced. */
static void finish_beside(const char *disk)
{
    static const char *const names[] = {
        "iPod_Control/Artwork/ArtworkDB", "iPod_Control/iTunes/iTunesDB", PLAY_COUNTS
    };
    char to[1200], from[1210];
    int go_on = 0;

    for (int i = 0; i < 3; i++) {
        snprintf(to, sizeof to, "%s/%s", disk, names[i]);
        snprintf(from, sizeof from, "%s.new", to);
        /* The play counts go with their library: it is moved now, or it was before. */
        if (i < 2) go_on = access(from, F_OK) != 0 || (access(to, F_OK) != 0 && whole_db(from));
        if (go_on) rename(from, to);        /* nothing happens when there is none */
        else unlink(from);
    }
}

/* Entry point: see the file comment for arguments and options. */
static void on_term(int sig) { (void)sig; hurry = 1; }

#ifdef VPOD_STORE_H
/* Add to `gone` each track of the last list whose file is no longer there,
 * outside the store or in the drive. */
static void shared_gone(struct loc_list *gone)
{
    char line[2 * STORE_PATH + 2], at[STORE_PATH];
    FILE *f = fopen(store_list, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        tab[strcspn(tab, "\n")] = 0;
        if (access(tab + 1, F_OK) && !store_join(at, sizeof at, store_disk, line) && access(at, F_OK))
            (void)loc_list_add(gone, line);
    }
    fclose(f);
}
#endif

int main(int argc, char **argv)
{
    signal(SIGTERM, on_term);
#ifdef VPOD_STORE_H
    store_loc[0] = 0;
    store_shared = 0;
    if (argc == 3 && !strcmp(argv[1], "--store")) {
        char drive[STORE_PATH];
        if (store_claim(argv[2], drive, sizeof drive)) {
            fprintf(stderr, "podium-library: cannot keep vPod's files in %s: %s\n", argv[2],
                    errno == EEXIST ? STORE_DIR " is there and is not vPod's" : strerror(errno));
            return 1;
        }
        if (!store_same_path(argv[2], drive) && store_adopt_native(argv[2], drive) < 0)
            fprintf(stderr, "podium-library: could not adopt the iTunes library at %s\n", argv[2]);
        printf("%s\n", drive);
        return 0;
    }
#endif
    /* A successful scan can preserve a native DB unchanged or vault a track
     * until space returns. Only acknowledge deliveries actually indexed. */
    if (argc == 4 && !strcmp(argv[1], "--contains")) {
        size_t n = 0, end;
        uint32_t count, tid;
        uint64_t dbid;
        struct loc_list paths = { 0 };
        uint8_t *db = itunesdb_load(argv[2], &n);
        int found = db && itunesdb_valid(db, n) &&
            scan_mhlt(db, n, &paths, &count, &tid, &dbid, &end) == 1 &&
            loc_list_has(&paths, argv[3]);
        loc_list_free(&paths);
        free(db);
        return !found;
    }
    int force = 0, refresh_views = 0, i = 1;
    const char *views = NULL, *drop = NULL, *state = NULL, *name_disk = NULL, *name_set = NULL,
               *name_guid = NULL, *repair_disk = NULL;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--refresh-views")) refresh_views = 1;
        else if (!strcmp(argv[i], "--views") && i + 1 < argc) views = argv[++i];
        else if (!strcmp(argv[i], "--ingest") && i + 1 < argc) drop = argv[++i];
        else if (!strcmp(argv[i], "--beside") && i + 1 < argc) beside = argv[++i];
        else if (!strcmp(argv[i], "--no-yt-originals")) keep_yt_originals = 0;
        /* Accepted by the service's callers. The scan is in place by design,
         * and the manifest's .sig file is the only state needed. */
        else if (!strcmp(argv[i], "--in-place")) continue;
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) state = argv[++i];
        else if (!strcmp(argv[i], "--guid") && i + 1 < argc) name_guid = argv[++i];
        else if (!strcmp(argv[i], "--repair") && i + 1 < argc) repair_disk = argv[++i];
        else if (!strcmp(argv[i], "--name") && i + 1 < argc) {
            name_disk = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') name_set = argv[++i];
        }
        else { fprintf(stderr, "podium-library: unknown option %s\n", argv[i]); return 2; }
    }
    (void)state;
    if (beside) signal(SIGTERM, SIG_DFL);           /* nothing on the drive to finish first */
    if (repair_disk) {
        int r = itunesdb_repair(repair_disk, name_guid);
        if (r > 0) {
            fprintf(stderr, "podium-library: no valid iTunesDB backup\n");
            return 1;
        }
        if (r < 0) {
            fprintf(stderr, "podium-library: cannot repair iTunesDB\n");
            return 1;
        }
        printf("podium-library: iTunesDB ok\n");
        return 0;
    }
    if (name_disk) {
        if (name_set) {
            if (itunesdb_set_name(name_disk, name_set, name_guid) < 0) {
                fprintf(stderr, "podium-library: cannot update iTunesDB\n");
                return 1;
            }
            if (write_name_file(name_disk, name_set) != 0) {
                fprintf(stderr, "podium-library: cannot write the vPod name\n");
                return 1;
            }
            printf("ok\t%s\n", name_set);
            return 0;
        }
        if (load_vpod_name(name_disk)) {
            printf("%s\n", vpod_name);
            return 0;
        }
        return 1;
    }
#ifdef VPOD_STORE_H
    int in_store = argc - i >= 2 ? store_location(argv[i], store_loc, sizeof store_loc) : 0;
    if (in_store < 0) {
        fprintf(stderr, "podium-library: %s is not a store that vPod made\n", argv[i]);
        return 1;
    }
    if (in_store) {
        char store[STORE_PATH];
        /* A running guest's volume is fixed at its start: new media waits. */
        if (beside) { printf("ok\n"); return 0; }
        snprintf(store_disk, sizeof store_disk, "%s", argv[i]);
        for (size_t n = strlen(store_disk); n > 1 && store_disk[n - 1] == '/'; n--) store_disk[n - 1] = 0;
        store_shared = !store_same_path(store_loc, store_disk);
        if (store_join(store, sizeof store, store_loc, STORE_DIR) ||
            store_join(store_list, sizeof store_list, store, STORE_MANIFEST)) return 1;
        if (store_shared && store_adopt_native(store_loc, store_disk) < 0)
            fprintf(stderr, "podium-library: could not adopt the iTunes library at %s\n", store_loc);
        if (views && !inside(views, store)) views = NULL;
        /* Only roots inside the drive; the drive itself when none is given. */
        char **own = calloc((size_t)argc + 2, sizeof *own);
        if (!own) return 1;
        int n = 0;
        own[n++] = store_disk;
        own[n++] = store_list;
        for (int k = i + 2; k < argc; k++)
            if (inside(argv[k], store_disk) || !strcmp(argv[k], store_disk)) own[n++] = argv[k];
        if (n == 2) own[n++] = store_disk;
        if (drop && !(inside(drop, store_disk) &&
                      (inside(own[2], store_disk) || !strcmp(own[2], store_disk)))) drop = NULL;
        argv = own; argc = n; i = 0;
    }
#endif
    if (argc - i < 3) {
        fprintf(stderr, "usage: %s [--force] [--refresh-views] [--ingest DIR] [--views DIR] "
                        "[--in-place] [--state FILE] [--guid HEX] [--name DISK [NAME]] DISK_DIR MANIFEST ROOT...\n", argv[0]);
        return 2;
    }
    const char *disk = argv[i], *manifest = argv[i + 1];
    int first_root = i + 2;
    char sigpath[1100], old[32] = { 0 }, now[32];

    if (!beside) finish_beside(disk);

    /* Drops join the library before anything is read, so this run already
     * lists them. */
    if (drop) {
        int moved = ingest(drop, argv[first_root]);
        if (moved < 0) fprintf(stderr, "podium-library: cannot read %s\n", drop);
        else if (moved) printf("podium-library: %d files added from %s\n", moved, drop);
    }

    int native = !force && native_db(disk);
    uint64_t files = library_files(disk, native, first_root, argc, argv);
    library_state(disk, files, now);
    snprintf(sigpath, sizeof(sigpath), "%s.sig", manifest);
    FILE *s = fopen(sigpath, "r");
    if (s) { if (!fgets(old, sizeof(old), s)) old[0] = 0; fclose(s); }
    old[strcspn(old, "\n")] = 0;
    /* A requested view that is not there yet needs the tracks, so it forces a
     * run; an existing one is still valid for the same library. An explicit
     * --refresh-views rebuilds it even when the library is unchanged. */
    int views_missing = views && access(views, F_OK) != 0;
#ifdef VPOD_STORE_H
    if (store_loc[0] && access(manifest, R_OK)) views_missing = 1;
#endif
    if (!force && !refresh_views && !views_missing && !strcmp(old, now) && (native || access(manifest, R_OK) == 0)) {
        printf("podium-library: unchanged (%s)\n", now);
        return 0;
    }

    /* Move new player-local files into the hidden vault, restore missing
     * working copies after a computer sync, or delete originals when the owner
     * deleted a working copy without a sync. */
    struct vault_stamp vprev = { 0 };
    struct loc_list vactive = { 0 }, vdeleted = { 0 };
    int use_vault = 0;
    if (!beside) {
        sync_vault(disk, first_root, argc, argv, &vprev, &vactive, &vdeleted);
        use_vault = vactive.n > 0 || vault_dir_exists(disk);
        files = library_files(disk, native, first_root, argc, argv);    /* the vault may have moved some */
    }

    if (native) {
#ifdef VPOD_STORE_H
        if (store_loc[0]) shared_gone(&vdeleted);
#endif
        int pruned = beside ? 0 : prune_native_db(disk, name_guid, &vdeleted);
        if (pruned < 0) {
            loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
            return 1;
        }
        int merged = merge_native_db(disk, name_guid, first_root, argc, argv, views);
        if (merged < 0) {
            /* Drop the done mark so the watcher tries again. The old vault
             * stamp stays, so db_changed remains true and no song is ever
             * taken for an owner deletion because of a merge that did not run. */
            unfinished = 1;
            library_done(sigpath, disk, files);
            loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
            return 1;
        }
        char dbfull[1300];
        snprintf(dbfull, sizeof dbfull, "%s/iPod_Control/iTunes/iTunesDB", disk);
        int unlisted = use_vault ? db_unlisted(dbfull, &vactive) : 0;
        if (unlisted != 0) {
            fprintf(stderr, "podium-library: %d restored song(s) are not in the native iTunesDB; will try again\n",
                    unlisted > 0 ? unlisted : (int)vactive.n);
            unfinished = 1;
            library_done(sigpath, disk, files);
            loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
            return 1;
        }
        if (use_vault)
            (void)stamp_save(disk, &vactive);
        if (pruned == 0 && merged == 0)
            printf("podium-library: preserved native iTunesDB (version >= 0x30)\n");
        library_done(sigpath, disk, files);
        loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
        return beside ? pack() : 0;
    }

    tracks = calloc(MAX_TRACKS, sizeof(*tracks));
    if (!tracks) {
        loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
        perror("podium-library: memory");
        return 1;
    }
    for (i = first_root; i < argc; i++) {
        /* An Audiobooks folder lists its MP3s as audiobooks too. */
        const char *base = strrchr(argv[i], '/');
        uint32_t media = (base && !strcasecmp(base + 1, "Audiobooks")) ? MEDIA_AUDIOBOOK : MEDIA_MUSIC;
        walk(argv[i], media, 0);
    }
#ifdef VPOD_STORE_H
    if (store_loc[0] && store_shared && store_scan(store_loc, shared_add, NULL))
        fprintf(stderr, "podium-library: %s is too large to search whole; some media is left out\n", store_loc);
#endif
    qsort(tracks, (size_t)n_tracks, sizeof(*tracks), by_path);
    keep_places(disk);
    if (write_outputs(disk, manifest, name_guid)) {
        loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
        return 1;
    }
    if (use_vault)
        (void)stamp_save(disk, &vactive);
    loc_list_free(&vprev.active); loc_list_free(&vactive); loc_list_free(&vdeleted);
    if (views) {
        int made = write_views(views);
        if (made < 0) {
            fprintf(stderr, "podium-library: cannot write the view at %s\n", views);
            return 1;
        }
        printf("podium-library: %d links under %s\n", made, views);
    }
    library_done(sigpath, disk, files);
    printf("podium-library: %d tracks\n", n_tracks);
    return beside ? pack() : 0;
}
