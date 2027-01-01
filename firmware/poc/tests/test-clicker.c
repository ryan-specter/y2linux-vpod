/* Host test for the simulated piezo clicker (dev_i2s.c).
 *
 * A click is a 2.5 ms decaying 3 kHz tick capped at 8% of full scale (2621
 * of 32767). With music playing it is mixed into the next PCM, additively,
 * and the music level is unchanged after it. The guest's piezo is the only
 * source: pulses closer than 40 ms are one tick. The tick keeps
 * its level while the music moves. The firmware's clicker preference is the
 * only gate: Off is silent everywhere, and Speaker, Headphones and Both all
 * matches the physical output: Speaker is the external speaker only,
 * Headphones the jack only (no jack: silent PCM so the guest route cannot
 * double-click), Bluetooth never carries simulated piezo PCM.
 */
#include "dev.h"
#include "frameout.h"
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int g_dev_replay;

/* The clicker state event: the host gates trackpad wheel input on it. */
static uint32_t g_clicker_state = 99u;
static unsigned g_clicker_state_calls;
void frameout_state(uint32_t kind, uint32_t value)
{
    if (kind == FRAMEOUT_EVENT_CLICKER) {
        g_clicker_state = value;
        g_clicker_state_calls++;
    }
}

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

#define CLICK 110u                       /* the tick's length in frames */
#define CLICK_PEAK 8                     /* dev_i2s.c CLICK_SPEAKER_PEAK: -72 dBFS */

static int16_t file_frames[8192][2];
static unsigned file_n;

