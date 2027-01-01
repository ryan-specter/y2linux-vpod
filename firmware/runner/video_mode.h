/* The Iridium "Video" setting: alternative movie playback on the Linux side.
 *
 * The host decoder (podium-video into the guest's own video plane) is the
 * alternative mode. It is on by default: RepriseOS and OSOS guests get their
 * own identical OSD, subtitles, alternate audio and scrubber because the
 * firmware still draws them above the plane, while Linux does the H.264
 * decoding and frame pacing.
 *
 * /data/iridium/video-alt holds 1 (on, the default) or 0 (off). When off,
 * s5l8702.c lets the guest's own VPU-B H.264 block decode the film. A missing
 * file means on, so existing cards and fresh installs both start in the
 * alternative mode. PODIUM_VIDEO_ALT_FILE names another file for tests.
 */
#ifndef VIDEO_MODE_H
#define VIDEO_MODE_H
#include <stdio.h>
#include <stdlib.h>

#define VIDEO_ALT_FILE "/data/iridium/video-alt"

/* 1 when the file says on (or there is no file), 0 only for "0"/"off". */
static inline int video_alt_file_on(const char *path) {
    FILE *f = fopen(path, "re");
    if (!f) return 1;
    char b[16] = { 0 };
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    if (n == 0) return 1;
    return !(b[0] == '0' || (b[0] == 'o' && b[1] == 'f'));
}

/* The alternative Linux-side movie mode (default on). */
static inline int video_alt_enabled(void) {
    const char *path = getenv("PODIUM_VIDEO_ALT_FILE");
    if (!path || !*path) path = VIDEO_ALT_FILE;
    return video_alt_file_on(path);
}

/* 1 when the guest's own VPU decodes the film: only when the alternative mode
 * is switched off, unless VPOD_VPU=1/0 overrides it for a test or a bench. */
static inline int video_guest_vpu_requested(const char *vpod_vpu) {
    if (vpod_vpu && (vpod_vpu[0] == '0' || vpod_vpu[0] == '1') && vpod_vpu[1] == 0)
        return vpod_vpu[0] == '1';
    return !video_alt_enabled();
}

/* The film path for a host whose alternative mode is alt_enabled and whose
 * podium-video helper is (or is not) available: VPOD_VPU=1/0 still overrides;
 * otherwise the guest's VPU decodes when the alternative is off or the host
 * has no helper to run it. */
static inline int video_guest_vpu_auto(const char *vpod_vpu, int alt_enabled, int helper_available) {
    if (vpod_vpu && (vpod_vpu[0] == '0' || vpod_vpu[0] == '1') && vpod_vpu[1] == 0)
        return vpod_vpu[0] == '1';
    return !alt_enabled || !helper_available;
}
#endif
