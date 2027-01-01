/* Portable check for the Windows host's Now Playing / media-key helpers
 * (docs/MEDIA-INTEGRATION.md): iTunesDB metadata lookup, nowplaying file,
 * volume mapping and the media command routing table.
 *   cc -std=gnu99 -Wall -Wextra -Werror -Isrc test-media.c src/vpod_media.c -lm */
#include "src/vpod_media.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define vp_mkdir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define vp_mkdir(p) mkdir(p, 0755)
#endif
#include <unistd.h>
#include "test-tempdir.h"

static int failures = 0;
static void check(int cond, const char *msg) {
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); failures++; }
    else printf("ok   %s\n", msg);
}

static void put32(unsigned char *b, unsigned v) {
    b[0] = (unsigned char)(v & 0xff);
    b[1] = (unsigned char)((v >> 8) & 0xff);
    b[2] = (unsigned char)((v >> 16) & 0xff);
    b[3] = (unsigned char)((v >> 24) & 0xff);
}

/* One mhod string record into out; returns its total length. */
static size_t put_mhod(unsigned char *out, unsigned kind, const char *text, int utf16) {
    size_t slen = strlen(text);
    size_t nbytes = utf16 ? slen * 2 : slen;
    size_t tlen = 0x28 + nbytes;
    memset(out, 0, tlen);
    memcpy(out, "mhod", 4);
    put32(out + 4, 0x28);
    put32(out + 8, (unsigned)tlen);
    put32(out + 0x0c, kind);
    put32(out + 0x1c, (unsigned)nbytes);
    put32(out + 0x20, utf16 ? 1u : 2u);
    if (utf16) {
        for (size_t i = 0; i < slen; i++) {
            out[0x28 + i * 2] = (unsigned char)text[i];
            out[0x28 + i * 2 + 1] = 0;
        }
    } else {
        memcpy(out + 0x28, text, slen);
    }
    return tlen;
}

typedef struct { unsigned kind; const char *text; int utf16; } Field;

static size_t put_mhit(unsigned char *out, int duration_ms, const Field *fields, int nf) {
    size_t str_bytes = 0;
    for (int i = 0; i < nf; i++) str_bytes += 0x28 + strlen(fields[i].text) * (fields[i].utf16 ? 2 : 1);
    size_t mlen = 0x30 + str_bytes;
    memset(out, 0, mlen);
    memcpy(out, "mhit", 4);
    put32(out + 4, 0x30);
    put32(out + 8, (unsigned)mlen);
    put32(out + 0x0c, (unsigned)nf);
    put32(out + 0x28, (unsigned)duration_ms);
    size_t q = 0x30;
    for (int i = 0; i < nf; i++)
        q += put_mhod(out + q, fields[i].kind, fields[i].text, fields[i].utf16);
    return mlen;
}

static size_t build_db(unsigned char *out, size_t cap) {
    (void)cap;
    /* mhlt header 12 bytes; two tracks; mhsd header 12; mhbd header 0x68 */
    unsigned char tracks[4096];
    size_t tlen = 0;
    Field f1[] = {
        { 1, "Midnight City", 0 },
        { 4, "M83", 0 },
        { 3, "Hurry Up, We're Dreaming", 0 },
        { 5, "Electronic", 0 },
        { 2, ":iPod_Control:Music:F08:01.mp3", 0 }
    };
    tlen += put_mhit(tracks + tlen, 243000, f1, 5);
    Field f2[] = {
        { 1, "Caf\xE9 Song", 1 },
        { 4, "Artist Two", 1 },
        { 3, "Album Two", 0 },
        { 2, "iPod_Control/Music/F09/two.m4a", 0 }
    };
    tlen += put_mhit(tracks + tlen, 120000, f2, 4);

    /* mhsd header is 0x60 bytes (the dataset type lives at +0x0c and the
       mhlt starts after the header, as in a real iTunesDB). */
    size_t mhlt_len = 12 + tlen;
    size_t mhsd_len = 0x60 + mhlt_len;
    size_t total = 0x68 + mhsd_len;
    memset(out, 0, total);
    memcpy(out, "mhbd", 4);
    put32(out + 4, 0x68);
    put32(out + 8, (unsigned)total);
    memcpy(out + 0x68, "mhsd", 4);
    put32(out + 0x68 + 4, 0x60);
    put32(out + 0x68 + 8, (unsigned)mhsd_len);
    put32(out + 0x68 + 12, 1);
    size_t hl = 0x68 + 0x60;
    memcpy(out + hl, "mhlt", 4);
    put32(out + hl + 4, 12);
    put32(out + hl + 8, 2);
    memcpy(out + hl + 12, tracks, tlen);
    return total;
}

