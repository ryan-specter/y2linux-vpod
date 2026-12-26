/* Streams after each other through the runner's own AAC decoder, as on the player: a song,
 * a game's 22.05 kHz music, the song again, one channel, the song again. Each stream is a
 * pure tone and has to come out as that tone, at its level, with the number of samples the
 * OS counts for it. Run by test-aac-songs.sh with the ARM decoder the runner links. */
#include "../../runner/s5l8702.c"
#include <assert.h>
#include <math.h>

#define DESC 0x08710000u
#define SRC  0x08710100u

/* The part of a frame's energy that is a tone of hz (1 = all of it), and its level. */
static double tone(const int16_t *x, double hz, double rate, double *rms) {
    double re = 0, im = 0, all = 0;
    for (int i = 0; i < 1024; i++) {
        double a = 2 * M_PI * hz * i / rate, v = x[2 * i];
        re += v * cos(a); im += v * sin(a); all += v * v;
    }
    *rms = sqrt(all / 1024);
    return all ? 2 * (re * re + im * im) / (1024 * all) : 0;
}

/* Play FILE as the OS does: start the program, say the song's rate, post one job a frame. */
static void play(const char *what, const char *file, unsigned rate_index, double rate, unsigned channels,
                 double left, double right) {
    uint8_t h[7], au[2048];
    unsigned n = 0, bad = 0;
    double worst = 1;
    FILE *f = fopen(file, "rb");
    assert(f);
    dsp_start();
    dsp_put16(DSP_PARAM + 6u, rate_index);
    for (; fread(h, 1, 7, f) == 7; n++) {
        unsigned len = ((h[3] & 3u) << 11 | h[4] << 3 | h[5] >> 5) - 7u, slot = dsp.wr;
        assert(len <= sizeof au && fread(au, 1, len, f) == len);
        uint32_t d[4] = { 0, len << 16 | 0xf80u, SRC, 0 };
        memcpy(s5l8702_ram_ptr(SRC, len), au, len);
        memcpy(s5l8702_ram_ptr(DESC, sizeof d), d, sizeof d);
        assert(dsp_job(DESC | 1u) == 1024u);
        if (dsp_get16(DSP_RING + 12u + 4u * slot) != 1024u * channels) bad++;
        if (n < 4 || n > 24) continue;                  /* its beginning and its end are no steady tone */
        const int16_t *pcm = (const int16_t *)s5l8702_ram_ptr(DSP_PCM + slot * DSP_STRIDE * 2u, 4096u);
        for (int c = 0; c < 2; c++) {
            double rms, pure = tone(pcm + c, c ? right : left, rate, &rms);
            if (pure < worst) worst = pure;
            if (pure < 0.9 || rms < 8000 || rms > 10500) bad++;
        }
    }
    fclose(f);
    printf("%-22s %u frames, %.1f %% tone at the worst%s\n", what, n, 100 * worst, bad ? "  FAIL" : "");
    assert(n > 25 && !bad);
}

int main(void) {
    int p0;
    assert(s5l8702_init_memory(&p0) == 0);
    play("song", "aac/song.adts", 4, 44100, 2, 440, 660);
    play("a game's music", "aac/game.adts", 7, 22050, 2, 500, 750);
    play("song after the game", "aac/song.adts", 4, 44100, 2, 440, 660);
    play("one channel", "aac/mono.adts", 4, 44100, 1, 880, 880);
    play("song after that", "aac/song.adts", 4, 44100, 2, 440, 660);
    puts("test-aac-songs: ok");
    return 0;
}
