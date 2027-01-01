/* Test vPod's store inside a folder full of other people's files: the guest
 * writes, creates, renames, deletes and formats, and every file outside
 * .vpod-store keeps its name, bytes and time. Also checks that a store vPod
 * did not make is refused and that the scan stops at its limit.
 * Usage: test-vpod-store EMPTY_SCRATCH_DIR */
#define _GNU_SOURCE
#define STORE_MAX_ENTRIES 200
#include "vdisk.h"
#include "vpod-store.h"
#include <assert.h>

static char loc[512], drive[STORE_PATH], buf[1200];

/* A path below the location, valid until the next call. */
static const char *at(const char *rel) { snprintf(buf, sizeof buf, "%s/%s", loc, rel); return buf; }

/* Write a small file. */
static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}

/* 1 when the file holds `text` at its start. */
static int holds(const char *path, const char *text) {
    char got[64] = "";
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(got, 1, sizeof got - 1, f);
    fclose(f);
    return n >= strlen(text) && !memcmp(got, text, strlen(text));
}

/* A path below the drive, valid until the next call. */
static const char *own(const char *rel) { snprintf(buf, sizeof buf, "%s/%s", drive, rel); return buf; }

/* Little-endian 32-bit access. */
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

static uint64_t part, fat, data;
static uint8_t sec[512];

/* Open the drive as a 64 MiB volume and find its FAT and data. */
static void open_disk(void) {
    struct vdisk_config cfg = { drive, NULL, NULL, NULL, 64ull << 20, 20ull << 20, 512 };
    assert(vdisk_open(&cfg) == 0 && vdisk_live());
    vdisk_read(0, 1, sec);
    part = rd32(sec + 0x1ce + 8);
    vdisk_read(part, 1, sec);
    assert(sec[13] == 1);                       /* one sector per cluster at 64 MiB */
    fat = part + 32;
    data = fat + 2 * rd32(sec + 36);
}

/* Write `sec` as the guest would. */
static void wr(uint64_t lba) { assert(vdisk_write(lba, 1, sec) == 0); }

/* Set one FAT entry. */
static void fat_set(uint32_t c, uint32_t v) {
    vdisk_read(fat + c / 128, 1, sec);
    wr32(sec + c % 128 * 4, v);
    wr(fat + c / 128);
}

/* Load the folder sector of `dir` and return the entry `name`, or NULL. */
static uint8_t *entry(uint32_t dir, const char *name) {
    vdisk_read(data + dir - 2, 1, sec);
    for (int o = 0; o < 512 && sec[o]; o += 32)
        if (sec[o + 11] != 0x0f && !memcmp(sec + o, name, 11)) return sec + o;
    return NULL;
}

/* First cluster of a folder entry. */
static uint32_t start(const uint8_t *e) { assert(e); return e[26] | e[27] << 8 | (uint32_t)e[20] << 16; }

/* Everything outside the store: names, sizes, times and bytes. */
static void snapshot(const char *dir, char *out, size_t n) {
    struct dirent **list;
    int count = scandir(dir, &list, NULL, alphasort);
    assert(count >= 0);
    for (int i = 0; i < count; i++) {
        char p[1024], text[64] = "";
        struct stat st;
        const char *name = list[i]->d_name;
        snprintf(p, sizeof p, "%s/%s", dir, name);
        if (strcmp(name, ".") && strcmp(name, "..") && strcmp(name, STORE_DIR)) {
            assert(!lstat(p, &st));
            FILE *f = S_ISREG(st.st_mode) ? fopen(p, "rb") : NULL;
            if (f) { text[fread(text, 1, sizeof text - 1, f)] = 0; fclose(f); }
            size_t used = strlen(out);
            snprintf(out + used, n - used, "%s %o %lld %lld %s\n", p, (unsigned)st.st_mode,
                     S_ISDIR(st.st_mode) ? 0LL : (long long)st.st_size, (long long)st.st_mtime, text);
            if (S_ISDIR(st.st_mode)) snapshot(p, out, n);
        }
        free(list[i]);
    }
    free(list);
}

/* Count what a scan finds. */
static void count_one(void *ctx, const char *host, const char *vol, const struct stat *st) {
    (void)host; (void)vol; (void)st;
    ++*(int *)ctx;
}