int main(void) {
    unsigned char db[8192];
    size_t db_len = build_db(db, sizeof db);
    VpodMediaTrack tracks[8];
    int n = vpod_media_parse_itunesdb(db, db_len, tracks, 8);
    check(n == 2, "iTunesDB parsed two tracks");
    check(strcmp(tracks[0].title, "Midnight City") == 0, "title read");
    check(strcmp(tracks[0].artist, "M83") == 0, "artist read");
    check(strcmp(tracks[0].album, "Hurry Up, We're Dreaming") == 0, "album read");
    check(strcmp(tracks[0].genre, "Electronic") == 0, "genre read");
    check(strcmp(tracks[0].location, ":iPod_Control:Music:F08:01.mp3") == 0, "location read");
    check(tracks[0].duration_ms == 243000, "duration read");
    check(strcmp(tracks[1].title, "Caf\xC3\xA9 Song") == 0, "UTF-16LE title converted to UTF-8");
    check(strcmp(tracks[1].artist, "Artist Two") == 0, "UTF-16LE artist converted");
    check(vpod_media_parse_itunesdb(db, 10, tracks, 8) == 0, "short buffer refused");
    check(vpod_media_parse_itunesdb((const unsigned char *)"nope", 4, tracks, 8) == 0, "non-mhbd refused");

    /* Drive lookup through a real (temporary) folder drive. */
    char tmpl[] = "/tmp/vpod-media-XXXXXX";
    char *dir = vpod_test_tmpdir(tmpl);
    if (!dir) return 2;
    char sub[300], path[400];
    snprintf(sub, sizeof sub, "%s/iPod_Control", dir);
    vp_mkdir(sub);
    snprintf(sub, sizeof sub, "%s/iPod_Control/iTunes", dir);
    vp_mkdir(sub);
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes/iTunesDB", dir);
    FILE *f = fopen(path, "wb");
    if (!f) return 2;
    fwrite(db, 1, db_len, f);
    fclose(f);

    VpodMediaTrack got;
    check(vpod_media_lookup(dir, "iPod_Control/Music/F08/01.mp3", &got) == 0,
          "colon-spelled location matches slash path");
    check(strcmp(got.title, "Midnight City") == 0, "lookup returns the track");
    check(vpod_media_lookup(dir, ":iPod_Control:Music:F09:two.m4a", &got) == 0,
          "guest colon path matches slash location");
    check(strcmp(got.artist, "Artist Two") == 0, "second track looked up");
    check(vpod_media_lookup(dir, "iPod_Control/Music/F09/two.m4a", &got) == 0,
          "unique basename matches");
    check(vpod_media_lookup(dir, "iPod_Control/Music/F01/missing.mp3", &got) != 0,
          "unknown track is never guessed");
    check(vpod_media_lookup(dir, "", &got) != 0, "empty path refused");
    remove(path);
    rmdir(sub);
    snprintf(sub, sizeof sub, "%s/iPod_Control", dir);
    rmdir(sub);
    rmdir(dir);

    /* nowplaying file: line 1 path, line 2 serial. */
    char npath[256];
    int serial = 0;
    check(vpod_media_parse_nowplaying("iPod_Control/Music/F08/01.mp3\n12\n", npath, sizeof npath, &serial) == 0,
          "nowplaying file parsed");
    check(strcmp(npath, "iPod_Control/Music/F08/01.mp3") == 0 && serial == 12, "nowplaying path and serial");
    check(vpod_media_parse_nowplaying("", npath, sizeof npath, &serial) != 0, "empty nowplaying refused");

    /* Volume mapping: attenuation cB -> slider percent. */
    check(vpod_media_volume_percent(0) == 100, "0 cB is full volume");
    check(vpod_media_volume_percent(602) == 50, "602 cB is half volume");
    check(vpod_media_volume_percent(2000) == 10, "2000 cB is ten percent");
    check(vpod_media_volume_percent(0xffff) == 0, "0xffff is mute");
    check(vpod_media_volume_percent(0xffffu | (0xffffu << 16)) == 0, "both channels muted");

    /* Media key routing table. */
    unsigned char out[4], rel;
    check(vpod_media_command_bytes(VPOD_MEDIA_PLAY, 1, 1, out, &rel) == 0, "play while playing sends nothing");
    check(vpod_media_command_bytes(VPOD_MEDIA_PAUSE, 1, 0, out, &rel) == 0, "pause while stopped sends nothing");
    check(vpod_media_command_bytes(VPOD_MEDIA_PLAY, 1, 0, out, &rel) == 1 && out[0] == 'P' && rel == 'p',
          "active play is Click Wheel P/p");
    check(vpod_media_command_bytes(VPOD_MEDIA_PLAY, 0, 0, out, &rel) == 1 && out[0] == 'K' && rel == 0,
          "background play is the Mikey centre click");
    check(vpod_media_command_bytes(VPOD_MEDIA_PAUSE, 1, 1, out, &rel) == 1 && out[0] == 'P' && rel == 'p',
          "active pause is Click Wheel P/p");
    check(vpod_media_command_bytes(VPOD_MEDIA_PAUSE, 0, 1, out, &rel) == 1 && out[0] == 'K' && rel == 0,
          "background pause is the Mikey centre click");
    check(vpod_media_command_bytes(VPOD_MEDIA_PLAYPAUSE, 0, 1, out, &rel) == 1 && out[0] == 'K',
          "background play/pause always routes to K");
    check(vpod_media_command_bytes(VPOD_MEDIA_STOP, 1, 1, out, &rel) == 1 && out[0] == 'P',
          "stop while playing pauses");
    check(vpod_media_command_bytes(VPOD_MEDIA_NEXT, 1, 0, out, &rel) == 1 && out[0] == 'F' && rel == 'f',
          "next is Click Wheel F/f");
    check(vpod_media_command_bytes(VPOD_MEDIA_PREVIOUS, 0, 0, out, &rel) == 1 && out[0] == 'B' && rel == 'b',
          "previous is Click Wheel B/b");
    check(vpod_media_command_bytes(VPOD_MEDIA_NONE, 1, 1, out, &rel) == 0, "no command sends nothing");

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("test-media: PASS (iTunesDB, nowplaying, volume map, media key routing)\n");
    return 0;
}
