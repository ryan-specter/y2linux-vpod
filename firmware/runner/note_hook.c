/* Linux menus inside the guest's own Notes reader.
 *
 * The iPod's Extras > Notes shows text files from the disk's Notes folder,
 * and a note's links (<a href="...">) are rows the owner can select, drawn
 * by the iPod software itself. The vPod uses that to put Bluetooth into the
 * iPod's own interface without patching it:
 *
 *   Notes/Bluetooth.txt      the menu: state and one link per action and per
 *                            device; its text comes from Linux at each read
 *   Notes/.bt/Search.txt     opening it starts a search for headphones
 *   Notes/.bt/Device N.txt   opening it connects device N (1-8) of the menu
 *   Notes/.bt/On.txt, Off.txt, Here.txt (music back to the player),
 *   Notes/.bt/Wireless.txt   the full Linux menu (Wi-Fi, passphrases)
 *
 * At start this finds the sectors of these files (FAT32: partition 2 of the
 * disk, the root folder, Notes, .bt, each file's clusters). A read of one of
 * them reports the file's action (note_hook_read), and the sectors the guest
 * gets carry the text Linux wrote for that file to NOTE_TEXT_DIR, padded with
 * spaces to the file's size on the disk, so the folder never changes. A disk
 * that is not FAT32 (a Mac-formatted iPod) has no hook.
 */
#include "note_hook.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define NOTE_TEXT_DIR "/run/podium-notes/"
#define MAX_RUNS 128
#define ACTION_GAP_S 2          /* one action per file per this many seconds */
/* The Notes reader reads ahead: opening the menu note reads every note its
 * links name, one after the other, in well under a second. Only a read of
 * one action note with no other action note read within ISOLATION_NS before
 * or after it is the owner opening that note; anything else is look-ahead
 * and does nothing. */
#define ISOLATION_NS 1500000000ull

/* A cluster of a hooked file: its sectors, the file, and where it starts. */
static struct run {
    uint64_t first, last;       /* sectors, inclusive */
    uint32_t file_off;          /* byte offset of this cluster in the file */
    int file;                   /* index in g_files */
} g_runs[MAX_RUNS];
static int g_nruns;

/* The hooked files. */
static struct file {
    char name[48];              /* as on the disk, for NOTE_TEXT_DIR */
    int action;
    uint32_t size;
    time_t last;
} g_files[16];
static int g_nfiles;
static void (*g_hit)(int);

/* The actions of the files of Notes/.bt, by name. */
static const struct { const char *name; int action; } ACTIONS[] = {
    { "Search.txt", NOTE_SEARCH }, { "On.txt", NOTE_ON }, { "Off.txt", NOTE_OFF },
    { "Here.txt", NOTE_HERE }, { "Wireless.txt", NOTE_WIRELESS },
};

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* The FAT32 volume: where it starts and how it is laid out. */
static struct {
    uint64_t base, fat, data;   /* sectors: volume start, first FAT, cluster 2 */
    uint32_t spc, root;
} v;

/* Read one sector of the disk. */
static int sector(uint64_t lba, uint8_t *s) { return mach_disk_read_raw(lba, 1, s); }

/* The FAT entry of cluster c (0 when it cannot be read). */
static uint32_t next_cluster(uint32_t c) {
    uint8_t s[512];
    if (sector(v.fat + c / 128, s)) return 0;
    return le32(s + (c % 128) * 4) & 0x0fffffffu;
}

/* Visit the entries of the folder at cluster c with the long name assembled
 * (ASCII; enough for the names here). Stops when fn returns nonzero. */
static void walk(uint32_t c, int (*fn)(const char *, const uint8_t *, void *), void *ctx) {
    char lfn[256] = "";
    for (int hops = 0; c >= 2 && c < 0x0ffffff8u && hops < 4096; hops++, c = next_cluster(c)) {
        for (uint32_t k = 0; k < v.spc; k++) {
            uint8_t s[512];
            if (sector(v.data + (uint64_t)(c - 2) * v.spc + k, s)) return;
            for (int i = 0; i < 512; i += 32) {
                const uint8_t *e = s + i;
                if (e[0] == 0) return;
                if (e[0] == 0xe5) { lfn[0] = 0; continue; }
                if (e[11] == 0x0f) {            /* a long-name piece: 13 characters */
                    static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                    int seq = (e[0] & 0x1f) - 1;
                    if (seq < 0 || seq > 18) continue;
                    if (e[0] & 0x40) memset(lfn, 0, sizeof lfn);
                    for (int j = 0; j < 13; j++) {
                        uint32_t ch = le16(e + at[j]);
                        if (ch && ch != 0xffff) lfn[seq * 13 + j] = ch < 128 ? (char)ch : '?';
                    }
                    continue;
                }
                char name[256];
                if (lfn[0]) snprintf(name, sizeof name, "%s", lfn);
                else {                          /* the 8.3 name */
                    int n = 0;
                    for (int j = 0; j < 8 && e[j] != ' '; j++) name[n++] = (char)e[j];
                    if (e[8] != ' ') { name[n++] = '.'; for (int j = 8; j < 11 && e[j] != ' '; j++) name[n++] = (char)e[j]; }
                    name[n] = 0;
                }
                lfn[0] = 0;
                if (fn(name, e, ctx)) return;
            }
        }
    }
}

static uint32_t entry_cluster(const uint8_t *e) { return le16(e + 26) | le16(e + 20) << 16; }

/* Find a subfolder by name: ctx holds the name in, the cluster out. */
struct find { const char *name; uint32_t cluster; };
static int find_dir(const char *name, const uint8_t *e, void *ctx) {
    struct find *f = ctx;
    if ((e[11] & 0x10) && !strcasecmp(name, f->name)) { f->cluster = entry_cluster(e); return 1; }
    return 0;
}

