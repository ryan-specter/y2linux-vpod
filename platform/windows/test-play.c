/* Host-side unit check for the portable Windows Play metadata reader.
 * Compile on any host: cc -std=gnu99 -Wall -Wextra -Werror test-play.c src/vpod_play.c */
#include "src/vpod_play.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "test-tempdir.h"

static int failures = 0;
static void check(int cond, const char *msg)
{
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); failures++; }
    else printf("ok   %s\n", msg);
}

static void put(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fwrite(data, 1, len, f);
    fclose(f);
}

static void put_item(FILE *f, const char *key, const char *text)
{
    size_t n = strlen(text);
    size_t item_sz = 8 + 16 + n; /* item header + data header/payload + text */
    unsigned char ihdr[8];
    ihdr[0] = (unsigned char)(item_sz >> 24); ihdr[1] = (unsigned char)(item_sz >> 16);
    ihdr[2] = (unsigned char)(item_sz >> 8);  ihdr[3] = (unsigned char)item_sz;
    memcpy(ihdr + 4, key, 4);
    fwrite(ihdr, 1, 8, f);
    size_t dsz = 16 + n;
    unsigned char dhdr[8];
    dhdr[0] = (unsigned char)(dsz >> 24); dhdr[1] = (unsigned char)(dsz >> 16);
    dhdr[2] = (unsigned char)(dsz >> 8);  dhdr[3] = (unsigned char)dsz;
    memcpy(dhdr + 4, "data", 4);
    fwrite(dhdr, 1, 8, f);
    unsigned char payload[8] = {0, 0, 0, 1, 0, 0, 0, 0};
    fwrite(payload, 1, 8, f);
    fwrite(text, 1, n, f);
}

