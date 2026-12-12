/* Host test for the simulated piezo clicker (dev_i2s.c).
 *
 * A click is 502 decaying 3 kHz frames at 30% of full scale. With music
 * playing it is mixed into the next PCM, additively, and the music level is
 * unchanged after it. A host-generated click and the guest's report of the
 * same press produce one tick, not two.
 */
#include "dev.h"
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int g_dev_replay;

int snap_rw(FILE *f, void *p, size_t n, int save)
{
    (void)f; (void)p; (void)n; (void)save;
    return 0;
}
void acc_reset(void) {}
int acc_capture_frame(int16_t frame[2])
{
    (void)frame;
    return 0;
}

static int16_t file_frames[4096][2];
static unsigned file_n;

static void read_frames(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    file_n = (unsigned)fread(file_frames, sizeof file_frames[0], 4096, f);
    fclose(f);
}

static int peak_between(unsigned from, unsigned to)
{
    int peak = 0;
    for (unsigned i = from; i < to && i < file_n; i++)
        for (int ch = 0; ch < 2; ch++) {
            int v = file_frames[i][ch] < 0 ? -file_frames[i][ch] : file_frames[i][ch];
            if (v > peak) peak = v;
        }
    return peak;
}

int main(void)
{
    char path[] = "/tmp/test-clicker-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    unlink(path);
    assert(setenv("AUDIO_OUT", path, 1) == 0);
    unsetenv("CLICKER");
    unsetenv("CLICKER_LEVEL");
    i2s_set_route('s');                  /* speaker, full guest volume */
    i2s_set_volume(0, 0);

    /* Idle: the host's click alone, and the guest's duplicate is dropped. */
    i2s_click_host();
    i2s_click();
    read_frames(path);
    assert(file_n == 502);
    assert(peak_between(0, 502) >= 9700 && peak_between(0, 502) <= 9900);

    /* With music: 64 quiet frames, then a host click, then 502 frames. The
     * click adds to the music and is not a duck. */
    int16_t music[502 * 2];
    for (unsigned i = 0; i < 502; i++) music[2 * i] = music[2 * i + 1] = 1000;
    i2s_out(music, 64 * 4);              /* recent PCM: the idle path stays off */
    i2s_click_host();
    i2s_click();                         /* same press through the guest path */
    i2s_out(music, 502 * 4);
    i2s_out(music, 10 * 4);              /* after the click: music alone */
    read_frames(path);
    assert(file_n == 502 + 64 + 502 + 10);
    assert(peak_between(502, 566) == 1000);          /* music unchanged */
    assert(peak_between(566, 1068) == 10830);        /* 1000 + 9830 */
    assert(peak_between(1068, 1078) == 1000);        /* no duck after the tick */

    /* Guest volume moves the music, never the click: at -20 dB the music is
     * about a tenth, while the tick keeps its 30% peak. */
    unsigned at = file_n;
    i2s_set_volume(2000, 2000);
    i2s_out(music, 64 * 4);
    i2s_click_host();
    i2s_out(music, 502 * 4);
    read_frames(path);
    assert(peak_between(at, at + 64) >= 96 && peak_between(at, at + 64) <= 104);
    assert(peak_between(at + 64, at + 566) >= 9890 && peak_between(at + 64, at + 566) <= 9940);

    /* Headphones get a quiet tick when the listener chose it; Bluetooth
     * gets none. */
    i2s_set_volume(0, 0);
    i2s_set_clicker_route(CLICKER_BOTH);
    i2s_set_route('h');
    usleep(60000);                      /* let the music path go idle */
    i2s_click_host();
    read_frames(path);
    at = file_n - 502;
    assert(peak_between(at, at + 502) >= 970 && peak_between(at, at + 502) <= 990);

    at = file_n;
    i2s_set_route('b');
    usleep(60000);
    i2s_click_host();
    read_frames(path);
    assert(file_n == at);                /* Bluetooth carries no host click */

    /* The firmware's own clicker preference gates the output. */
    i2s_set_route('s');
    i2s_set_clicker_route(CLICKER_OFF);
    usleep(60000);
    i2s_click_host();
    read_frames(path);
    assert(file_n == at);

    i2s_set_clicker_route(CLICKER_HEADPHONES);
    usleep(60000);
    i2s_click_host();
    read_frames(path);
    assert(file_n == at);                /* a headphone-only click stays off the speaker */

    i2s_set_clicker_route(CLICKER_BOTH);
    usleep(60000);
    i2s_click_host();
    read_frames(path);
    assert(file_n == at + 502);
    assert(peak_between(at, at + 502) >= 9700 && peak_between(at, at + 502) <= 9900);

    at = file_n;
    i2s_set_route('h');
    usleep(60000);
    i2s_click_host();
    read_frames(path);
    assert(file_n == at + 502);
    assert(peak_between(at, at + 502) >= 970 && peak_between(at, at + 502) <= 990);

    unlink(path);
    puts("test-clicker: ok");
    return 0;
}
