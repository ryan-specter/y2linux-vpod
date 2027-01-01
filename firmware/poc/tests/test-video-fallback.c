/* Host unit test for the film-path fallback (video_mode.h), the podium-video
 * helper probe (video.c) and the folder-drive media root (media.c).
 *
 * A host with no podium-video helper (Windows, Android, a desktop build
 * without it) cannot run the alternative host-decoder path: the film must
 * fall to the guest's own VPU (vpu.c). A folder drive (VDISK naming a
 * directory) is the volume root itself, so media.c resolves the guest's
 * movie path under VDISK just as it does under PODIUM_MEDIA; a disk-image
 * VDISK keeps the mount list. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "video_mode.h"
#include "video.c"
#include "media.c"

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b) {
    (void)p; (void)w; (void)h; (void)s; (void)b;
}

static void touch(const char *path, const char *text, mode_t mode) {
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    fputs(text, f);
    assert(fclose(f) == 0);
    assert(chmod(path, mode) == 0);
}

int main(void) {
    /* Explicit VPOD_VPU=1/0 overrides; otherwise the guest's VPU decodes
     * when the alternative mode is off or the host has no helper to run it. */
    assert(video_guest_vpu_auto(NULL, 1, 1) == 0);
    assert(video_guest_vpu_auto(NULL, 1, 0) == 1);
    assert(video_guest_vpu_auto(NULL, 0, 1) == 1);
    assert(video_guest_vpu_auto(NULL, 0, 0) == 1);
    assert(video_guest_vpu_auto("1", 1, 1) == 1);
    assert(video_guest_vpu_auto("0", 1, 0) == 0);
    assert(video_guest_vpu_auto("0", 0, 1) == 0);
    assert(video_guest_vpu_auto("", 1, 1) == 0);
    assert(video_guest_vpu_auto("", 1, 0) == 1);

    /* video_host_helper_available(): $PODIUM_VIDEO, else the packaged path. */
    char dir[] = "/tmp/video-fallback.XXXXXX";
    assert(mkdtemp(dir) != NULL);
    char helper[256], noexec[256];
    snprintf(helper, sizeof helper, "%s/podium-video", dir);
    snprintf(noexec, sizeof noexec, "%s/not-exec", dir);
    unsetenv("PODIUM_VIDEO");
    if (access("/data/podium/bin/podium-video", X_OK) != 0)
        assert(video_host_helper_available() == 0);
    setenv("PODIUM_VIDEO", "/nonexistent/podium-video", 1);
    assert(video_host_helper_available() == 0);
    touch(noexec, "#!/bin/sh\n", 0644);
    setenv("PODIUM_VIDEO", noexec, 1);
    assert(video_host_helper_available() == 0);
    touch(helper, "#!/bin/sh\n", 0755);
    setenv("PODIUM_VIDEO", helper, 1);
    assert(video_host_helper_available() == 1);
    unsetenv("PODIUM_VIDEO");

    /* media.c: a folder drive (VDISK directory) is the volume root. */
    char drive[300], control[360], music[400], movie[440], img[300], out[1024];
    snprintf(drive, sizeof drive, "%s/drive", dir);
    snprintf(control, sizeof control, "%s/iPod_Control", drive);
    snprintf(music, sizeof music, "%s/Music", control);
    snprintf(movie, sizeof movie, "%s/film.mp4", music);
    assert(mkdir(drive, 0755) == 0);
    assert(mkdir(control, 0755) == 0);
    assert(mkdir(music, 0755) == 0);
    touch(movie, "x", 0644);
    unsetenv("PODIUM_MEDIA");
    setenv("VDISK", drive, 1);
    assert(media_file(out, sizeof out) == 0);
    assert(strcmp(out, movie) == 0);
    snprintf(m.opened, sizeof m.opened, "%s", "iPod_Control/Music/film.mp4");
    m.opened_serial = m.select_serial + 1;
    assert(media_current(out, sizeof out) == 0);
    assert(strcmp(out, movie) == 0);
    /* PODIUM_MEDIA still wins over VDISK. */
    char alt[300];
    snprintf(alt, sizeof alt, "%s/alt", dir);
    assert(mkdir(alt, 0755) == 0);
    setenv("PODIUM_MEDIA", alt, 1);
    assert(media_current(out, sizeof out) == 0);
    assert(strncmp(out, alt, strlen(alt)) == 0);
    unsetenv("PODIUM_MEDIA");

    /* A disk-image VDISK (regular file) keeps the mount list. */
    snprintf(img, sizeof img, "%s/disk.img", dir);
    touch(img, "x", 0644);
    setenv("VDISK", img, 1);
    m.opened[0] = 0;
    m.opened_serial = 0;
    m.select_serial = 0;
    assert(media_file(out, sizeof out) != 0);

    unlink(movie); rmdir(music); rmdir(control);
    unlink(img); rmdir(alt);
    unlink(helper); unlink(noexec); rmdir(drive); rmdir(dir);
    puts("test-video-fallback: ok");
    return 0;
}
