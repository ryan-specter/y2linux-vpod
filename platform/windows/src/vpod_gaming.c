/* Gaming Extras host helpers for the vPod Windows host (docs/GAMING-EXTRAS.md). */
#include "vpod_gaming.h"
#include "vpod_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int gx_atoi(const char *s) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    return atoi(s);
}

int vpod_gaming_parse_state(const char *text, VpodGamingState *st) {
    if (!st) return -1;
    memset(st, 0, sizeof *st);
    if (!text) return -1;
    int saw_enabled = 0;
    const char *p = text;
    while (*p) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 0 && len < 400) {
            char line[512];
            memcpy(line, p, len);
            line[len] = '\0';
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *k = line, *v = eq + 1;
                if (strcmp(k, "enabled") == 0) { st->enabled = gx_atoi(v); saw_enabled = 1; }
                else if (strcmp(k, "paused") == 0) st->paused = gx_atoi(v);
                else if (strcmp(k, "last") == 0) snprintf(st->last, sizeof st->last, "%s", v);
                else if (strcmp(k, "slots") == 0) snprintf(st->slots, sizeof st->slots, "%s", v);
                else if (strcmp(k, "rewind_frames") == 0) st->rewind_frames = gx_atoi(v);
                else if (strcmp(k, "rewind_bytes") == 0) st->rewind_bytes = gx_atoi(v);
                else if (strcmp(k, "rewind_span_ms") == 0) st->rewind_span_ms = gx_atoi(v);
                else if (strcmp(k, "capture_us") == 0) st->capture_us = gx_atoi(v);
                else if (strcmp(k, "guest_us") == 0) st->guest_us = atoll(v);
            }
        }
        if (!eol) break;
        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }
    return saw_enabled ? 0 : -1;
}

int vpod_gaming_valid_slot(const char *slot) {
    if (!slot || !*slot) return 0;
    size_t n = 0;
    for (const char *p = slot; *p; p++, n++) {
        if (n >= 24) return 0;
        unsigned char c = (unsigned char)*p;
        int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return n > 0;
}

int vpod_gaming_cmd(char *buf, size_t cap, unsigned seq, const char *verb, const char *arg) {
    if (!buf || cap == 0 || !verb) return -1;
    static const char *const verbs[] = {
        "pause", "resume", "save", "load", "delete", "rewind", NULL
    };
    int known = 0;
    for (int i = 0; verbs[i]; i++)
        if (strcmp(verb, verbs[i]) == 0) { known = 1; break; }
    if (!known) return -1;
    int wants_arg = strcmp(verb, "save") == 0 || strcmp(verb, "load") == 0 ||
                    strcmp(verb, "delete") == 0 || strcmp(verb, "rewind") == 0;
    if (wants_arg) {
        if (!arg || !*arg) return -1;
        if (strcmp(verb, "rewind") == 0) {
            if (strcmp(arg, "on") && strcmp(arg, "off") && strcmp(arg, "back") && strcmp(arg, "fwd"))
                return -1;
        } else if (!vpod_gaming_valid_slot(arg)) {
            return -1;
        }
    }
    int n;
    if (wants_arg)
        n = snprintf(buf, cap, "%u %s %s\n", seq, verb, arg);
    else
        n = snprintf(buf, cap, "%u %s\n", seq, verb);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

int vpod_gaming_slot_count(const VpodGamingState *st) {
    if (!st || !st->slots[0]) return 0;
    int n = 1;
    for (const char *p = st->slots; *p; p++)
        if (*p == ',') n++;
    return n;
}

void vpod_gaming_summary(const VpodGamingState *st, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (!st) return;
    char parts[128];
    parts[0] = '\0';
    size_t used = 0;
    if (st->paused) {
        int n = snprintf(parts, sizeof parts, "Paused");
        if (n > 0) used = (size_t)n;
    }
    if (st->rewind_frames > 0) {
        double secs = (double)st->rewind_span_ms / 1000.0;
        snprintf(parts + used, sizeof parts - used, "%s%.0fs rewind",
                 used ? " \xC2\xB7 " : "", secs);
    }
    snprintf(buf, cap, "%s", parts);
}

int vpod_gaming_default_on(int play_mode) { return play_mode ? 1 : 0; }

int vpod_gaming_setting_get(const char *settings_path, int play_mode) {
    int def = vpod_gaming_default_on(play_mode);
    if (!settings_path || !*settings_path) return def;
    return vpod_settings_get_int(settings_path, "gaming_extras", def) ? 1 : 0;
}

void vpod_gaming_setting_save(const char *settings_path, int on) {
    if (!settings_path || !*settings_path) return;
    vpod_settings_set_bool(settings_path, "gaming_extras", on ? 1 : 0);
}