/* Hook a file: remember it and the sectors of its clusters. */
static void hook_file(const char *name, const uint8_t *e, int action) {
    if (g_nfiles >= (int)(sizeof g_files / sizeof g_files[0])) return;
    struct file *f = &g_files[g_nfiles];
    snprintf(f->name, sizeof f->name, "%s", name);
    f->action = action;
    f->size = le32(e + 28);
    f->last = 0;
    uint32_t c = entry_cluster(e), off = 0;
    for (; c >= 2 && c < 0x0ffffff8u && off < f->size && g_nruns < MAX_RUNS; c = next_cluster(c)) {
        uint64_t first = v.data + (uint64_t)(c - 2) * v.spc;
        g_runs[g_nruns++] = (struct run){ first, first + v.spc - 1, off, g_nfiles };
        off += v.spc * 512;
    }
    fprintf(stderr, "note hook: \"%s\" (%u bytes) action %d\n", name, f->size, action);
    g_nfiles++;
}

/* In Notes: the menu note. */
static int add_menu(const char *name, const uint8_t *e, void *ctx) {
    (void)ctx;
    if (!(e[11] & 0x18) && !strncasecmp(name, "Bluetooth", 9))
        hook_file(name, e, NOTE_MENU);
    return 0;
}

/* In Notes/.bt: the action notes. */
static int add_action(const char *name, const uint8_t *e, void *ctx) {
    (void)ctx;
    if (e[11] & 0x18) return 0;
    for (size_t i = 0; i < sizeof ACTIONS / sizeof ACTIONS[0]; i++)
        if (!strcasecmp(name, ACTIONS[i].name)) { hook_file(name, e, ACTIONS[i].action); return 0; }
    int n;
    if (sscanf(name, "Device %d.txt", &n) == 1 && n >= 1 && n <= NOTE_DEVICES)
        hook_file(name, e, NOTE_DEVICE + n);
    return 0;
}

void note_hook_init(void (*hit)(int action)) {
    uint8_t s[512];
    g_nruns = g_nfiles = 0;
    g_hit = hit;
    if (sector(0, s) || le16(s + 510) != 0xaa55) return;
    const uint8_t *p = s + 446 + 16;            /* partition 2: the data volume of an iPod disk */
    if (p[4] != 0x0b && p[4] != 0x0c) return;   /* FAT32 only */
    v.base = le32(p + 8);
    if (sector(v.base, s) || le16(s + 11) != 512 || !s[13] || le16(s + 22) != 0) return;
    v.spc = s[13];
    v.fat = v.base + le16(s + 14);
    v.data = v.fat + (uint64_t)s[16] * le32(s + 36);
    v.root = le32(s + 44);
    struct find notes = { "Notes", 0 }, bt = { ".bt", 0 };
    walk(v.root, find_dir, &notes);
    if (!notes.cluster) return;
    walk(notes.cluster, add_menu, NULL);
    walk(notes.cluster, find_dir, &bt);
    if (bt.cluster) walk(bt.cluster, add_action, NULL);
}

static void note_seen(struct file *f);

/* Put Linux's text for file f into the sector at byte offset off of the
 * file, padded with spaces up to the file's size. Without a text the
 * sector stays as on the disk. */
static void fill(const struct file *f, uint32_t off, uint8_t *s) {
    char path[128];
    snprintf(path, sizeof path, NOTE_TEXT_DIR "%s", f->name);
    FILE *t = fopen(path, "rb");
    if (!t) return;
    size_t got = 0;
    if (fseek(t, (long)off, SEEK_SET) == 0) got = fread(s, 1, 512, t);
    fclose(t);
    for (size_t i = got; i < 512; i++) s[i] = off + i < f->size ? ' ' : 0;
}

void note_hook_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    for (int i = 0; i < g_nruns; i++) {
        const struct run *r = &g_runs[i];
        if (lba > r->last || lba + n <= r->first) continue;
        struct file *f = &g_files[r->file];
        for (uint64_t a = lba > r->first ? lba : r->first; a <= r->last && a < lba + n; a++)
            fill(f, r->file_off + (uint32_t)(a - r->first) * 512, buf + (a - lba) * 512);
        note_seen(f);
    }
}

/* Monotonic nanoseconds. */
static uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* The action waiting for its isolation window, and the last action-note read. */
static struct file *g_pending;
static uint64_t g_pending_ns, g_last_action_read_ns;

/* A hooked file was read. The menu note acts at once (a refresh). An action
 * note becomes pending; another action note read close to it cancels it
 * (look-ahead), and note_hook_poll() fires it once the window has passed. */
static void note_seen(struct file *f) {
    uint64_t now = mono_ns();
    if (f->action == NOTE_MENU) {
        time_t t = time(NULL);
        if (g_hit && t - f->last >= ACTION_GAP_S) { f->last = t; g_hit(f->action); }
        return;
    }
    if (g_pending && g_pending != f) g_pending = NULL;          /* two notes: look-ahead */
    else if (!g_pending && g_last_action_read_ns && now - g_last_action_read_ns < ISOLATION_NS) {
        g_last_action_read_ns = now;                            /* still inside a burst */
        return;
    } else {
        g_pending = f;
        g_pending_ns = now;
    }
    g_last_action_read_ns = now;
}

void note_hook_poll(void) {
    if (!g_pending || mono_ns() - g_last_action_read_ns < ISOLATION_NS) return;
    struct file *f = g_pending;
    g_pending = NULL;
    time_t t = time(NULL);
    if (g_hit && t - f->last >= ACTION_GAP_S) { f->last = t; g_hit(f->action); }
}
