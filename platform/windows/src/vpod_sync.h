/* Folder-to-iTunesDB sync and virtual disk image mount helpers for Windows. */
#ifndef VPOD_SYNC_H
#define VPOD_SYNC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Escape single quotes for PowerShell '...' literals and reject control chars.
 * Returns 0 on success, -1 on invalid input or buffer overflow. */
int vpod_sync_escape_ps_single(const char *in, char *out, size_t cap);

/* Return 1 when s is a non-empty argument free of control chars and shell metachars. */
int vpod_sync_is_safe_arg(const char *s);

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
