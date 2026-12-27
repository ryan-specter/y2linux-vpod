/* Host unit test for firmware/runner/video_mode.h: the Iridium Video setting
 * defaults to the Linux-side alternative mode, and only an explicit "off"
 * file lets the guest's VPU decode. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "video_mode.h"

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    fputs(text, f);
    assert(fclose(f) == 0);
}

int main(void) {
    char dir[] = "/tmp/video-mode.XXXXXX";
    assert(mkdtemp(dir) != NULL);
    char file[256];
    snprintf(file, sizeof file, "%s/video-alt", dir);
    setenv("PODIUM_VIDEO_ALT_FILE", file, 1);

    /* No file: alternative Linux playback on, guest VPU off. */
    assert(video_alt_enabled() == 1);
    assert(video_guest_vpu_requested(NULL) == 0);

    write_file(file, "1\n");
    assert(video_alt_enabled() == 1);
    assert(video_guest_vpu_requested(NULL) == 0);

    write_file(file, "0\n");
    assert(video_alt_enabled() == 0);
    assert(video_guest_vpu_requested(NULL) == 1);

    write_file(file, "off\n");
    assert(video_alt_enabled() == 0);
    assert(video_guest_vpu_requested(NULL) == 1);

    write_file(file, "\n");
    assert(video_alt_enabled() == 1);

    /* VPOD_VPU still overrides the setting for a bench or a test. */
    assert(video_guest_vpu_requested("1") == 1);
    assert(video_guest_vpu_requested("0") == 0);

    unlink(file);
    rmdir(dir);
    puts("test-video-mode: ok");
    return 0;
}
