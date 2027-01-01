/* Numeric install progress helpers for the vPod Windows host (C12). */
#include "vpod_install.h"
#include <stdio.h>

int vpod_install_percent(int phase, long long have_bytes, long long total_bytes, int elapsed_ms) {
    switch (phase) {
    case VPOD_INSTALL_STAGING: {
        if (total_bytes > 0 && have_bytes > 0) {
            long long pct = (have_bytes * 65) / total_bytes;
            if (pct > 65) pct = 65;
            return 5 + (int)pct;
        }
        int step = elapsed_ms / 400;
        if (step > 55) step = 55;
        return 5 + step;
    }
    case VPOD_INSTALL_STAGED:
        return 72;
    case VPOD_INSTALL_APPLYING: {
        int step = 75 + elapsed_ms / 250;
        if (step > 90) step = 90;
        return step;
    }
    case VPOD_INSTALL_RESTARTING:
        return 95;
    case VPOD_INSTALL_DONE:
        return 100;
    case VPOD_INSTALL_FAILED:
        return -1;
    default:
        return 0;
    }
}

void vpod_install_label(int phase, const char *subject, int remove, int percent,
                        char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    const char *verb = remove ? "Removing" : "Installing";
    const char *stage = "";
    switch (phase) {
    case VPOD_INSTALL_STAGING:    stage = remove ? "Preparing" : "Downloading"; break;
    case VPOD_INSTALL_STAGED:     stage = "Verifying"; break;
    case VPOD_INSTALL_APPLYING:   stage = remove ? "Removing" : "Installing"; break;
    case VPOD_INSTALL_RESTARTING: stage = "Restarting vPod"; break;
    case VPOD_INSTALL_DONE:       stage = remove ? "Removed" : "Installed"; break;
    case VPOD_INSTALL_FAILED:     stage = "Failed"; break;
    default: stage = ""; break;
    }
    if (phase == VPOD_INSTALL_DONE || phase == VPOD_INSTALL_FAILED) {
        snprintf(buf, cap, "%s %s", stage, subject && *subject ? subject : "");
    } else if (phase == VPOD_INSTALL_RESTARTING) {
        snprintf(buf, cap, "%s \xE2\x80\x94 %d%%", stage, percent);
    } else if (percent >= 0) {
        snprintf(buf, cap, "%s %s \xE2\x80\x94 %s %d%%", verb, subject && *subject ? subject : "",
                 stage, percent);
    } else {
        snprintf(buf, cap, "%s %s", verb, subject && *subject ? subject : "");
    }
}
