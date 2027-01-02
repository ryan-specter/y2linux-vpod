/* Numeric install progress helpers for the vPod Windows host (C12).
 *
 * The catalog tool stages (downloads and checks) a package and then applies
 * it to the folder drive. The host shows a determinate percent from the
 * downloaded bytes of the staged payload and the phase it is in, so an
 * install, update or removal is never a silent stall. */
#ifndef VPOD_INSTALL_H
#define VPOD_INSTALL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    VPOD_INSTALL_IDLE = 0,
    VPOD_INSTALL_STAGING,
    VPOD_INSTALL_STAGED,
    VPOD_INSTALL_APPLYING,
    VPOD_INSTALL_RESTARTING,
    VPOD_INSTALL_DONE,
    VPOD_INSTALL_FAILED
};

/* Parsed line from VPOD_PROGRESS_FILE (docs/INSTALL-PROGRESS.md). */
typedef struct {
    int       percent;
    char      phase[48];
    long long bytes_done;
    long long bytes_total;
    int       eta_seconds;
} VpodInstallRecord;

/* Parse "<pct>\t<phase>[\t<done>\t<total>\t<eta>]". Returns 1 on success, 0 if malformed. */
int vpod_install_parse_record(const char *line, VpodInstallRecord *out);

/* "12.3 of 35.2 MB" (or "12.3 MB"), empty when byte counts are absent. */
void vpod_install_format_bytes(long long done, long long total, char *buf, size_t cap);

/* "2:41 remaining" (or h:mm:ss), empty when ETA is unknown. */
void vpod_install_format_eta(int eta_seconds, char *buf, size_t cap);

/* 0..100 for the phase, the downloaded bytes and elapsed time in the phase. */
int vpod_install_percent(int phase, long long have_bytes, long long total_bytes, int elapsed_ms);

/* "Installing Chess 42%" style line for the progress card. */
void vpod_install_label(int phase, const char *subject, int remove, int percent,
                        char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_INSTALL_H */