static void read_frames(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { file_n = 0; return; }      /* muted: no PCM output at all */
    file_n = (unsigned)fread(file_frames, sizeof file_frames[0], 8192, f);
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

/* CLICKER=0 is the host's audio mute: the PCM tick is silent, but the guest's
 * piezo clicker still drives the haptic event and the host wheel gate. */
static void test_muted(void)
{
    char path[] = "/tmp/test-clicker-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    unlink(path);
    assert(setenv("AUDIO_OUT", path, 1) == 0);
    unsetenv("CLICKER_LEVEL");
    assert(setenv("CLICKER", "0", 1) == 0);
    i2s_set_route('s');
    i2s_set_clicker_route(CLICKER_SPEAKER);
    i2s_set_volume(0, 0);
    i2s_click();
    read_frames(path);
    assert(file_n == 0);                 /* host audio muted */
    assert(i2s_clicker_active());
    assert(i2s_click_feedback());        /* guest piezo still rumbles */
    assert(g_clicker_state == 1u);
    i2s_set_clicker_route(CLICKER_OFF);
    assert(!i2s_clicker_active());
    assert(!i2s_click_feedback());
    assert(g_clicker_state == 0u);
    i2s_set_clicker_route(CLICKER_BOTH);
    assert(i2s_clicker_active());
    assert(i2s_click_feedback());
    assert(g_clicker_state == 1u);
    unlink(path);
    puts("test-clicker: ok (host audio muted, guest piezo live)");
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "muted") == 0) {
        test_muted();
        return 0;
    }
    char path[] = "/tmp/test-clicker-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    unlink(path);
    assert(setenv("AUDIO_OUT", path, 1) == 0);
    unsetenv("CLICKER");
    unsetenv("CLICKER_LEVEL");
    i2s_set_route('s');                  /* speaker, full guest volume */
    i2s_set_clicker_route(CLICKER_SPEAKER);
    i2s_set_volume(0, 0);
    assert(i2s_clicker_active() && i2s_click_feedback());
    assert(g_clicker_state == 1u);       /* route Speaker: host wheel input live */

    /* Idle: the click alone, and a second pulse at once is the same click. */
    i2s_click();
    i2s_click();
    read_frames(path);
    assert(file_n == CLICK);
    assert(peak_between(0, CLICK) == CLICK_PEAK);

    /* With music: 64 quiet frames, then a click, then the tick. The
     * click adds to the music and is not a duck. */
    int16_t music[502 * 2];
    for (unsigned i = 0; i < 502; i++) music[2 * i] = music[2 * i + 1] = 1000;
    usleep(50000);                       /* past the minimum tick spacing */
    i2s_out(music, 64 * 4);              /* recent PCM: the idle path stays off */
    i2s_click();
    i2s_out(music, 502 * 4);
    i2s_out(music, 10 * 4);              /* after the click: music alone */
    read_frames(path);
    assert(file_n == CLICK + 64 + 502 + 10);
    assert(peak_between(CLICK, CLICK + 64) == 1000);     /* music unchanged */
    assert(peak_between(CLICK + 64, CLICK + 64 + CLICK) == 1000 + CLICK_PEAK);
    assert(peak_between(CLICK + 64 + CLICK, CLICK + 64 + 502) == 1000); /* no duck */

    /* Guest volume moves the music, never the click: at -20 dB the music is
     * about a tenth, while the tick keeps its 8% peak. */
    unsigned at = file_n;
    i2s_set_volume(2000, 2000);
    usleep(50000);
    i2s_out(music, 64 * 4);
    i2s_click();
    i2s_out(music, 502 * 4);
    read_frames(path);
    assert(peak_between(at, at + 64) >= 96 && peak_between(at, at + 64) <= 104);
    assert(peak_between(at + 64, at + 64 + CLICK) == 100 + CLICK_PEAK);

    /* Headphones get the same tick when the listener chose it. */
    i2s_set_volume(0, 0);
    i2s_set_clicker_route(CLICKER_BOTH);
    i2s_set_route('h');
    usleep(60000);                      /* let the music path go idle */
    i2s_click();
    read_frames(path);
    at = file_n - CLICK;
    assert(peak_between(at, at + CLICK) == CLICK_PEAK);

    /* Simulated piezo never mixes into Bluetooth PCM. */
    at = file_n;
    i2s_set_route('b');
    i2s_set_clicker_route(CLICKER_BOTH);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);
    assert(i2s_click_feedback());

    /* The firmware's own clicker preference gates the output, per
     * transducer as on the iPod (dev_i2s.c click_gain_now): Off is silent on
     * every route, Headphones is silent on the speaker and clicks on
     * headphones, Speaker is silent on headphones, Both clicks on either. */
    at = file_n;
    i2s_set_volume(0, 0);
    i2s_set_route('s');
    i2s_set_clicker_route(CLICKER_OFF);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);
    assert(!i2s_clicker_active() && !i2s_click_feedback());
    assert(g_clicker_state == 0u);       /* Clicker Off: no haptics, no wheel input */
    assert(g_clicker_state_calls >= 2u);

    i2s_set_clicker_route(CLICKER_HEADPHONES);
    assert(i2s_clicker_active() && g_clicker_state == 1u);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);               /* headphone-only: silent on the speaker */

    i2s_set_route('h');
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at + CLICK);       /* and heard on headphones */
    assert(peak_between(at, at + CLICK) == CLICK_PEAK);

    at = file_n;
    i2s_set_clicker_route(CLICKER_SPEAKER);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);               /* speaker-only: silent on headphones */

    at = file_n;
    i2s_set_clicker_route(CLICKER_BOTH);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at + CLICK);
    assert(peak_between(at, at + CLICK) == CLICK_PEAK);

    at = file_n;
    i2s_set_clicker_route(CLICKER_OFF);
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);
    assert(!i2s_click_feedback());

    i2s_set_clicker_route(CLICKER_HEADPHONES);
    i2s_set_route('s');
    usleep(60000);
    i2s_click();
    read_frames(path);
    assert(file_n == at);               /* jack-only: no PCM on external speaker */
    assert(i2s_click_feedback());       /* piezo still drives haptic when on */

    /* A burst of same-source pulses is one tick, not a tazer buzz. */
    i2s_set_clicker_route(CLICKER_BOTH);
    unsigned before = file_n;
    usleep(130000);                     /* past the minimum spacing */
    for (int i = 0; i < 20; i++) i2s_click();
    read_frames(path);
    assert(file_n == before + CLICK);

    /* A fast turn of the wheel, one row every 45 ms, ticks for every row. */
    before = file_n;
    usleep(130000);
    for (int i = 0; i < 5; i++) {
        i2s_click();
        usleep(45000);
    }
    read_frames(path);
    assert(file_n == before + 5 * CLICK);

    /* External FM relay ownership drops guest PCM; i2s_reset clears it and
     * volume/playback predicates track mute and non-silent samples. */
    i2s_set_volume(VOLUME_MUTE, VOLUME_MUTE);
    assert(i2s_volume_muted());
    i2s_set_volume(0, 0);
    assert(!i2s_volume_muted());
    i2s_set_external(1);
    before = file_n;
    {
        int16_t tone[64];
        for (int i = 0; i < 64; i++) tone[i] = 1000;
        i2s_out(tone, sizeof tone);
        read_frames(path);
        assert(file_n == before);       /* dropped while FM relay owns pipe */
        i2s_reset();
        assert(!i2s_guest_playing());
        i2s_out(tone, sizeof tone);
        read_frames(path);
        assert(file_n > before && i2s_guest_playing());
    }

    unlink(path);
    puts("test-clicker: ok");
    return 0;
}
