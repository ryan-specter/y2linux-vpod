/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The I2S unit of the PP502x (0x70002800) and the audio output of the runner.
 *
 * Without an I2S unit the firmware's playback never starts. The register
 * names are the usual PP5020 ones.
 *
 * What the firmware does to play a song (trace of "All That", pc in the
 * firmware):
 *   1. IISCONFIG: FIFO format 0x70 (two 16-bit samples in one 32-bit word),
 *      then TX FIFO enable (bit 29), each as a read-modify-write.
 *   2. DMA block B, channel 1: RAM address, peripheral address IISFIFO_WR,
 *      32-bit port, CMD 0xcd0211fc = START, INTR, RAM_TO_PER, WAIT_REQ for
 *      request 2 (the I2S TX FIFO), 4608 bytes.
 *   3. The DMA interrupt (line 26) is an FIQ (CPU_INT_PRIORITY bit 26). The
 *      handler gives the channel the next buffer.
 *
 * The model: the TX FIFO always has room. A DMA transfer for request 2
 * takes the time that its samples play at 44.1 kHz, 16 bit, stereo
 * (dev_dma.c). The samples go to the audio output when the transfer starts.
 *
 * Audio output: AUDIO_OUT=<path> writes raw PCM (signed 16 bit, little
 * endian, stereo, 44100 Hz) to the file, AUDIO_OUT=- to stdout. stdout is
 * non-blocking: if the reader is slow, samples are lost, but the guest does
 * not stop. Without AUDIO_OUT the samples are counted only.
 *
 * Capture: the RX FIFO carries the accessory that acc.c presents (the Y2's
 * microphone or the FM tuner). It is read as 32-bit words, two 16-bit samples
 * in one word, the same packing the TX side uses (format 0x70), left sample
 * in the low half. The FIFO answers only while IISCONFIG enables RX, and it
 * always has a sample ready, because an underrun repeats the last frame
 * rather than leaving the guest waiting: a recorder that reads fewer samples
 * than real time is worse than one that repeats 23 us of audio. With no
 * accessory presented every read is 0, exactly as before this model existed.
 */
#include "acc.h"
#include "dev.h"
#include "frameout.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
/* The web front end's speaker: one message per buffer, transferred to the
 * main thread and queued into its WebAudio sink (s16 stereo, 44.1 kHz). */
EM_JS(void, vpod_web_post_audio, (const void *pcm, uint32_t len), {
    var post = typeof postMessage === "function" ? postMessage : (globalThis && globalThis.postMessage ? globalThis.postMessage.bind(globalThis) : null);
    if (!post) return;
    var copy = new Uint8Array(len);
    copy.set(HEAPU8.subarray(pcm, pcm + len));
    post({ type: "audio", pcm: copy.buffer }, [copy.buffer]);
});
#endif

#define IIS_CONFIG      0x00
#define IIS_CLK         0x08
#define IIS_FIFO_CFG    0x0c
#define IIS_FIFO_WR     0x40
#define IIS_FIFO_RD     0x80
#define IIS_REGS        0x100

#define IIS_FIFO_CFG_TXCLR  (1u << 8)       /* self-clearing */
#define IIS_FIFO_CFG_RXCLR  (1u << 12)
#define IIS_RX_FIFO_EN      (1u << 28)      /* RX FIFO enable: the twin of the TX bit 29 */
#define IIS_TX_FREE_SHIFT   16
#define IIS_TX_FIFO_DEPTH   16u             /* 32-bit entries */

#define DIRECT_BUF          4096u           /* samples that the CPU writes to the FIFO itself */

static struct {
    uint32_t regs[IIS_REGS / 4];
} i2s;

/* Largest single write to the audio output: PIPE_BUF, so pipe writes are atomic. */
#define PCM_CHUNK 4096u
static int g_out_fd = -2;                   /* -2: AUDIO_OUT not read yet, -1: no output */
/* The FM relay writes its PCM straight into the audio pipe (the runner's
 * stdout), so the guest's own DAC samples are dropped while it runs: two
 * writers would interleave and break the frame alignment. */
static int g_external;
static uint64_t g_bytes_out, g_bytes_lost;
static uint64_t g_last_out_ns, g_max_gap_ns;    /* host time between two outputs: the largest in a status period */
static uint8_t g_direct[DIRECT_BUF];
static uint32_t g_direct_n;

