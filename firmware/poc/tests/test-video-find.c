/*
 * Regression test for the retail mplayer's passthru select: "mp_selectplay
 * passthru:0 0" names no file, so the host movie service plays the first
 * movie in the media tree instead. This checks the discovery, including the
 * one level of iPod_Control/Music/xx subdirectories, and that a tree with no
 * movie is refused.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "video.c"

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{
    (void)p; (void)w; (void)h; (void)s; (void)b;
}

static void put(const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fputs("x", f);
    fclose(f);
}

int main(void)
{
    char root[] = "/tmp/video-find.XXXXXX";
    assert(mkdtemp(root) != NULL);
    setenv("PODIUM_MEDIA", root, 1);

    char out[1024], path[2048];
    assert(find_movie(out, sizeof out) < 0);          /* nothing to play */

    put(root, "notes.txt");                           /* not a movie */
    assert(find_movie(out, sizeof out) < 0);

    put(root, "clip.mp4");                            /* a movie at the root */
    assert(find_movie(out, sizeof out) == 0);
    assert(strstr(out, "/clip.mp4") != NULL);
    snprintf(path, sizeof path, "%s/clip.mp4", root);
    unlink(path);

    char sub[1024];                                   /* F03/HQSC.m4v */
    snprintf(sub, sizeof sub, "%s/F03", root);
    assert(mkdir(sub, 0755) == 0);
    put(sub, "HQSC.m4v");
    assert(find_movie(out, sizeof out) == 0);
    assert(strstr(out, "/F03/HQSC.m4v") != NULL);

    snprintf(path, sizeof path, "%s/HQSC.m4v", sub);
    unlink(path);
    rmdir(sub);
    snprintf(path, sizeof path, "%s/notes.txt", root);
    unlink(path);
    rmdir(root);

    /* At the end of the film the status clock reports the full duration and
     * does not keep running past it; an idle service reports zero. */
    g_duration = 1133;
    g_eof = 1;
    assert(video_elapsed_ms() == 1133);
    g_eof = 0;
    assert(video_elapsed_ms() == 0);

    /* a clock past the duration is clamped to it, not wrapped */
    g_duration = 1133;
    g_active = 1;
    g_started = now_ms() - 5000;
    g_paused = 0;
    g_paused_total = 0;
    assert(video_elapsed_ms() == 1133);
    g_active = 0;

    puts("test-video-find: ok");
    return 0;
}
