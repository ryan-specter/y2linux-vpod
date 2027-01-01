/* vPod Windows engine: the shared Classic runner, audio, input and host
 * services behind a small C ABI, so the WinUI 3 shell (platform/windows/winui)
 * is a native XAML front-end and the Win32 host keeps working beside it.
 * The engine never draws: it hands the shell the guest's 320x240 RGB565
 * frames converted to BGRA, unchanged in content and order. */
#ifndef VPOD_ENGINE_H
#define VPOD_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#define VPOD_ENGINE_API __declspec(dllexport)
#else
#define VPOD_ENGINE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VPOD_PANEL_W 320
#define VPOD_PANEL_H 240

typedef struct VpodEngine VpodEngine;

typedef struct {
    int  running;
    int  store_build;
    int  system;                /* 0 Reprise, 2 Rockbox, 3 PodBox, 4 RockPod */
    char system_label[64];
    int  hold;
    int  accurate;
    int  repriseos;
    int  play_mode;
    int  play_running;
    int  play_launched;
    int  play_expose;
    char play_status[128];
    int  backlight;
    int  playing;
    int  has_track;
    char title[128], artist[128], album[128];
    int  battery_present, battery_percent, battery_charging, battery_passthrough;
    int  gaming_enabled, gaming_valid, gaming_paused;
    int  rewind_frames, rewind_span_ms;
    char gaming_summary[96];
    int  install_active, install_phase, install_pct;
    char install_label[200], install_error[256];
    int  volume_pct, muted;
    int  media_ready;
} VpodEngineStatus;

VPOD_ENGINE_API VpodEngine *vpod_engine_create(void);
VPOD_ENGINE_API void vpod_engine_destroy(VpodEngine *e);

/* Start (or restart) the guest with the current options. 0 on success. */
VPOD_ENGINE_API int  vpod_engine_start(VpodEngine *e);
VPOD_ENGINE_API void vpod_engine_stop(VpodEngine *e);

/* Heartbeat the shell calls a few times a second: battery, gx.state, Play
 * status, install progress. */
VPOD_ENGINE_API void vpod_engine_pump(VpodEngine *e);

/* Copy the guest's latest 320x240 frame (BGRA, VPOD_PANEL_W * VPOD_PANEL_H
 * words) into bgra and the frame sequence into *seq. Returns 1 once a guest
 * frame has been drawn, 0 before the first frame. */
VPOD_ENGINE_API int  vpod_engine_grab(VpodEngine *e, uint32_t *bgra, uint32_t *seq);

/* Raw shared key bytes (W/A/S/D/Enter/... map to 'q','e','\n',... in the shell). */
VPOD_ENGINE_API void vpod_engine_key(VpodEngine *e, int byte);
/* Click Wheel button: 1 Menu, 2 Next, 3 Play, 4 Prev, 5 Select (press+release). */
VPOD_ENGINE_API void vpod_engine_sector(VpodEngine *e, int sector);
/* Capacitive wheel absolute finger position 0..119 ("@xx"). */
VPOD_ENGINE_API void vpod_engine_touch(VpodEngine *e, int pos);
VPOD_ENGINE_API void vpod_engine_touch_lift(VpodEngine *e);

VPOD_ENGINE_API void vpod_engine_status(VpodEngine *e, VpodEngineStatus *out);

/* Options: "hold", "accurate", "repriseos", "gaming_extras", "play_mode",
 * "play_expose", "volume" (0..100), "muted", "battery_passthrough", "system"
 * (0..4). value == NULL queries the current value. Returns the resulting value
 * (or -1 when the key is unknown). Changing a boot option restarts the guest. */
VPOD_ENGINE_API int  vpod_engine_option(VpodEngine *e, const char *key, const char *value);

/* Gaming Extras command (pause, resume, save/load/delete <slot>, rewind on/off/back/fwd). */
VPOD_ENGINE_API int  vpod_engine_gaming(VpodEngine *e, const char *verb, const char *arg);

/* Installed games: one line per game, tab separated:
 * id \t name \t version \t developer \t released \t description */
VPOD_ENGINE_API int  vpod_engine_play_list(VpodEngine *e, char *out, size_t cap);
VPOD_ENGINE_API int  vpod_engine_play_launch(VpodEngine *e, const char *id);
VPOD_ENGINE_API int  vpod_engine_play_shelf(VpodEngine *e);

/* Get More catalog: vpod-install-ctl --list all TSV (kind id name version bytes state). */
VPOD_ENGINE_API int  vpod_engine_catalog(VpodEngine *e, char *out, size_t cap);
/* job: 1 catalog change, 2 install from file, 3 update all. Runs on a worker
 * thread; poll vpod_engine_status for install_phase / install_pct / error.
 * On success the engine restarts the guest when it was running. */
VPOD_ENGINE_API int  vpod_engine_install(VpodEngine *e, int job, const char *kind,
                                         const char *id, int remove,
                                         const char *name, const char *path);
/* Dismiss a finished install card (DONE / FAILED -> IDLE). */
VPOD_ENGINE_API void vpod_engine_install_ack(VpodEngine *e);

/* Storage location (C20): the folder becomes the drive (.vpod-store metadata),
 * saved to settings and applied by restarting the guest. "" returns to the
 * app-owned default folder. */
VPOD_ENGINE_API int  vpod_engine_set_storage(VpodEngine *e, const char *location);
VPOD_ENGINE_API int  vpod_engine_storage(VpodEngine *e, char *out, size_t cap);

/* Update the RepriseOS body and the vPod extensions (vpod-install-ctl
 * --update-reprise, C22). Same progress/phase reporting as an install. */
VPOD_ENGINE_API int  vpod_engine_update_reprise(VpodEngine *e);

/* Media surface command (VPOD_MEDIA_* from vpod_media.h). */
VPOD_ENGINE_API int  vpod_engine_media_key(VpodEngine *e, int command);
/* Attach the System Media Transport Controls to the shell's window. */
VPOD_ENGINE_API int  vpod_engine_smtc_init(VpodEngine *e, void *hwnd);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_ENGINE_H */
