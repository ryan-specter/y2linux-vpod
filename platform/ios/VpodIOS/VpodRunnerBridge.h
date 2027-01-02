/* In-process C bridge for running the shared vPod Classic runner inside an
 * iOS host process (compiled with -Dmain=vpod_runner_main -DVPOD_IN_PROCESS).
 *
 * Keys flow to the runner over a stdin pipe. With the real runner
 * (-DVPOD_IN_PROCESS, set by build.sh) frames, events and PCM are handed over
 * in memory. Without that define they use FRAMES_FIFO and stdout, which is
 * what the stub runner of test-ios-model.sh speaks.
 */
#ifndef VPOD_RUNNER_BRIDGE_H
#define VPOD_RUNNER_BRIDGE_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VPOD_IOS_FRAME_WIDTH   320u
#define VPOD_IOS_FRAME_HEIGHT  240u
#define VPOD_IOS_FRAME_BYTES   153600u
#define VPOD_IOS_FRAME_MAGIC   0x31465049u /* "IPF1" */
#define VPOD_IOS_EVENT_MAGIC   0x31455049u /* "IPE1" */
#define VPOD_IOS_HEADER_BYTES  16u

/* Entry point of firmware/runner/main.c when built with -Dmain=vpod_runner_main. */
extern int vpod_runner_main(int argc, char **argv);

typedef struct {
    uint16_t kind;
    uint32_t value;
} vpod_ios_event_t;

typedef struct {
    const char *body_path;          /* firmware body image (required) */
    const char *drive_path;         /* folder drive or disk image (required) */
    const char *firmware_part_path; /* optional VDISK_FIRMWARE path for folder mode */
    const char *tmp_dir;            /* writable temp dir for frames.fifo (required) */
    const char *emu_mode;           /* "performance" (default) or "accurate" */
    int is_folder_drive;            /* 1 = VDISK folder mode, 0 = argv[2] image + DISK_WRITE=1 */
    int jit_entitled;               /* 0 sets VPOD_NO_JIT=1 for W^X-safe interpreter mode */
    int gaming_extras;              /* 1 enables save states, pause and rewind */
    const char *gaming_dir;         /* persistent per-guest save-state slot folder */
    const char *gaming_game;        /* guest tag for save-state slots */
} vpod_ios_config_t;

/* Starts vpod_runner_main on a background pthread. Returns 0 on success, -1 on error.
 * After a run ended, a new start boots a fresh guest. */
int vpod_ios_start(const vpod_ios_config_t *cfg);

/* Returns 1 while the runner thread is active, 0 otherwise. */
int vpod_ios_is_running(void);

/* Host battery passthrough: point the runner at a host-written power file
 * (PODIUM_POWER_JSON, the battery object in docs/BATTERY-PASSTHROUGH.md).
 * Call before vpod_ios_start and again if the path changes; the runner polls
 * the file while it runs. */
void vpod_ios_set_host_power(const char *power_json_path);

/* Writes raw key bytes (e.g. @xx, &, q/e, \n/0, M/m, P/p) to runner stdin. */
ssize_t vpod_ios_send_keys(const uint8_t *bytes, size_t len);

/* Non-blocking poll of the frame stream. With the real runner only the newest
 * frame is kept, and waiting events come before it.
 * Returns:
 *   1  decoded an IPF1 frame into rgb565_out (with out_w, out_h, out_seq)
 *   2  decoded an IPE1 event into out_event
 *   0  no complete message ready yet
 *  -1  error
 */
int vpod_ios_poll_frame(uint8_t *rgb565_out, size_t rgb565_cap,
                        uint16_t *out_w, uint16_t *out_h, uint32_t *out_seq,
                        vpod_ios_event_t *out_event);

/* Non-blocking read of stereo 16-bit LE PCM. The sample rate is 44100 Hz until
 * an event of kind 5 names another. Returns bytes read (>= 0) or -1 on error. */
ssize_t vpod_ios_read_pcm(uint8_t *pcm_out, size_t max_bytes);

/* Closes stdin to signal shutdown, joins runner thread, restores stdio, cleans
 * up pipes/FIFO, and returns vpod_runner_main's exit code (0 stopped, 75 the
 * guest asked for a reset: start again). Waits at most 5 s; -1 means the
 * runner is still busy and a later call may finish the stop. */
int vpod_ios_stop(void);

/* Prepares the app-owned folder drive drive_dir for body_name ("reprise.bin",
 * "osos.bin", "rockbox.bin") from the files staged in bundle_dir. Seeds
 * Preferences, installs the RepriseOS body and extensions or the .rockbox
 * tree. Existing user files stay. Returns 0, or -1 on error or while a guest runs. */
int vpod_ios_prepare_drive(const char *bundle_dir, const char *drive_dir, const char *body_name);

/* Builds a RepriseOS body in-process from a release recipe, data blob and the
 * decrypted iPod Classic 2.0.5 OS image. Returns 0 on success, -1 on any
 * recipe, checksum or output check failure. Never terminates the app. */
int vpod_ios_assemble(const char *recipe_path, const char *data_path,
                      const char *osos_path, const char *out_path);

/* Copies the audio files under src_dir into drive_dir and rebuilds its signed
 * iTunesDB. src_dir is left unchanged. Only while no guest runs. Blocks; call
 * off the main thread. Takes .mp3, .m4a, .m4b, .wav, .m4v and .mp4. Returns 0,
 * or -1 on error, while a guest runs, in a build without the library builder,
 * or when src_dir holds audio in another format (aac, aif, aiff, flac, ogg,
 * opus); the supported files are imported even then. */
int vpod_ios_import_tracks(const char *drive_dir, const char *src_dir);

/* ---- Calendars (.ics) bridge: shared firmware/poc/vpod-calendar.c ---- */

/* Start an iCalendar builder; NULL when out of memory. */
void *vpod_ios_ics_begin(void);
/* Add a VEVENT; start/end are UTC epoch seconds, all_day 1 writes DATE values. */
int vpod_ios_ics_add(void *builder, const char *uid, const char *summary,
                     const char *location, const char *description,
                     long long start, long long end, int all_day);
/* Validate and write builder to <drive_dir>/Calendars/<name>. Returns 0 or -1. */
int vpod_ios_ics_save(void *builder, const char *drive_dir, const char *name);
void vpod_ios_ics_free(void *builder);
/* Validate and copy source_path into <drive_dir>/Calendars/<file>.ics. */
int vpod_ios_calendar_import(const char *drive_dir, const char *source_path,
                             char *saved_name, size_t saved_cap);
/* Last calendar error sentence, or an empty string. */
const char *vpod_ios_calendar_error(void);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_RUNNER_BRIDGE_H */
