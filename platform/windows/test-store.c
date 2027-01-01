/* test-store.c: the .vpod-store contract helpers in vpod-store.h as the
 * Windows host uses them (claim, reuse, refusal, preservation, location).
 * Standalone Win32 C; needs only the CRT. Exit 0 = pass. The symlink
 * refusal case is covered on POSIX hosts (making a link needs a privilege
 * here); the reparse-point refusal itself is the header's
 * FILE_ATTRIBUTE_REPARSE_POINT check. */
#include "../../firmware/runner/vpod-store.h"
#include <stdio.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } \
} while (0)

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "FAIL: cannot write %s\n", path); fails++; return; }
    fputs(text, f);
    fclose(f);
}

static int file_has(const char *path, const char *text) {
    char buf[256] = "";
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n == strlen(text) && memcmp(buf, text, n) == 0;
}

static void make_dir(const char *path) {
    if (store_mkdir(path) != 0 && errno != EEXIST) {
        fprintf(stderr, "FAIL: mkdir %s: %s\n", path, strerror(errno));
        fails++;
    }
}

int main(void) {
    char tmp[MAX_PATH];
    if (!GetTempPathA(sizeof tmp, tmp)) return 2;
    char root[STORE_PATH], path[STORE_PATH], drive[STORE_PATH], loc[STORE_PATH];
    for (int attempt = 0; attempt < 64; attempt++) {
        snprintf(root, sizeof root, "%svpod-store-test-%ld", tmp, (long)GetCurrentProcessId());
        if (store_mkdir(root) == 0) break;
        if (errno != EEXIST) return 2;
        snprintf(root, sizeof root, "%svpod-store-test-%ld-%d", tmp, (long)GetCurrentProcessId(), attempt);
        if (store_mkdir(root) == 0) break;
    }
    if (!store_is_dir(root)) { fprintf(stderr, "FAIL: no temp dir\n"); return 2; }

    /* Foreign files a user already keeps there. */
    snprintf(path, sizeof path, "%s/notes.txt", root);
    write_file(path, "owner's notes\n");
    snprintf(path, sizeof path, "%s/Music", root);
    make_dir(path);
    snprintf(path, sizeof path, "%s/Music/song.mp3", root);
    write_file(path, "ID3 fake mp3 bytes\n");

    /* 1. Fresh claim marks .vpod-store and uses the location itself as the
     * drive (no nested drive folder). */
    CHECK(store_claim(root, drive, sizeof drive) == 0, "fresh claim");
    snprintf(path, sizeof path, "%s/.vpod-store/vpod-owned", root);
    CHECK(file_has(path, "vpod-store 1\n"), "marker is exactly vpod-store 1 newline");
    CHECK(!stricmp(drive, root), "drive path is the chosen location");
    snprintf(path, sizeof path, "%s/.vpod-store/drive", root);
    CHECK(!store_is_dir(path), "no nested .vpod-store/drive was made");

    /* 2. Claim again reuses the same store and drive. */
    char drive2[STORE_PATH];
    CHECK(store_claim(root, drive2, sizeof drive2) == 0, "reuse claim");
    CHECK(!strcmp(drive, drive2), "reused drive path identical");

    /* 3. The guest (or a host seed) writes only inside drive; foreign files
     * keep their bytes, names and modification times. */
    struct stat notes_before, song_before;
    snprintf(path, sizeof path, "%s/notes.txt", root);
    store_lstat(path, &notes_before);
    snprintf(path, sizeof path, "%s/Music/song.mp3", root);
    store_lstat(path, &song_before);
    snprintf(path, sizeof path, "%s/iPod_Control", drive);
    make_dir(path);
    snprintf(path, sizeof path, "%s/iPod_Control/Music", drive);
    make_dir(path);
    snprintf(path, sizeof path, "%s/iPod_Control/guest.txt", drive);
    write_file(path, "guest wrote this\n");
    snprintf(path, sizeof path, "%s/notes.txt", root);
    struct stat notes_after;
    store_lstat(path, &notes_after);
    snprintf(path, sizeof path, "%s/Music/song.mp3", root);
    struct stat song_after;
    store_lstat(path, &song_after);
    CHECK(notes_before.st_size == notes_after.st_size &&
          notes_before.st_mtime == notes_after.st_mtime, "foreign file untouched");
    CHECK(song_before.st_size == song_after.st_size &&
          song_before.st_mtime == song_after.st_mtime, "foreign media untouched");
    snprintf(path, sizeof path, "%s/Music/song.mp3", root);
    CHECK(file_has(path, "ID3 fake mp3 bytes\n"), "foreign media bytes intact");

    /* 4. A .vpod-store that vPod did not make is refused, untouched. */
    char bad[STORE_PATH];
    snprintf(bad, sizeof bad, "%s-bad", root);
    make_dir(bad);
    snprintf(path, sizeof path, "%s/.vpod-store", bad);
    make_dir(path);
    snprintf(path, sizeof path, "%s/.vpod-store/secret", bad);
    write_file(path, "not vPod's\n");
    errno = 0;
    CHECK(store_claim(bad, drive2, sizeof drive2) == -1 && errno == EEXIST,
          "unowned .vpod-store refused with EEXIST");
    snprintf(path, sizeof path, "%s/.vpod-store/vpod-owned", bad);
    CHECK(access(path, F_OK) != 0, "refused claim wrote no marker");
    snprintf(path, sizeof path, "%s/.vpod-store/secret", bad);
    CHECK(file_has(path, "not vPod's\n"), "refused store contents untouched");

    /* 5. store_location recovers the location from a store drive, refuses a
     * store-shaped path that is not vPod's, and passes other folders by. */
    CHECK(store_location(drive, loc, sizeof loc) == 1 && !stricmp(loc, root),
          "store_location recovers the location");
    snprintf(path, sizeof path, "%s/.vpod-store/drive", bad);
    CHECK(store_location(path, loc, sizeof loc) == -1, "unowned store drive refused");
    snprintf(path, sizeof path, "%s/Music", root);
    CHECK(store_location(path, loc, sizeof loc) == 0, "plain folder is not a store drive");

    /* 5b. Legacy installs with a nested .vpod-store/drive stay supported. */
    char legacy[STORE_PATH];
    snprintf(legacy, sizeof legacy, "%s-legacy", root);
    make_dir(legacy);
    snprintf(path, sizeof path, "%s/.vpod-store", legacy);
    make_dir(path);
    snprintf(path, sizeof path, "%s/.vpod-store/vpod-owned", legacy);
    write_file(path, "vpod-store 1\n");
    snprintf(path, sizeof path, "%s/.vpod-store/drive", legacy);
    make_dir(path);
    char old_drive[STORE_PATH];
    CHECK(store_claim(legacy, old_drive, sizeof old_drive) == 0 &&
          !stricmp(old_drive, path), "legacy claim returns nested drive");
    CHECK(store_location(old_drive, loc, sizeof loc) == 1 && !stricmp(loc, legacy),
          "legacy store_location recovers location");

    /* 6. Name and skip rules the bounded scan relies on. */
    CHECK(store_media("a.MP3") && store_media("b.m4a") && !store_media("c.txt"),
          "media endings");
    CHECK(!store_name_ok("a:b") && store_name_ok("song one.mp3"),
          "FAT-safe names accepted, FAT-unsafe refused");
    CHECK(store_skip_dir("System Volume Information", 3) &&
          store_skip_dir("Windows", 0) && !store_skip_dir("Windows", 1),
          "system folders skipped at the top level");

    /* 7. A location that is not there at all (card pulled, folder deleted)
     * refuses with ENOENT — the host's recovery-dialog case — and creates
     * nothing anywhere. */
    char gone[STORE_PATH];
    snprintf(gone, sizeof gone, "%s-gone", root);
    errno = 0;
    CHECK(store_claim(gone, drive2, sizeof drive2) == -1 && errno == ENOENT,
          "missing location refused with ENOENT");
    CHECK(access(gone, F_OK) != 0, "missing claim created nothing");

    printf("test-store: ok (%d checks failed)\n", fails);
    return fails ? 1 : 0;
}
