/* Gaming Extras host helpers for the vPod Windows host.
 *
 * The shared capability is documented in docs/GAMING-EXTRAS.md: the runner
 * turns it on with VPOD_GAMING_EXTRAS=1, takes one command per atomically
 * renamed file ($RUNNER_TMP/gx.cmd) and reports state in gx.state. The pure
 * helpers here build those commands and parse that state; they have no
 * Windows dependency so they run in the portable tests. */
#ifndef VPOD_GAMING_H
#define VPOD_GAMING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int  enabled;
    int  paused;
    char last[64];
    char slots[256];       /* slot list as the runner writes it: comma separated */
    int  rewind_frames;
    int  rewind_bytes;
    int  rewind_span_ms;
    int  capture_us;
    long long guest_us;
} VpodGamingState;

/* Parse one gx.state file. Returns 0 when the text carries an enabled= line
 * (the runner wrote a state), -1 otherwise. */
int vpod_gaming_parse_state(const char *text, VpodGamingState *st);

/* A slot name the runner accepts: a lowercase name of [a-z0-9_-], at most 24. */
int vpod_gaming_valid_slot(const char *slot);

/* One command line: "<seq> <verb> [arg]\n". Returns the length or -1 when the
 * verb is unknown or the slot is not valid. */
int vpod_gaming_cmd(char *buf, size_t cap, unsigned seq, const char *verb, const char *arg);

/* "Paused · 12 s rewind" one-liner for the status strip; "" when idle. */
void vpod_gaming_summary(const VpodGamingState *st, char *buf, size_t cap);

/* Setting default: ON in vPod Play, OFF in regular vPod until enabled. */
int  vpod_gaming_default_on(int play_mode);

/* Persisted setting (gaming_extras=1|0), falling back to the default. */
int  vpod_gaming_setting_get(const char *settings_path, int play_mode);
void vpod_gaming_setting_save(const char *settings_path, int on);

/* Number of slot names in st->slots. */
int  vpod_gaming_slot_count(const VpodGamingState *st);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_GAMING_H */
