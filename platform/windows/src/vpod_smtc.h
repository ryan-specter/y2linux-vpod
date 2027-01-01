/* System Media Transport Controls (SMTC) and media keys for the vPod Windows host.
 *
 * Publishes the guest's Now Playing state (title / artist / album / playing)
 * to the Windows media overlay and turns its transport buttons (and, when
 * SMTC is unavailable, the keyboard media keys) into the shared media command
 * codes from vpod_media.h. */
#ifndef VPOD_SMTC_H
#define VPOD_SMTC_H

#ifdef __cplusplus
extern "C" {
#endif

/* Receives a VPOD_MEDIA_* command from the OS media surface. */
typedef void (*VpodMediaKeyCallback)(int command, void *user);

#ifdef _WIN32

/* Returns 0 when the media surface is live (SMTC or media-key hotkeys). */
int  vpod_smtc_init(void *hwnd, VpodMediaKeyCallback cb, void *user);
void vpod_smtc_shutdown(void);
int  vpod_smtc_ready(void);
void vpod_smtc_set_playing(int playing);
void vpod_smtc_set_metadata(const char *title, const char *artist, const char *album);
void vpod_smtc_clear(void);
/* WM_HOTKEY id -> VPOD_MEDIA_* command, 0 when it is not a media hotkey. */
int  vpod_smtc_hotkey_command(unsigned id);

#else

static inline int  vpod_smtc_init(void *h, VpodMediaKeyCallback c, void *u) { (void)h; (void)c; (void)u; return -1; }
static inline void vpod_smtc_shutdown(void) {}
static inline int  vpod_smtc_ready(void) { return 0; }
static inline void vpod_smtc_set_playing(int p) { (void)p; }
static inline void vpod_smtc_set_metadata(const char *t, const char *a, const char *b) { (void)t; (void)a; (void)b; }
static inline void vpod_smtc_clear(void) {}
static inline int  vpod_smtc_hotkey_command(unsigned id) { (void)id; return 0; }

#endif

#ifdef __cplusplus
}
#endif

#endif /* VPOD_SMTC_H */
