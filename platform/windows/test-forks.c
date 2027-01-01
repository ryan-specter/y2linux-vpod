/* Portable check for the Windows host's Rockbox fork folders (C23):
 * identity fingerprint, signature, per-fork backup and restore.
 *   cc -std=gnu99 -Wall -Wextra -Werror -Isrc test-forks.c src/vpod_forks.c */
#include "src/vpod_forks.h"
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

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; vp_mkdir(tmp); *p = '/'; }
    }
    vp_mkdir(tmp);
}

static void put(const char *dir, const char *rel, const char *data) {
    char path[700];
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    char parent[700];
    snprintf(parent, sizeof parent, "%s", path);
    char *slash = strrchr(parent, '/');
    if (slash) { *slash = 0; mkdirs(parent); }
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fwrite(data, 1, strlen(data), f);
    fclose(f);
}

static int exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int main(void) {
    char tmpl[] = "/tmp/vpod-forks-XXXXXX";
    char *root = vpod_test_tmpdir(tmpl);
    if (!root) return 2;
    char drive[400], backup[400];
    snprintf(drive, sizeof drive, "%s/drive", root);
    snprintf(backup, sizeof backup, "%s/data/rockbox", root);
    mkdirs(drive);

    /* Stock Rockbox folder */
    char stock[500], podbox[500], rockpod[500];
    snprintf(stock, sizeof stock, "%s/.rockbox", drive);
    snprintf(podbox, sizeof podbox, "%s/.rockbox-podbox", drive);
    snprintf(rockpod, sizeof rockpod, "%s/.rockbox-rockpod", drive);
    mkdirs(stock);
    put(stock, "rockbox.ipod", "generic stock body");
    put(stock, "config.cfg", "volume: 0\n");
    mkdirs(podbox);
    put(podbox, "rockbox.ipod", "this build is PodBox 3");
    put(podbox, "themes/scrim.cfg", "theme\n");
    mkdirs(rockpod);
    put(rockpod, "rockbox.ipod", "rockpod body");
    put(rockpod, "themes/Themify_2.cfg", "theme\n");

    char fork[32], ev[96];
    int bin = 0;
    check(vpod_forks_fingerprint(stock, fork, sizeof fork, ev, sizeof ev, &bin) == 0 &&
          strcmp(fork, "rockbox") == 0 && bin == 1, "stock Rockbox folder recognised");
    check(vpod_forks_fingerprint(podbox, fork, sizeof fork, ev, sizeof ev, &bin) == 0 &&
          strcmp(fork, "podbox") == 0, "PodBox recognised from its body");
    check(vpod_forks_fingerprint(rockpod, fork, sizeof fork, ev, sizeof ev, &bin) == 0 &&
          strcmp(fork, "rockpod") == 0, "RockPod recognised from its theme marker");
    char empty[500];
    snprintf(empty, sizeof empty, "%s/missing", drive);
    check(vpod_forks_fingerprint(empty, fork, sizeof fork, ev, sizeof ev, &bin) == -1,
          "absent folder is not fingerprinted");
    check(strcmp(vpod_forks_folder("podbox"), ".rockbox-podbox") == 0 &&
          strcmp(vpod_forks_folder("rockpod"), ".rockbox-rockpod") == 0 &&
          strcmp(vpod_forks_folder("rockbox"), ".rockbox") == 0, "fork folder names");
    check(vpod_forks_folder("bogus") == NULL, "unknown fork has no folder");

    /* Signatures change when the folder's own files change. */
    char sig1[32], sig2[32], sig3[32];
    check(vpod_forks_signature(podbox, sig1, sizeof sig1) == 0 && strlen(sig1) == 16, "signature computed");
    check(vpod_forks_signature(podbox, sig2, sizeof sig2) == 0 && strcmp(sig1, sig2) == 0,
          "unchanged folder keeps its signature");
    put(podbox, "config.cfg", "volume: 10\n");
    check(vpod_forks_signature(podbox, sig3, sizeof sig3) == 0 && strcmp(sig1, sig3) != 0,
          "edited folder gets a new signature");

    /* Per-fork backup: copy once, skip when unchanged, copy again after an edit. */
    int unchanged = 0;
    char bsig[32];
    check(vpod_forks_backup("podbox", podbox, backup, bsig, sizeof bsig, &unchanged) == 1 && unchanged == 0,
          "first backup copies the fork folder");
    check(strcmp(bsig, sig3) == 0, "backup records the folder signature");
    check(vpod_forks_backup_exists("podbox", backup) == 1, "backup holds rockbox.ipod");
    check(vpod_forks_backup("podbox", podbox, backup, bsig, sizeof bsig, &unchanged) == 0 && unchanged == 1,
          "unchanged fork folder is not copied again");
    put(podbox, "config.cfg", "volume: 20\nbass: 4\n");
    check(vpod_forks_backup("podbox", podbox, backup, bsig, sizeof bsig, &unchanged) == 1,
          "edited fork folder is backed up again");
    char bf[700];
    snprintf(bf, sizeof bf, "%s/podbox/.rockbox/config.cfg", backup);
    check(exists(bf), "backup carries the fork's settings");
    snprintf(bf, sizeof bf, "%s/podbox/backup.json", backup);
    char meta[256] = "";
    FILE *mf = fopen(bf, "rb");
    if (mf) { size_t n = fread(meta, 1, sizeof meta - 1, mf); meta[n] = 0; fclose(mf); }
    check(strstr(meta, "signature=") != NULL && strstr(meta, "fork=podbox") != NULL,
          "backup.json records fork and signature");

    /* Backups never clobber another fork. */
    check(vpod_forks_backup("rockpod", rockpod, backup, bsig, sizeof bsig, &unchanged) == 1,
          "second fork backed up beside the first");
    check(vpod_forks_backup_exists("podbox", backup) == 1 && vpod_forks_backup_exists("rockpod", backup) == 1,
          "both forks' backups coexist");

    /* A missing fork folder is restored from its backup; the backup stays. */
    char fresh[500];
    snprintf(fresh, sizeof fresh, "%s/fresh/.rockbox-podbox", root);
    check(vpod_forks_restore("podbox", backup, fresh) == 1, "missing folder restored from backup");
    char rf[700];
    snprintf(rf, sizeof rf, "%s/config.cfg", fresh);
    check(exists(rf), "restored folder carries the settings");
    check(vpod_forks_backup_exists("podbox", backup) == 1, "restore keeps the backup");
    check(vpod_forks_restore("podbox", backup, fresh) == 0, "existing folder is left alone");
    char never[500];
    snprintf(never, sizeof never, "%s/never/.rockbox", root);
    check(vpod_forks_restore("rockbox", backup, never) == 0, "nothing to restore is a no-op");
    check(vpod_forks_backup_exists("rockbox", backup) == 0, "no backup reported for an unbacked fork");

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) fprintf(stderr, "note: cleanup of %s failed\n", root);

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("test-forks: PASS (fingerprint, signature, backup, per-fork isolation, restore)\n");
    return 0;
}