int main(int argc, char **argv) {
    static char before[8192], after[8192];
    char other[600], p[700];
    assert(argc == 2);
    snprintf(loc, sizeof loc, "%s/card", argv[1]);
    snprintf(other, sizeof other, "%s/other", argv[1]);
    assert(!mkdir(loc, 0755) && !mkdir(other, 0755));

    /* A folder or link that vPod did not make is refused and left alone. */
    snprintf(p, sizeof p, "%s/" STORE_DIR, other);
    assert(!mkdir(p, 0755));
    assert(store_claim(other, drive, sizeof drive) == -1 && errno == EEXIST);
    snprintf(drive, sizeof drive, "%s/" STORE_DRIVE, p);
    assert(!mkdir(drive, 0755));
    struct vdisk_config bad = { drive, NULL, NULL, NULL, 64ull << 20, 20ull << 20, 512 };
    assert(vdisk_open(&bad) == -1);
    assert(!rmdir(drive) && !rmdir(p) && !symlink(loc, p));
    assert(store_claim(other, drive, sizeof drive) == -1);
    assert(!unlink(p));

    assert(!mkdir(at("ALBUM"), 0755) && !mkdir(at("Import"), 0755) && !mkdir(at("Windows"), 0755));
    put(at("A.MP3"), "aaaa"); put(at("B.MP3"), "bbbb"); put(at("C.MP3"), "cccc");
    put(at("NOTES.TXT"), "notes"); put(at("ALBUM/D.MP3"), "dddd");
    put(at("Import/E.MP3"), "eeee"); put(at("Windows/F.MP3"), "ffff");
    snprintf(p, sizeof p, "%s/G.MP3", other);
    put(p, "gggg");
    assert(!symlink(p, at("G.MP3")));
    snapshot(loc, before, sizeof before);

    assert(store_claim(loc, drive, sizeof drive) == 0);
    assert(store_claim(loc, drive, sizeof drive) == 0);     /* found again */
    assert(store_location(drive, p, sizeof p) == 1 && !strcmp(p, loc));
    assert(store_location(loc, p, sizeof p) == 0);
    assert(!symlink(loc, own("LINK")));
    assert(!symlink(other, own("ESCAPE")));
    put(own("OWN.TXT"), "own");

    open_disk();
    assert(!entry(2, "NOTES   TXT") && !entry(2, "G       MP3") && !entry(2, "WINDOW~1   ") && !entry(2, "LINK       "));
    assert(entry(start(entry(start(entry(2, "SHARED~1   ")), "IMPORT~1   ")), "E       MP3"));

    /* Overwrite. */
    uint32_t a = start(entry(2, "A       MP3"));
    vdisk_read(data + a - 2, 1, sec);
    memcpy(sec, "XXXX", 4); wr(data + a - 2);
    /* Delete. */
    uint8_t *e = entry(2, "B       MP3");
    uint32_t b = start(e);
    e[0] = 0xe5; wr(data); fat_set(b, 0);
    /* Rename. */
    e = entry(2, "C       MP3"); assert(e);
    e[0] = 'Z'; wr(data);
    /* Create a file with the name of a foreign one. */
    uint32_t c = 200;
    memset(sec, 0, sizeof sec); memcpy(sec, "guest", 5); wr(data + c - 2);
    fat_set(c, 0x0fffffff);
    vdisk_read(data, 1, sec);
    int o = 0;
    while (o < 512 && sec[o]) o += 32;
    assert(o < 512);
    memcpy(sec + o, "NOTES   TXT", 11); sec[o + 11] = 0x20; sec[o + 26] = (uint8_t)c; wr32(sec + o + 28, 5);
    wr(data);
    assert(vdisk_flush() == 0);
    assert(holds(own("A.MP3"), "XXXX") && holds(own("Z.MP3"), "cccc") && holds(own("NOTES.TXT"), "guest"));

    /* A guest-made folder whose host path was swapped for a symlink must not
     * let the file inside it land outside the store. */
    memset(sec, 0, sizeof sec);
    wr(data + 210 - 2);
    fat_set(210, 0x0fffffff); fat_set(211, 0x0fffffff);
    vdisk_read(data + 210 - 2, 1, sec);
    memcpy(sec, "EVIL    TXT", 11); sec[11] = 0x20; sec[26] = 211; wr32(sec + 28, 4);
    wr(data + 210 - 2);
    vdisk_read(data + 211 - 2, 1, sec);
    memcpy(sec, "evil", 4); wr(data + 211 - 2);
    vdisk_read(data, 1, sec);
    o = 0;
    while (o < 512 && sec[o]) o += 32;
    assert(o < 512);
    memcpy(sec + o, "ESCAPE     ", 11); sec[o + 11] = 0x10; sec[o + 26] = 210; wr32(sec + o + 28, 0);
    wr(data);
    assert(vdisk_flush() != 0);
    struct stat lst;
    assert(!lstat(own("ESCAPE"), &lst) && S_ISLNK(lst.st_mode));
    snprintf(p, sizeof p, "%s/EVIL.TXT", other);
    assert(access(p, F_OK) != 0);
    /* Replace the link with a real folder: the kept copy then lands inside. */
    assert(!unlink(own("ESCAPE")) && !mkdir(own("ESCAPE"), 0755));
    assert(vdisk_flush() == 0 && holds(own("ESCAPE/EVIL.TXT"), "evil"));

    /* Delete a whole folder. */
    e = entry(2, "ALBUM      "); assert(e);
    e[0] = 0xe5; wr(data);
    assert(vdisk_flush() == 0);
    snapshot(loc, after, sizeof after);
    assert(!strcmp(before, after));

    /* Format with another layout: nothing is written back. */
    vdisk_read(part, 1, sec); sec[13] = 8; wr(part);
    memset(sec, 0, sizeof sec); wr(data);
    assert(vdisk_flush() == 0 && holds(own("OWN.TXT"), "own"));
    vdisk_close();

    /* Format that keeps the layout and empties the volume. */
    open_disk();
    memset(sec, 0, sizeof sec); wr(data);
    assert(vdisk_flush() == 0);
    assert(access(own("OWN.TXT"), F_OK) != 0);              /* the guest did reach vPod's own files */
    /* Then wipe the partition table and the start of the disk. */
    for (uint64_t s = 0; s < 64; s++) { wr(s); wr(part + s); }
    (void)vdisk_flush();
    vdisk_close();
    after[0] = 0;
    snapshot(loc, after, sizeof after);
    snprintf(p, sizeof p, "%s/G.MP3", other);
    assert(!strcmp(before, after) && holds(p, "gggg"));

    /* The scan stops at its limit. */
    for (int i = 0; i < STORE_MAX_ENTRIES + 20; i++) {
        snprintf(p, sizeof p, "%s/%03d.mp3", other, i);
        put(p, "x");
    }
    int found = 0;
    assert(store_scan(other, count_one, &found) == 1 && found == STORE_MAX_ENTRIES);
    puts("PASS: foreign files survive guest writes, deletes, renames and formats");
    return 0;
}
