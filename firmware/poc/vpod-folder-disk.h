/*
 * vpod-folder-disk.h: choose the folder that backs the vPod FAT32 drive.
 *
 * The Y2 prefers a folder on the MicroSD card, so the guest sees the card's
 * own size and free space and the library is served directly from the folder
 * (vdisk.c) instead of a loop-mounted disk image.  The folder is created at
 * the card root as /media/sd/vPod so the card's OS files and .vpod cache stay
 * out of the guest's volume.  If the card is absent, read-only, or cannot be
 * written, the internal /data/podium/disk folder is used instead.
 *
 * Explicit overrides, in order:
 *   PODIUM_DISK        the caller's own folder (tests and desktop runs)
 *   PODIUM_SD_DISK     a specific folder on the card (e.g. /media/sd itself)
 *   PODIUM_SD_ROOT     card mount point, default /media/sd
 *   PODIUM_INTERNAL_DISK  fallback folder, default /data/podium/disk
 */
#ifndef VPOD_FOLDER_DISK_H
#define VPOD_FOLDER_DISK_H

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define VPOD_SD_ROOT_DEFAULT       "/media/sd"
#define VPOD_SD_DISK_NAME          "vPod"
#define VPOD_INTERNAL_DISK_DEFAULT "/data/podium/disk"

/* Return the selected folder in out (always non-empty for a non-empty buffer).
 * Creates the card folder when the card is writable; never fails the caller. */
static const char *vpod_pick_folder_disk(char *out, size_t n)
{
    const char *explicit = getenv("PODIUM_DISK");
    const char *sd_root = getenv("PODIUM_SD_ROOT");
    const char *sd_disk = getenv("PODIUM_SD_DISK");
    const char *internal = getenv("PODIUM_INTERNAL_DISK");
    char path[1024];
    struct stat st;

    if (n == 0)
        return out;
    if (explicit && *explicit) {
        snprintf(out, n, "%s", explicit);
        return out;
    }
    if (!sd_root || !*sd_root)
        sd_root = VPOD_SD_ROOT_DEFAULT;
    if (!sd_disk || !*sd_disk) {
        snprintf(path, sizeof path, "%s/%s", sd_root, VPOD_SD_DISK_NAME);
        sd_disk = path;
    }
    if (stat(sd_root, &st) == 0 && S_ISDIR(st.st_mode) &&
        access(sd_root, W_OK | X_OK) == 0) {
        if ((mkdir(sd_disk, 0755) == 0 ||
             (stat(sd_disk, &st) == 0 && S_ISDIR(st.st_mode))) &&
            stat(sd_disk, &st) == 0 && S_ISDIR(st.st_mode) &&
            access(sd_disk, W_OK | X_OK) == 0) {
            if (snprintf(out, n, "%s", sd_disk) < (int)n)
                return out;
        }
    }
    if (!internal || !*internal)
        internal = VPOD_INTERNAL_DISK_DEFAULT;
    if (snprintf(out, n, "%s", internal) >= (int)n)
        out[0] = 0;
    return out;
}

#endif