int main(void)
{
    char dir[] = "/tmp/vpod-play-test.XXXXXX";
    if (!vpod_test_tmpdir(dir)) return 2;
    char path[700];
    snprintf(path, sizeof path, "%s/Manifest.plist", dir);
    const char *plist =
        "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
        "<key>Name</key><string>Chess &amp; Backgammon</string>"
        "<key>Version</key><string>1.2</string>"
        "<key>GUID</key><string>21002</string></dict></plist>";
    put(path, plist, strlen(plist));

    /* meta > ilst > items; meta has 4-byte version/flags before ilst. */
    snprintf(path, sizeof path, "%s/iTunesMetaData", dir);
    FILE *f = fopen(path, "wb");
    if (!f) return 2;
    long meta_size_pos = ftell(f);
    (void)meta_size_pos;
    /* Write meta header after building body to a temp file instead. */
    fclose(f);

    snprintf(path, sizeof path, "%s/ilst.tmp", dir);
    f = fopen(path, "wb");
    put_item(f, "aART", "Gameloft");
    put_item(f, "\xa9" "day", "2008-02-04T00:00:00Z");
    fclose(f);
    FILE *ilst = fopen(path, "rb");
    fseek(ilst, 0, SEEK_END); long ilst_len = ftell(ilst); rewind(ilst);
    unsigned char *ildata = (unsigned char *)malloc((size_t)ilst_len);
    fread(ildata, 1, (size_t)ilst_len, ilst); fclose(ilst);

    snprintf(path, sizeof path, "%s/iTunesMetaData", dir);
    f = fopen(path, "wb");
    unsigned char z[4] = {0, 0, 0, 0};
    size_t meta_size = 8 + 4 + 8 + (size_t)ilst_len;
    unsigned char mh[8];
    mh[0] = (unsigned char)(meta_size >> 24); mh[1] = (unsigned char)(meta_size >> 16);
    mh[2] = (unsigned char)(meta_size >> 8);  mh[3] = (unsigned char)meta_size;
    memcpy(mh + 4, "meta", 4);
    fwrite(mh, 1, 8, f);
    fwrite(z, 1, 4, f);
    size_t ih = 8 + (size_t)ilst_len;
    unsigned char ib[8];
    ib[0] = (unsigned char)(ih >> 24); ib[1] = (unsigned char)(ih >> 16);
    ib[2] = (unsigned char)(ih >> 8);  ib[3] = (unsigned char)ih;
    memcpy(ib + 4, "ilst", 4);
    fwrite(ib, 1, 8, f);
    fwrite(ildata, 1, (size_t)ilst_len, f);
    fclose(f);
    free(ildata);

    snprintf(path, sizeof path, "%s/iTunesArtwork", dir);
    const unsigned char fake_png[8] = { 0x89, 'P', 'N', 'G', 1, 2, 3, 4 };
    put(path, fake_png, sizeof fake_png);

    VpodPlayGame g;
    check(vpod_play_read_bundle(dir, "21002", &g) == 0, "bundle read");
    check(strcmp(g.name, "Chess & Backgammon") == 0, "manifest XML entity decoded");
    check(strcmp(g.version, "1.2") == 0, "version read");
    check(strcmp(g.developer, "Gameloft") == 0, "developer read from iTunesMetaData");
    check(strcmp(g.released, "2008-02-04") == 0, "release date trimmed");
    check(strstr(g.icon, "iTunesArtwork") != NULL, "artwork path found");
    check(strstr(g.description, "Gameloft") != NULL, "fallback description built");

    char meta[900];
    snprintf(meta, sizeof meta, "%s/metadata.json", dir);
    const char *mj =
        "{\"schema\":1,\"games\":[{\"guid\":\"21002\",\"name\":\"Chess & Backgammon\","
        "\"version\":\"1.2\",\"developer\":\"Gameloft S.A.\",\"released\":\"2008-02-04\","
        "\"description\":\"Chess and backgammon on the wheel.\",\"icon\":\"missing.png\"},"
        "{\"guid\":\"99999\",\"name\":\"Other\"}]}";
    put(meta, mj, strlen(mj));
    VpodPlayGame arr[1];
    arr[0] = g;
    vpod_play_enrich(arr, 1, meta);
    check(strcmp(arr[0].developer, "Gameloft S.A.") == 0, "metadata.json enriches developer");
    check(strcmp(arr[0].description, "Chess and backgammon on the wheel.") == 0,
          "metadata.json enriches description");
    check(strstr(arr[0].icon, "iTunesArtwork") != NULL, "bundle artwork kept when JSON icon missing");

    snprintf(path, sizeof path, "%s/Manifest.plist", dir);
    remove(path); remove(meta);
    snprintf(path, sizeof path, "%s/iTunesMetaData", dir); remove(path);
    /* RepriseOS USB Debug on by default in Play (C15): the two setting
       records the usb-debug extension reads. */
    unsigned char on[6], off[6];
    vpod_play_usbdebug_settings(on, off);
    static const unsigned char expect_on[6]  = { 1, 4, 1, 0, 0, 0 };
    static const unsigned char expect_off[6] = { 1, 4, 0, 0, 0, 0 };
    check(memcmp(on, expect_on, 6) == 0, "usb-debug 0003 = Debugging on");
    check(memcmp(off, expect_off, 6) == 0, "usb-debug 0002 = Disk Mode off");

    /* play-launcher status file: launch progress and the exit signal (C14). */
    check(!vpod_play_status_exit("v7 list 2 s|Doom"), "a list scan is not an exit");
    check(vpod_play_status_exit("v7 exit"), "exit is the return-to-shelf signal");
    check(vpod_play_status_launched("v7 launch row 1"), "launch row status recognised");
    check(!vpod_play_status_launched("v7 list 2 s|Doom"), "list scan is not a launch");
    char status_line[96];
    vpod_play_status_line("v7 launch row 1", status_line, sizeof status_line);
    check(strcmp(status_line, "launch row 1") == 0, "status line strips the v7 prefix");
    vpod_play_status_line("", status_line, sizeof status_line);
    check(status_line[0] == '\0', "empty status line is empty");
    check(strcmp(vpod_play_display_name("Doom", 1), "Freedoom") == 0, "store renames Doom to Freedoom");
    check(strcmp(vpod_play_display_name("Doom", 0), "Doom") == 0, "direct keeps Doom");
    check(strcmp(vpod_play_display_name("Chess", 1), "Chess") == 0, "other names untouched");
    snprintf(path, sizeof path, "%s/iTunesArtwork", dir); remove(path);
    rmdir(dir);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("PASS vpod-play\n");
    return 0;
}