static void out_open(void) {
    const char *e = getenv("AUDIO_OUT");
    g_out_fd = -1;
    if (!e || !*e) return;
    if (!strcmp(e, "-")) {
        g_out_fd = 1;
        fcntl(1, F_SETFL, fcntl(1, F_GETFL) | O_NONBLOCK);
        return;
    }
    g_out_fd = open(e, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (g_out_fd < 0) fprintf(stderr, "audio: cannot open %s: %s\n", e, strerror(errno));
}

/* AUDIO_TEE=<file>: also write the first AUDIO_TEE_MAX bytes of PCM to a
 * file, exactly as they leave the guest, so the stream can be checked
 * sample by sample against the source track. Off by default. The file starts
 * at the first chunk that is not silence: a guest streams silence while it
 * sits in its menus, and that would fill the file before a song starts. */
#define AUDIO_TEE_MAX (32u << 20)
static void tee_out(const void *pcm, uint32_t len) {
    static int fd = -2;
    static uint32_t written;
    if (fd == -2) {
        const char *e = getenv("AUDIO_TEE");
        fd = e && *e ? open(e, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
    }
    if (fd < 0 || written >= AUDIO_TEE_MAX) return;
    if (!written) {
        const uint8_t *p = pcm;
        uint32_t i = 0;
        while (i < len && !p[i]) i++;
        if (i == len) return;
    }
    if (len > AUDIO_TEE_MAX - written) len = AUDIO_TEE_MAX - written;
    if (write(fd, pcm, len) > 0) written += len;
}

/* ---- The clicker ----
 * The iPod's clicker is a piezo beside the wheel; the firmware pulses it
 * through a GPO (dev_soc.c, PIEZO_ON) and never sends it as audio. The Y2 has
 * no piezo, so the click is a sound: a very short decaying tick, 2.5 ms, the
 * way a piezo disc rings, mixed into the outgoing PCM. A longer 3 kHz burst is
 * a tone in the ear even at a low level; the short one reads as a click.
 *
 * The click must not follow the listener volume. The guest PCM therefore gets
 * the guest volume here (i2s_set_volume), and the click is added after that:
 * at 0.024% of full scale when the firmware wants it from the speaker, the
 * same on a Bluetooth sink, and the same in headphones (a tenth of this level
 * would round to silence in 16-bit samples). The firmware's own clicker preference is the gate: Off
 * is silent everywhere, a Speaker-only preference is silent on headphones and
 * a Headphones-only preference is silent on the speaker. Bluetooth is treated
 * as whichever output is playing, so it carries the quiet tick for every
 * preference except Off.
 *
 * The level is deliberately low. The Y2's speaker is much louder than the
 * iPod's piezo, and the same tick reaches earbuds and a headset. The owner
 * heard 1.5% over 11 ms as too loud, then asked for 5-7.5% of the resulting
 * 0.375% tick: 8 of 32767 is 6.5% of 123. The firmware's own preference is
 * passed through mach_clicker_route(). CLICKER=0 turns it off; CLICKER_LEVEL
 * sets the peak. */
#define CLICK_FRAMES 110u               /* 2.5 ms at 44.1 kHz */
#define CLICK_IDLE_NS 50000000u         /* no PCM for this long: the output is idle */
#define CLICK_DEDUPE_NS 120000000u      /* one press can reach both the guest and the front end */
#define CLICK_MIN_INTERVAL_NS 40000000u  /* a fast turn still ticks per row; a storm is not a tone */
#define CLICK_SPEAKER_PEAK 8.0          /* -72 dBFS 2.5 ms piezo impulse */
#define CLICK_HEADPHONE_GAIN 1.0        /* 8 at a tenth would round to silence */
static int16_t g_click[CLICK_FRAMES];
static uint32_t g_click_pos = CLICK_FRAMES;     /* next frame to mix; CLICK_FRAMES: none */
static uint32_t g_click_gain = 65536u;          /* Q16.16, chosen at click start */
static uint64_t g_last_music_ns;                /* host time of the guest's last PCM */
static uint64_t g_last_click_ns;
static int g_last_click_host = -1;
static int g_click_on = -1;
static char g_route = 'b';                      /* unknown: no click until the front end says */
static uint32_t g_clicker_route;                /* 0: not reported yet; behaves as Speaker */
static uint32_t g_vol_cb[2] = { 0, 0 };          /* guest attenuation, centibels */
static uint32_t g_gain_q16[2] = { 65536u, 65536u };

static void pcm_write(const void *pcm, uint32_t len);

/* Linear gain from centibels, or 0 for mute. Above the codec's -57 dB floor
 * the guest is at its bottom step, which is silence. */
static uint32_t volume_gain(uint32_t cb) {
    if (cb == VOLUME_MUTE || cb >= 5700u) return 0u;
    if (cb == 0u) return 65536u;
    double g = pow(10.0, -(double)cb / 2000.0) * 65536.0;
    return (uint32_t)(g + 0.5);
}

static void apply_volume(void) {
    /* Every route, Bluetooth included. The click is added after this gain, so
     * a tick mixed here keeps one level while the music goes up and down; a
     * transport that scaled the samples again would also scale the tick. The
     * front end therefore leaves the Bluetooth PCM at unity (podium-btvol
     * 100%) and the level lives here, as it does for the local outputs. */
    for (int ch = 0; ch < 2; ch++)
        g_gain_q16[ch] = volume_gain(g_vol_cb[ch]);
}

void i2s_set_volume(uint32_t left_cb, uint32_t right_cb) {
    g_vol_cb[0] = left_cb;
    g_vol_cb[1] = right_cb;
    apply_volume();
}

int i2s_volume_muted(void) {
    return g_gain_q16[0] == 0u && g_gain_q16[1] == 0u;
}

/* Hand the audio pipe to an external source (the FM capture relay) or take
 * it back. The guest keeps running its own I2S/DMA code; its samples, and
 * any pending click, are dropped while the pipe belongs to the relay. */
void i2s_set_external(int on) {
    g_external = on ? 1 : 0;
    if (on) {
        g_click_pos = CLICK_FRAMES;
        g_direct_n = 0;
    }
}

void i2s_set_route(char route) {
    if (route != 's' && route != 'h' && route != 'b') return;
    g_route = route;
    apply_volume();
}

void i2s_set_clicker_route(uint32_t route) {
    if (route != CLICKER_OFF && route != CLICKER_SPEAKER &&
        route != CLICKER_HEADPHONES && route != CLICKER_BOTH)
        return;
    if (route == g_clicker_route) return;
    g_clicker_route = route;
    fprintf(stderr, "clicker: route %04x -> piezo %s\n", route,
            i2s_clicker_active() ? "on" : "off");
    frameout_state(FRAMEOUT_EVENT_CLICKER, (uint32_t)i2s_clicker_active());
}

/* The guest's piezo clicker is enabled: its Clicker setting (the route the
 * clicker-route hook reports) is not Off. This gates the haptic click event
 * and tells the host whether capacitive wheel input is live. CLICKER=0 is the
 * host's audio mute and never changes it. */
int i2s_clicker_active(void) {
    return g_clicker_route != CLICKER_OFF;
}

/* Build the tick once: a 3 kHz square wave that dies away in its first
 * millisecond, the way a piezo disc rings when it is pulsed. A square wave
 * sounds like a contact click rather than a beep. */
static void click_build(void) {
    const char *lv = getenv("CLICKER_LEVEL");
    double peak = lv ? atof(lv) : CLICK_SPEAKER_PEAK, level = peak;
    for (uint32_t i = 0; i < CLICK_FRAMES; i++) {
        g_click[i] = (int16_t)(((i / 7u) & 1u) ? -level : level);   /* 44100 / 14 = 3.15 kHz */
        level *= 0.96;                                              /* -39 dB over the 2.5 ms */
    }
}

/* The click level for the output now, or 0 for no PCM tick. Simulated piezo
 * never mixes into Bluetooth PCM. Speaker preference is the external speaker
 * only; the jack carries guest music. Headphones preference keeps PCM on the
 * jack only — with no plug the guest or its click-route extension may put one
 * tick on the speaker; skipping PCM here avoids a double click. */
static uint32_t click_gain_now(void) {
    int speaker = g_route == 's', headphones = g_route == 'h';

    if (g_route == 'b')
        return 0u;

    switch (g_clicker_route) {
    case CLICKER_OFF:
        return 0u;
    case CLICKER_HEADPHONES:
        return headphones ? (uint32_t)(65536.0 * CLICK_HEADPHONE_GAIN) : 0u;
    case CLICKER_BOTH:
        if (speaker) return 65536u;
        return headphones ? (uint32_t)(65536.0 * CLICK_HEADPHONE_GAIN) : 0u;
    case CLICKER_SPEAKER:
    default:
        return speaker ? 65536u : 0u;
    }
}

/* Haptic feedback follows the guest piezo pulse whenever the clicker is on,
 * even when PCM is gated for this output (headphones-only on the speaker pin)
 * and even when the host muted its click audio (CLICKER=0). */
int i2s_click_feedback(void) {
    return i2s_clicker_active();
}

/* Start one click. host is 1 when the front end generated it, 0 when the
 * guest pulsed its piezo. Some firmware reports a press through both paths:
 * the second report of that press is dropped, but a rapid turn (same source)
 * keeps every detent. Returns 1 only when this call started a tick, so the
 * front end's click event follows the same gate as the audio tick. */
static int click_start(int host) {
    if (g_dev_replay) return 0;
    if (g_click_on < 0) {
        const char *e = getenv("CLICKER");
        g_click_on = !(e && !atoi(e));
        if (g_click_on) click_build();
    }
    if (!g_click_on || g_external) return 0;
    uint32_t gain = click_gain_now();
    if (!gain) return 0;                 /* wrong output for this preference */
    if (g_out_fd == -2) out_open();
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    if (g_last_click_host >= 0 && g_last_click_host != host &&
        now - g_last_click_ns < CLICK_DEDUPE_NS) return 0;
    /* A game or a fast pad swipe can pulse faster than the tick can decay;
     * restarting it on every pulse was heard as a tazer buzz. One row every
     * 45 ms still ticks; a burst is one tick. */
    if (g_last_click_ns && now - g_last_click_ns < CLICK_MIN_INTERVAL_NS) return 0;
    g_last_click_host = host;
    g_last_click_ns = now;
    g_click_gain = gain;
    if (g_last_music_ns && now - g_last_music_ns < CLICK_IDLE_NS) {
        g_click_pos = 0;                /* music plays: the next PCM carries it */
        return 1;
    }
    int16_t buf[CLICK_FRAMES * 2];      /* idle: the click alone, both channels */
    for (uint32_t i = 0; i < CLICK_FRAMES; i++) {
        int32_t v = (int32_t)(((int64_t)g_click[i] * gain) >> 16);
        buf[2 * i] = buf[2 * i + 1] = (int16_t)v;
    }
    pcm_write(buf, sizeof buf);
    return 1;
}

/* The firmware pulsed the piezo: start a click. */
int i2s_click(void) { return click_start(0); }

/* The front end saw a key and no guest hook reported its piezo pulse. */
int i2s_click_host(void) { return click_start(1); }

/* Add the rest of a pending click to stereo 16-bit PCM, with clipping. */
static void click_mix(int16_t *pcm, uint32_t frames) {
    for (uint32_t i = 0; i < frames && g_click_pos < CLICK_FRAMES; i++, g_click_pos++) {
        int32_t tick = (int32_t)(((int64_t)g_click[g_click_pos] * g_click_gain) >> 16);
        for (int ch = 0; ch < 2; ch++) {
            int32_t v = pcm[2 * i + ch] + tick;
            pcm[2 * i + ch] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
}

/* Apply the guest volume to the music only, leaving the click at its own
 * level. Q16.16 keeps this cheap enough for the audio path. */
static void volume_apply(int16_t *pcm, uint32_t frames) {
    for (uint32_t i = 0; i < frames; i++)
        for (int ch = 0; ch < 2; ch++)
            pcm[2 * i + ch] = (int16_t)(((int32_t)pcm[2 * i + ch] * (int32_t)g_gain_q16[ch]) >> 16);
}

/* The guest's own playback state, from the samples it sends: it streams
 * silence while it sits in a menu, so the first non-silent music buffer after
 * silence is the moment a track starts, and a second of silence ends it. The
 * click is mixed after this point, so a button press cannot look like a song.
 * One line per start and per stop, on stderr with the rest of the runner's
 * audio lines, so a check can prove playback from the guest's own output. */
static int g_music_playing;
static uint64_t g_silent_frames;

int i2s_guest_playing(void) {
    return g_music_playing;
}

static void note_playback(const void *pcm, uint32_t len) {
    const int16_t *s = pcm;
    uint32_t frames = len / 4;
    int sound = 0;

    for (uint32_t i = 0; i < frames * 2 && !sound; i++)
        if (s[i]) sound = 1;
    if (sound) {
        g_silent_frames = 0;
        if (!g_music_playing) {
            g_music_playing = 1;
            fprintf(stderr, "audio: guest now playing (first non-silent samples)\n");
            fflush(stderr);
        }
    } else if (g_music_playing && (g_silent_frames += frames) > 44100u) {
        g_music_playing = 0;
        fprintf(stderr, "audio: guest playback stopped after silence\n");
        fflush(stderr);
    }
}

void i2s_out(const void *pcm, uint32_t len) {
    /* Whole S16_LE stereo frames only. A guest's DMA transfer or a byte-wide
     * CPU write to the FIFO can end in the middle of a frame, and the pipe
     * reader (aplay) has no way to resynchronise: one 1-3 byte write leaves
     * every later sample off by that many bytes, which is heard as constant
     * static. Cutting here covers both the DMA path and the click mix. */
    len &= ~3u;
    if (g_dev_replay || !len) return;
    if (g_external) return;                 /* the FM relay owns the audio pipe */
    note_playback(pcm, len);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_last_music_ns = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    int unity = g_gain_q16[0] == 65536u && g_gain_q16[1] == 65536u;
    if (unity && g_click_pos >= CLICK_FRAMES) {     /* the common path: no copy */
        pcm_write(pcm, len);
        return;
    }
    static int16_t mixed[PCM_CHUNK / 2];
    const uint8_t *src = pcm;
    while (len) {
        uint32_t n = len < sizeof mixed ? len : (uint32_t)sizeof mixed;
        memcpy(mixed, src, n);
        if (!unity) volume_apply(mixed, n / 4);
        if (g_click_pos < CLICK_FRAMES) click_mix(mixed, n / 4);
        pcm_write(mixed, n);
        src += n; len -= n;
    }
}

/* One buffer of samples to the audio output and the tee file. len is cut to
 * whole 4-byte frames again here, because the click's idle path and any other
 * caller must not be able to shift the reader's frame alignment either. */
static void pcm_write(const void *pcm, uint32_t len) {
#ifdef __EMSCRIPTEN__
    /* Web: hand the PCM straight to the page's WebAudio sink; no file, no
     * stdout pipe. Whole frames only, as on the pipe path. */
    if (len) { tee_out(pcm, len); g_bytes_out += len; vpod_web_post_audio(pcm, len); }
    return;
#endif
    len &= ~3u;
    if (!len) return;
    tee_out(pcm, len);
    if (g_out_fd == -2) out_open();
    g_bytes_out += len;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    if (g_last_out_ns && now - g_last_out_ns > g_max_gap_ns) g_max_gap_ns = now - g_last_out_ns;
    g_last_out_ns = now;
    if (g_out_fd < 0) return;
    /* Write in chunks of at most PCM_CHUNK bytes. A pipe write of up to
     * PIPE_BUF (4096) bytes is atomic: it is taken whole or refused with
     * EAGAIN, never split. A split write would leave the reader one, two or
     * three bytes into a 4-byte stereo frame, and every later sample would be
     * heard as static. So a slow reader loses whole chunks (a short skip),
     * never alignment. Buffers are multiples of 4 bytes, so chunks are too. */
    const uint8_t *p = pcm;
    while (len) {
        uint32_t chunk = len < PCM_CHUNK ? len : PCM_CHUNK;
        ssize_t n = write(g_out_fd, p, chunk);
        if (n == (ssize_t)chunk) { p += n; len -= chunk; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n > 0) {                            /* a non-pipe output took part of it */
            p += n; len -= (uint32_t)n;
            continue;
        }
        g_bytes_lost += chunk;                  /* EAGAIN: the reader is slow; skip one chunk */
        p += chunk; len -= chunk;
    }
}

static void direct_flush(void) {
    i2s_out(g_direct, g_direct_n);
    g_direct_n = 0;
}

void i2s_reset(void) {
    memset(&i2s, 0, sizeof i2s);
    g_direct_n = 0;
    g_external = 0;
    g_music_playing = 0;
    g_silent_frames = 0;
    g_vol_cb[0] = g_vol_cb[1] = 0;
    g_gain_q16[0] = g_gain_q16[1] = 65536u;
    /* A reset ends whatever the guest was recording: drop the cached
     * accessory state and close its source, so the next session re-reads the
     * menu's files and cannot inherit samples from the previous run. */
    acc_reset();
}

/* I2S_TRACE=1: per status period, count accesses to each I2S register
 * (reads and writes separately) and the bytes the CPU wrote to the FIFO,
 * and print them with the status line. Shows how a guest feeds the FIFO.
 * Off by default. */
static int g_trace = -1;
static uint32_t g_reads[IIS_REGS / 4], g_writes[IIS_REGS / 4], g_last_read[IIS_REGS / 4];

void i2s_access(uint32_t off, int is_write, uint32_t *value, int size) {
    if (g_trace < 0) g_trace = getenv("I2S_TRACE") != NULL;
    if (g_trace && off < IIS_REGS) {
        if (is_write) g_writes[off / 4]++;
        else g_reads[off / 4]++;
    }
    if (off >= IIS_REGS) {
        if (!is_write) *value = 0;
        return;
    }
    if (is_write) {
        switch (off) {
        case IIS_FIFO_WR:                       /* the CPU feeds the FIFO itself */
            memcpy(g_direct + g_direct_n, value, (size_t)size);
            g_direct_n += (uint32_t)size;
            if (g_direct_n + 4 > DIRECT_BUF) direct_flush();
            break;
        case IIS_FIFO_CFG:
            i2s.regs[off / 4] = *value & ~(IIS_FIFO_CFG_TXCLR | IIS_FIFO_CFG_RXCLR);
            if (*value & IIS_FIFO_CFG_TXCLR) g_direct_n = 0;
            break;
        default:
            i2s.regs[off / 4] = *value;
            break;
        }
        return;
    }
    if (g_trace) g_last_read[off / 4] = 0xffffffffu;    /* marks "read"; value filled below */
    switch (off) {
    case IIS_FIFO_CFG:                          /* the TX FIFO is always empty */
        *value = (i2s.regs[off / 4] & ~(0x3fu << IIS_TX_FREE_SHIFT)) | IIS_TX_FIFO_DEPTH << IIS_TX_FREE_SHIFT;
        break;
    case IIS_FIFO_WR:
        *value = 0;                             /* a write-only port reads as 0 */
        break;
    case IIS_FIFO_RD: {
        /* Capture: one 32-bit word is a stereo frame, left in the low half. */
        int16_t frame[2];
        if ((i2s.regs[IIS_CONFIG / 4] & IIS_RX_FIFO_EN) && acc_capture_frame(frame))
            *value = (uint32_t)(uint16_t)frame[0] | ((uint32_t)(uint16_t)frame[1] << 16);
        else
            *value = 0;
        break;
    }
    default:
        *value = i2s.regs[off / 4];
        break;
    }
}

void i2s_status(char *buf, int len) {
    if (g_direct_n) direct_flush();
    if (g_trace > 0) {
        fprintf(stderr, "i2s:");
        for (unsigned i = 0; i < IIS_REGS / 4; i++)
            if (g_reads[i] || g_writes[i])
                fprintf(stderr, " %02x r%u w%u=%08x", i * 4, g_reads[i], g_writes[i], i2s.regs[i]);
        fprintf(stderr, "\n");
        memset(g_reads, 0, sizeof g_reads);
        memset(g_writes, 0, sizeof g_writes);
    }
    snprintf(buf, (size_t)len, "audio %llu KB (%llu KB lost, gap %u ms)", (unsigned long long)(g_bytes_out >> 10),
             (unsigned long long)(g_bytes_lost >> 10), (unsigned)(g_max_gap_ns / 1000000u));
    g_max_gap_ns = 0;
}

int i2s_snapshot(FILE *f, int save) {
    return snap_rw(f, &i2s, sizeof i2s, save);
}
