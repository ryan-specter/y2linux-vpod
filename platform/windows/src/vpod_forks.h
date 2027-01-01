/* Rockbox fork folders: identity, signatures and per-fork backups (C23).
 *
 * The three guests share one drive, each with its own folder: /.rockbox
 * (stock Rockbox 6G), /.rockbox-podbox (PodBox) and /.rockbox-rockpod
 * (RockPod). vPod fingerprints each folder from its own files, backs it up
 * into vPod's data folder, and restores a missing folder from that backup so
 * fork settings survive a swapped or fresh drive and forks never clobber
 * each other (docs/ROCKBOX-FORKS.md). */
#ifndef VPOD_FORKS_H
#define VPOD_FORKS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VPOD_FORK_COUNT 3

/* Folder name on the drive for each fork id (rockbox, podbox, rockpod). */
const char *vpod_forks_folder(const char *fork);

/* Fingerprint one fork folder from its own files. Returns 0 when the folder
 * holds rockbox.ipod, -1 when it is empty/absent. fork gets "rockbox",
 * "podbox" or "rockpod"; evidence is a short human line. */
int vpod_forks_fingerprint(const char *fork_dir, char *fork, size_t fork_cap,
                           char *evidence, size_t ev_cap, int *has_binary);

/* FNV-1a 64-bit signature of the folder's files (relative path, size, mtime,
 * sorted), as 16 hex digits. Returns 0 on success. */
int vpod_forks_signature(const char *dir, char *sig, size_t cap);

/* Copy fork folder src into <backup_root>/<fork>/.rockbox and record
 * backup.json. Skips the copy when the signature is unchanged (unchanged=1).
 * Returns 1 backed up, 0 unchanged, -1 error. */
int vpod_forks_backup(const char *fork, const char *src_dir, const char *backup_root,
                      char *sig_out, size_t sig_cap, int *unchanged);

/* 1 when <backup_root>/<fork>/.rockbox/rockbox.ipod exists. */
int vpod_forks_backup_exists(const char *fork, const char *backup_root);

/* Restore a missing fork folder from its backup (copy; the backup stays).
 * Returns 1 restored, 0 nothing to do, -1 error. */
int vpod_forks_restore(const char *fork, const char *backup_root, const char *dst_dir);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_FORKS_H */
