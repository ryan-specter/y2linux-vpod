/* Folder-to-iTunesDB sync and virtual disk image mount helpers for Windows. */
#ifndef VPOD_SYNC_H
#define VPOD_SYNC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mount or dismount a raw/VHD virtual disk image via PowerShell Storage cmdlets. */
int vpod_sync_mount_image(const char *image_path, char *out_drive, size_t out_cap);
int vpod_sync_unmount_image(const char *image_path);

/* Sync audio files from src_folder into iPod_Control/Music and update iTunesDB
 * via tools/itunesdb-add-track.py while preserving existing database records. */
int vpod_sync_folder(const char *src_folder, const char *mount_root, const char *tools_dir);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_SYNC_H */
