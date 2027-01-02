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

/* RepriseOS USB Debug on by default for Play (C15): the two setting records
 * the usb-debug extension reads from its own setting store. "0003" is
 * Debugging on, "0002" is Disk Mode off; each record is
 * {type=1 bool, bytes=4} + a little-endian int32 (docs/PLAY-NO-GUI.md). */
void vpod_play_usbdebug_settings(unsigned char debug_on[6], unsigned char diskmode_off[6]);

/* The play-launcher extension's status file ($drive/Reprise/Data/Extensions/
 * play-launcher/status): the guest reports a game exit from its
 * ResetAfterGame hook, which is the host's signal to return to the shelf. */
int vpod_play_status_exit(const char *text);
/* True once the extension reached the launch row ("v7 launch row N"). */
int vpod_play_status_launched(const char *text);
/* Human status for the shelf while a game is starting ("Launching Doom…"). */
void vpod_play_status_line(const char *text, char *buf, size_t cap);

/* Store builds present Doom as Freedoom (docs/BUNDLING.md). */
const char *vpod_play_display_name(const char *name, int store_build);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_PLAY_H */
