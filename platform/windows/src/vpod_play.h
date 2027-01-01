/* Portable vPod Play game metadata helpers for the Windows host.
 *
 * Reads an installed game bundle (Manifest.plist + iTunesMetaData +
 * iTunesArtwork) and the repository's extracted metadata.json sidecar. The
 * pure functions have no Windows dependency so they can be unit-tested on
 * any host. */
#ifndef VPOD_PLAY_H
#define VPOD_PLAY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VPOD_PLAY_MAX_GAMES 64

typedef struct {
    char id[48];
    char name[128];
    char version[32];
    char developer[128];
    char released[24];
    char description[384];
    char icon[600];
} VpodPlayGame;

/* Read one bundle directory (Manifest.plist, iTunesMetaData, iTunesArtwork).
 * Returns 0 when a readable Manifest.plist was found, -1 otherwise. */
int vpod_play_read_bundle(const char *bundle_dir, const char *id, VpodPlayGame *game);

/* Fill missing/extra fields from games/clickwheel-games/metadata.json. */
void vpod_play_enrich(VpodPlayGame *games, int count, const char *metadata_json_path);

/* True when path names a non-empty readable regular file. */
int vpod_play_file_ok(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_PLAY_H */
