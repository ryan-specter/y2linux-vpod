/* Host test for vpod-folder-disk.h: explicit override, SD-root preference,
 * and safe internal fallback. No player or card needed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "vpod-folder-disk.h"

static int exists_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int main(void)
{
    char tmpl[] = "/tmp/vpod-folder-disk-XXXXXX";
    char *tmp = mkdtemp(tmpl);
    char sd[512], internal[512], out[1024], want[1024];
    assert(tmp);

    snprintf(sd, sizeof sd, "%s/card", tmp);
    snprintf(internal, sizeof internal, "%s/data", tmp);
    assert(mkdir(sd, 0755) == 0);

    setenv("PODIUM_SD_ROOT", sd, 1);
    setenv("PODIUM_INTERNAL_DISK", internal, 1);
    unsetenv("PODIUM_DISK");
    unsetenv("PODIUM_SD_DISK");

    /* SD is writable: choose the root-level vPod folder and create it. */
    assert(vpod_pick_folder_disk(out, sizeof out) == out);
    snprintf(want, sizeof want, "%s/vPod", sd);
    assert(strcmp(out, want) == 0);
    assert(exists_dir(want));

    /* An explicit folder override always wins. */
    setenv("PODIUM_DISK", "/tmp/my-vpod-drive", 1);
    vpod_pick_folder_disk(out, sizeof out);
    assert(strcmp(out, "/tmp/my-vpod-drive") == 0);
    unsetenv("PODIUM_DISK");

    /* A specific card folder overrides the default name. */
    setenv("PODIUM_SD_DISK", sd, 1);
    vpod_pick_folder_disk(out, sizeof out);
    assert(strcmp(out, sd) == 0);
    unsetenv("PODIUM_SD_DISK");

    /* Missing card: fall back to internal storage. */
    snprintf(sd, sizeof sd, "%s/no-card", tmp);
    setenv("PODIUM_SD_ROOT", sd, 1);
    vpod_pick_folder_disk(out, sizeof out);
    assert(strcmp(out, internal) == 0);

    /* Card path exists as a regular file: also fall back. */
    snprintf(sd, sizeof sd, "%s/not-a-dir", tmp);
    FILE *f = fopen(sd, "w");
    assert(f);
    fclose(f);
    setenv("PODIUM_SD_ROOT", sd, 1);
    vpod_pick_folder_disk(out, sizeof out);
    assert(strcmp(out, internal) == 0);

    printf("test-folder-disk: PASS\n");
    return 0;
}
