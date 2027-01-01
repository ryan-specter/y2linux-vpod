/* Test vPod's store inside a folder the user chose. The selected folder is
 * the drive and its metadata lives in .vpod-store; old installs with
 * .vpod-store/drive keep working. Also checks that a store vPod did not make
 * is refused and that the scan stops at its limit.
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

/* Count what a scan finds. */
static void count_one(void *ctx, const char *host, const char *vol, const struct stat *st) {
    (void)host; (void)vol; (void)st;
    ++*(int *)ctx;
}

/* Guest overwrites one file, deletes one and renames another. */
static void guest_changes(const char *a_path, const char *rm_name, const char *ren_name) {
    uint32_t a = start(entry(2, a_path));
    vdisk_read(data + a - 2, 1, sec);
    memcpy(sec, "XXXX", 4); wr(data + a - 2);
    uint8_t *e = entry(2, rm_name);
    assert(e);
    uint32_t b = start(e);
    e[0] = 0xe5; wr(data); fat_set(b, 0);
    e = entry(2, ren_name); assert(e);
    e[0] = 'Z'; wr(data);
    assert(vdisk_flush() == 0);
}

int main(int argc, char **argv) {
    char other[600], legacy[600], p[700];
    assert(argc == 2);
    snprintf(loc, sizeof loc, "%s/card", argv[1]);
    snprintf(other, sizeof other, "%s/other", argv[1]);
    snprintf(legacy, sizeof legacy, "%s/legacy", argv[1]);
    assert(!mkdir(loc, 0755) && !mkdir(other, 0755) && !mkdir(legacy, 0755));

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

    /* New root layout: the selected folder is the drive. */
    assert(!mkdir(at("ALBUM"), 0755) && !mkdir(at("Import"), 0755));
    put(at("A.MP3"), "aaaa"); put(at("B.MP3"), "bbbb"); put(at("C.MP3"), "cccc");
    put(at("NOTES.TXT"), "notes"); put(at("ALBUM/D.MP3"), "dddd");
    put(at("Import/E.MP3"), "eeee");
    snprintf(p, sizeof p, "%s/G.MP3", other);
    put(p, "gggg");
    assert(!symlink(p, at("G.MP3")));

    assert(store_claim(loc, drive, sizeof drive) == 0);
    assert(!strcmp(drive, loc));
    assert(store_claim(loc, drive, sizeof drive) == 0);     /* found again */
    assert(!strcmp(drive, loc));
    assert(store_location(loc, p, sizeof p) == 1 && !strcmp(p, loc));

    open_disk();
    assert(entry(2, "A       MP3") && entry(2, "B       MP3") && entry(2, "C       MP3"));
    assert(entry(2, "ALBUM      ") && entry(2, "NOTES   TXT"));
    assert(!entry(2, "G       MP3"));                       /* symlinks stay out */
    guest_changes("A       MP3", "B       MP3", "C       MP3");
    assert(holds(own("A.MP3"), "XXXX") && access(own("B.MP3"), F_OK) != 0 &&
           holds(own("Z.MP3"), "cccc") && holds(own("NOTES.TXT"), "notes"));
    assert(store_owned(at(STORE_DIR)));                     /* guest cannot see .vpod-store */
    vdisk_close();

    /* Old nested layout keeps protecting everything outside .vpod-store. */
    char old_store[700], old_drive[700];
    snprintf(old_store, sizeof old_store, "%s/" STORE_DIR, legacy);
    assert(!mkdir(old_store, 0755));
    snprintf(p, sizeof p, "%s/%s", old_store, STORE_MARK);
    put(p, STORE_MAGIC "\n");
    snprintf(old_drive, sizeof old_drive, "%s/%s", old_store, STORE_DRIVE);
    assert(!mkdir(old_drive, 0755));
    snprintf(p, sizeof p, "%s/Keep.MP3", legacy);
    put(p, "keep");
    assert(store_claim(legacy, drive, sizeof drive) == 0);
    assert(!strcmp(drive, old_drive));
    assert(store_location(drive, p, sizeof p) == 1 && !strcmp(p, legacy));
    snprintf(p, sizeof p, "%s/Keep.MP3", legacy);
    assert(holds(p, "keep"));
    snprintf(p, sizeof p, "%s/NEW.MP3", legacy);
    assert(access(p, F_OK) != 0);

    /* Guest changes to the shared legacy volume are kept inside the nested
     * drive as copies/whiteouts; files beside .vpod-store stay untouched. */
    snprintf(p, sizeof p, "%s/UP.MP3", legacy); put(p, "upup");
    snprintf(p, sizeof p, "%s/GONE.MP3", legacy); put(p, "gone");
    snprintf(p, sizeof p, "%s/OLD.MP3", legacy); put(p, "old!");
    open_disk();
    assert(entry(2, "UP      MP3") && entry(2, "GONE    MP3") && entry(2, "OLD     MP3"));
    guest_changes("UP      MP3", "GONE    MP3", "OLD     MP3");
    snprintf(p, sizeof p, "%s/UP.MP3", legacy); assert(holds(p, "upup"));
    snprintf(p, sizeof p, "%s/GONE.MP3", legacy); assert(holds(p, "gone"));
    snprintf(p, sizeof p, "%s/OLD.MP3", legacy); assert(holds(p, "old!"));
    assert(holds(own("UP.MP3"), "XXXX") && holds(own("ZLD.MP3"), "old!"));
    vdisk_close();

    /* The scan stops at its limit. */
    for (int i = 0; i < STORE_MAX_ENTRIES + 20; i++) {
        snprintf(p, sizeof p, "%s/%03d.mp3", other, i);
        put(p, "x");
    }
    int found = 0;
    assert(store_scan(other, count_one, &found) == 1 && found == STORE_MAX_ENTRIES);
    puts("PASS: the chosen folder is the drive; legacy stores stay supported");
    return 0;
}
