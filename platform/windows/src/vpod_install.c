/* Numeric install progress helpers for the vPod Windows host (C12). */
#include "vpod_install.h"
#include <stdio.h>
#include <string.h>

int vpod_install_parse_record(const char *line, VpodInstallRecord *out) {
    if (!line || !out) return 0;
    memset(out, 0, sizeof *out);
    out->bytes_done = -1;
    out->bytes_total = -1;
    out->eta_seconds = -1;
    int pct = -1, eta = -1;
    long long done = -1, total = -1;
    char phase[48] = "";
    int n = sscanf(line, "%d\t%47[^\t\r\n]\t%lld\t%lld\t%d",
                   &pct, phase, &done, &total, &eta);
    if (n < 1 || pct < 0 || pct > 100) return 0;
    out->percent = pct;
    snprintf(out->phase, sizeof out->phase, "%s", phase);
    if (n >= 3) out->bytes_done = done;
    if (n >= 4) out->bytes_total = total;
    if (n >= 5) out->eta_seconds = eta;
    return 1;
}

void vpod_install_format_bytes(long long done, long long total, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (total >= 0 && done >= 0) {
        snprintf(buf, cap, "%.1f of %.1f MB",
                 (double)done / 1048576.0, (double)total / 1048576.0);
    } else if (done >= 0) {
        snprintf(buf, cap, "%.1f MB", (double)done / 1048576.0);
    }
}

void vpod_install_format_eta(int eta_seconds, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (eta_seconds < 0) return;
    int h = eta_seconds / 3600;
    int m = (eta_seconds % 3600) / 60;
    int s = eta_seconds % 60;
    if (h > 0) snprintf(buf, cap, "%d:%02d:%02d remaining", h, m, s);
    else snprintf(buf, cap, "%d:%02d remaining", m, s);
}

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
