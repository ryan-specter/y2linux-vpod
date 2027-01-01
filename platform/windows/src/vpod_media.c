/* Now Playing / media keys helpers for the vPod Windows host. */
#include "vpod_media.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static unsigned rd_u32(const unsigned char *b, size_t o) {
    return (unsigned)b[o] | ((unsigned)b[o + 1] << 8) |
           ((unsigned)b[o + 2] << 16) | ((unsigned)b[o + 3] << 24);
}

/* One mhod string record: the text (UTF-8 or UTF-16LE) into out. Returns the
 * kind (1 title, 2 location, 3 album, 4 artist, 5 genre) or 0 when the record
 * is not a string we keep. */
static int mhod_text(const unsigned char *rec, size_t len, char *out, size_t cap) {
    if (len < 0x28 || memcmp(rec, "mhod", 4) != 0) return 0;
    unsigned kind = rd_u32(rec, 0x0c);
    if (kind < 1 || kind > 5) return 0;
    unsigned n = rd_u32(rec, 0x1c);
    unsigned enc = rd_u32(rec, 0x20);
    if (n > len - 0x28) return 0;
    const unsigned char *raw = rec + 0x28;
    size_t w = 0;
    if (enc == 2) {
        for (unsigned i = 0; i < n && w + 1 < cap; i++) {
            unsigned char c = raw[i];
            if (c == 0) break;
            out[w++] = (char)c;
        }
    } else {
        for (unsigned i = 0; i + 1 < n && w + 1 < cap; i += 2) {
            unsigned cp = (unsigned)raw[i] | ((unsigned)raw[i + 1] << 8);
            if (cp == 0) break;
            if (cp < 0x80) {
                out[w++] = (char)cp;
            } else if (cp < 0x800) {
                if (w + 2 >= cap) break;
                out[w++] = (char)(0xC0 | (cp >> 6));
                out[w++] = (char)(0x80 | (cp & 0x3F));
            } else {
                if (w + 3 >= cap) break;
                out[w++] = (char)(0xE0 | (cp >> 12));
                out[w++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[w++] = (char)(0x80 | (cp & 0x3F));
            }
        }
    }
    out[w] = '\0';
    return (int)kind;
}

int vpod_media_parse_itunesdb(const unsigned char *db, size_t len,
                              VpodMediaTrack *tracks, int max) {
    if (!db || !tracks || max <= 0) return 0;
    if (len < 0x68 || memcmp(db, "mhbd", 4) != 0) return 0;
    size_t total = rd_u32(db, 8);
    if (total > len || total < rd_u32(db, 4)) total = len;
    int count = 0;
    size_t o = rd_u32(db, 4);
    while (o + 12 <= total) {
        if (memcmp(db + o, "mhsd", 4) != 0) break;
        size_t hdr = rd_u32(db, o + 4);
        size_t ln = rd_u32(db, o + 8);
        unsigned kind = rd_u32(db, o + 12);
        if (ln < hdr || o + ln > total) break;
        if (kind == 1) {
            size_t p = o + hdr;
            if (p + 12 <= o + ln && memcmp(db + p, "mhlt", 4) == 0) {
                unsigned n = rd_u32(db, p + 8);
                p += rd_u32(db, p + 4);
                size_t end = o + ln;
                while (n > 0 && count < max && p + 12 <= end) {
                    if (memcmp(db + p, "mhit", 4) != 0) break;
                    size_t mhdr = rd_u32(db, p + 4);
                    size_t mlen = rd_u32(db, p + 8);
                    if (mlen < 12 || p + mlen > end) break;
                    const unsigned char *rec = db + p;
                    VpodMediaTrack *t = &tracks[count];
                    memset(t, 0, sizeof *t);
                    if (mlen >= 0x30) t->duration_ms = (int)rd_u32(rec, 0x28);
                    size_t q = mhdr;
                    unsigned nstr = mlen >= 0x10 ? rd_u32(rec, 0x0c) : 0;
                    while (q + 12 <= mlen && nstr > 0) {
                        if (memcmp(rec + q, "mhod", 4) != 0) break;
                        size_t hlen = rd_u32(rec, q + 4);
                        size_t tlen = rd_u32(rec, q + 8);
                        if (tlen < hlen || q + tlen > mlen) break;
                        char text[256];
                        text[0] = '\0';
                        int k = mhod_text(rec + q, tlen, text, sizeof text);
                        if (k == 1) snprintf(t->title, sizeof t->title, "%s", text);
                        else if (k == 2) snprintf(t->location, sizeof t->location, "%s", text);
                        else if (k == 3) snprintf(t->album, sizeof t->album, "%s", text);
                        else if (k == 4) snprintf(t->artist, sizeof t->artist, "%s", text);
                        else if (k == 5) snprintf(t->genre, sizeof t->genre, "%s", text);
                        q += tlen;
                        nstr--;
                    }
                    count++;
                    p += mlen;
                    n--;
                }
            }
        }
        o += ln;
    }
    return count;
}

int vpod_media_read_tracks(const char *drive, VpodMediaTrack *tracks, int max) {
    if (!drive || !*drive || !tracks || max <= 0) return -1;
    char path[1024];
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", drive);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long n = ftell(f);
    if (n <= 0 || n > 64 * 1024 * 1024) { fclose(f); return -1; }
    rewind(f);
    unsigned char *buf = (unsigned char *)malloc((size_t)n);
    if (!buf) { fclose(f); return -1; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    int r = got == (size_t)n ? vpod_media_parse_itunesdb(buf, got, tracks, max) : -1;
    free(buf);
    return r;
}

/* Comparable form: 'a/b.mp3' and ':a:b.mp3' match; case-insensitive. */
static void norm_path(const char *in, char *out, size_t cap) {
    size_t w = 0;
    if (!in) { out[0] = '\0'; return; }
    int colon_form = in[0] == ':';
    const char *p = in;
    while (*p == ':' || *p == '/' || *p == '\\') p++;
    while (*p && w + 1 < cap) {
        unsigned char c = (unsigned char)*p++;
        if (c == '\\' || (colon_form && c == ':')) c = '/';
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c == '/' && w > 0 && out[w - 1] == '/') continue;
        out[w++] = (char)c;
    }
    out[w] = '\0';
}

int vpod_media_lookup(const char *drive, const char *volume_path, VpodMediaTrack *out) {
    if (!drive || !volume_path || !*volume_path || !out) return -1;
    enum { MAX_TRACKS = 4096 };
    VpodMediaTrack *tracks = (VpodMediaTrack *)malloc(sizeof(VpodMediaTrack) * MAX_TRACKS);
    if (!tracks) return -1;
    int n = vpod_media_read_tracks(drive, tracks, MAX_TRACKS);
    if (n <= 0) { free(tracks); return -1; }
    char want[512];
    norm_path(volume_path, want, sizeof want);
    int hit = -1;
    for (int i = 0; i < n; i++) {
        char loc[512];
        norm_path(tracks[i].location, loc, sizeof loc);
        if (strcmp(loc, want) == 0) { hit = i; break; }
    }
    if (hit < 0) {
        const char *base = strrchr(want, '/');
        base = base ? base + 1 : want;
        int found = -1, hits = 0;
        for (int i = 0; i < n; i++) {
            char loc[512];
            norm_path(tracks[i].location, loc, sizeof loc);
            const char *lb = strrchr(loc, '/');
            lb = lb ? lb + 1 : loc;
            if (strcmp(lb, base) == 0) { found = i; hits++; }
        }
        if (hits == 1) hit = found;
    }
    if (hit < 0) { free(tracks); return -1; }
    *out = tracks[hit];
    free(tracks);
    return 0;
}

int vpod_media_parse_nowplaying(const char *text, char *path, size_t cap, int *serial) {
    if (path && cap) path[0] = '\0';
    if (serial) *serial = 0;
    if (!text) return -1;
    const char *eol = strpbrk(text, "\r\n");
    size_t len = eol ? (size_t)(eol - text) : strlen(text);
    if (path && cap) {
        if (len >= cap) len = cap - 1;
        memcpy(path, text, len);
        path[len] = '\0';
    }
    if (serial && eol) {
        const char *p = eol;
        while (*p == '\r' || *p == '\n') p++;
        *serial = atoi(p);
    }
    return (path && path[0]) || (serial && *serial) ? 0 : -1;
}

int vpod_media_volume_percent(unsigned value) {
    if (value == 0xffffu) return 0;
    unsigned left = value & 0xffffu;
    if (left == 0xffffu) return 0;
    double pct = pow(10.0, -(double)left / 2000.0) * 100.0;
    int p = (int)(pct + 0.5);
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p;
}

int vpod_media_command_bytes(int command, int active, int playing,
                             unsigned char *out, unsigned char *release) {
    if (release) *release = 0;
    if (!out) return 0;
    switch (command) {
    case VPOD_MEDIA_PLAY:
        if (playing) return 0;
        break;
    case VPOD_MEDIA_PAUSE:
    case VPOD_MEDIA_STOP:
        if (!playing) return 0;
        break;
    case VPOD_MEDIA_PLAYPAUSE:
        break;
    case VPOD_MEDIA_NEXT:
        out[0] = 'F';
        if (release) *release = 'f';
        return 1;
    case VPOD_MEDIA_PREVIOUS:
        out[0] = 'B';
        if (release) *release = 'b';
        return 1;
    default:
        return 0;
    }
    if (active) {
        out[0] = 'P';
        if (release) *release = 'p';
        return 1;
    }
    out[0] = 'K';
    return 1;
}
