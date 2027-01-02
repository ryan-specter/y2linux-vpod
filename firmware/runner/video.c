/* The host movie service: see video.h.
 *
 * The file identity is media.c's (the movie the guest opened on its disk);
 * this file decodes that host file. podium-video writes 16-byte headers and
 * 320x240 RGB565 frames to a named pipe. On VideoCore boards they go to the
 * app through frameout_send(); on Classic they go into the guest's own
 * planar-YUV video plane, so the firmware still draws its scrubber and HUD
 * above the picture. The guest's own presents are skipped only on VideoCore
 * (bcm_scanout()): Classic composes them and must keep doing so.
 */
#define _GNU_SOURCE
#include "video.h"
#include "frameout.h"
#include "media.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#if defined(__ANDROID__) && defined(__arm__) && __ANDROID_API__ < 24 && defined(_FILE_OFFSET_BITS) && _FILE_OFFSET_BITS == 64
#define fseeko(f, o, w) fseek((f), (long)(o), (w))
#define ftello(f)       ((off_t)ftell((f)))
#endif
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "fd_cloexec.h"

#ifndef RUNNER_TMP
#define RUNNER_TMP "/data/local/tmp/"
#endif

#define FRAME_MAGIC 0x31565049u     /* "IPV1": RGB565 pixels */
#define FRAME_MAGIC_YUV 0x32565049u /* "IPV2": planar YUV420, tight Y/U/V */
#define FRAME_HDR 16u
#define MAX_W 1024u
#define MAX_H 1024u

static pid_t g_pid = -1;
static int g_fd = -1, g_active, g_paused, g_eof;
/* A select is waiting for the guest to open its movie: the retail player
 * sends mp_selectplay first and reads the file right after (traced), so the
 * file read, not the select, names the movie. */
#define PENDING_MS 300
static int g_pending;
static int g_pending_serial;
static long long g_pending_at;
static char g_file[1024];           /* the host file the media named */
static char g_fifo[512], g_meta[512];
static long long g_started, g_started_wall, g_paused_at, g_paused_total;
static int g_duration;
static uint64_t g_frames;
static unsigned g_seq;

static uint8_t *g_in;               /* bytes read but not yet a whole frame */
static size_t g_in_len;
static uint8_t *g_frame;            /* a whole frame, then passed to frameout */
static int g_classic_serial = -1;   /* the media serial the decoder last saw */
static long long g_classic_read_at; /* when a movie file was last read */
static int g_classic_read_serial;   /* the media serial of that read */
static int g_classic_started_serial;/* the read already consumed by a start */
static long long g_plane_lost_at;   /* when an inactive plane stops the decoder */
static int g_no_plane;              /* Classic frames dropped: no active plane */
static int (*g_sink)(const uint8_t *, int, int); /* Classic plane sink, if any */
static int (*g_yuv_sink)(const uint8_t *, int, int); /* Classic YUV sink, if any */
static void (*g_host_hook)(int);    /* Classic composer ownership hook */
#define MAX_AUDIO_TRACKS 8
#define MAX_AUDIO_SAMPLES 800000
#define CLASSIC_START_WINDOW_MS 500   /* a movie read just before the plane rises */
#define CLASSIC_PLANE_LOST_MS   1200  /* bridge seek/reconfiguration, not a menu */
static uint64_t g_dsp_jobs;         /* guest audio jobs seen on the last tick */
static long long g_dsp_job_at;      /* when that count last advanced (0: not yet) */
static long long g_restart_at;      /* last movie restart from a guest re-read */
static int g_audio_rate;            /* the movie's audio rate, from the MP4 or meta file */
static long long g_rate_until;      /* keep the movie rate while the guest opens it */
static int g_audio_pts_valid;       /* an AAC frame matched the MP4 sample table */
static int g_audio_pts_ms;          /* PTS of the newest matched AAC frame */
static int g_last_audio_pts;        /* previous matched PTS, to detect a seek */
static long long g_audio_pts_at;    /* host time that newest AAC frame arrived */
static int g_sync_target_ms = -1;   /* seek target the guest's audio asked for */
static int g_start_hint_ms;         /* where to start a decoder begun late */
static int g_host_pts_ms = -1;      /* PTS of the last frame put on the plane */
static int g_started_pts_ms;       /* PTS the current helper was started at */
static int g_hold_frame;            /* a frame in g_in is waiting for the audio clock */
static long long g_av_lag_ms = 180; /* host output latency: PCM written to the host to speaker (VPOD_AV_LAG_MS) */
/* The guest's sound clock. The retail player decodes AAC frames into a
 * look-ahead queue (~28 frames measured on the Classic player), so the
 * decode position runs ~0.5 s ahead of the sound. Counting decoded frames
 * against frames the guest played out puts the picture on the speaker. */
static int g_match_pending;          /* video_note_aac matched; its decode follows */
static int g_match_pts;              /* PTS of the AAC frame being decoded */
static int g_match_rate;             /* its sample rate in Hz */
static int g_audio_end_ms;           /* end PTS of the newest decoded movie frame */
static long long g_decoded_frames;   /* movie PCM frames decoded by the guest DSP */
static long long g_out_frames;       /* movie PCM frames the guest played out */
static int g_out_ms;                 /* film time of the audio leaving the guest now */
static long long g_out_at;           /* host time of that output event */
static int g_out_step_ms;            /* duration of one output item */
static int g_out_valid;              /* the output clock is running */
static int g_out_anchored;           /* the output clock is on a matched decoded frame */
static unsigned g_out_misses;        /* output items seen before the first anchor */
/* Signatures of the newest decoded movie frames, so the first output item
 * that really carries one anchors the clock: the retail player's I2S output
 * starts with a few silent pre-roll items before the decoded frames reach
 * it, and the count alone cannot tell them apart from the film's start. */
#define DEC_RING 64
#define DEC_SIG_BYTES 512u
static struct dec_slot {
    uint64_t hash;
    int pts;
    long long cum;
    int silent;
    int valid;
} g_dec[DEC_RING];
static unsigned g_dec_n;
#define AV_LEAD_MS 20                /* picture leads its sound by half a frame */
#define AV_ANCHOR_MISSES 60u         /* ~1.3 s of output before the count fallback */
static unsigned g_aac_jobs, g_aac_matched;

/* Host tests link video.c without the S5L composer; the real symbol is in
 * s5l8702.c when the Classic machine is present. */
__attribute__((weak)) int s5l8702_video_layout_held(void) { return 0; }
__attribute__((weak)) int s5l8702_vpu_on(void) { return 0; }

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t rd32(const uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }

/* ---------- MP4 audio sample index ----------
 *
 * The Classic guest decodes the movie's AAC track itself and sends each
 * access unit to its DSP. Matching that access unit against the MP4 sample
 * table gives the exact presentation time the guest is decoding, so the host
 * picture can follow the guest's own clock and seek target instead of running
 * on a private wall clock. The table holds the FNV-1a hash, byte size and PTS
 * of every audio sample; it is built once from the moov box when the guest
 * opens a movie, before the first AAC job reaches the DSP. */
struct mp4_sample { uint64_t hash; uint32_t size, pts_ms, rate; };
static struct mp4_sample *g_idx;
static int g_idx_n, g_idx_tracks;
static char g_idx_path[1024];
static int g_idx_valid;
static int g_idx_rate, g_idx_duration;
static int g_meta_from_file;         /* g_audio_rate/g_duration came from the MP4 */

static uint64_t mp4_hash(const uint8_t *p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint64_t be64(const uint8_t *p) { return ((uint64_t)be32(p) << 32) | be32(p + 4); }

/* Next child box in [pos,end); returns 0 at the end or on a malformed box. */
static int mp4_next(FILE *f, uint64_t *pos, uint64_t end, char type[4],
                    uint64_t *pay, uint64_t *pend) {
    if (*pos + 8 > end) return 0;
    uint8_t h[16];
    if (fseeko(f, (off_t)*pos, SEEK_SET) != 0 || fread(h, 1, 8, f) != 8) return 0;
    uint64_t sz = be32(h), hdr = 8;
    if (sz == 1) {
        if (fread(h + 8, 1, 8, f) != 8) return 0;
        sz = be64(h + 8);
        hdr = 16;
    } else if (sz == 0) {
        sz = end - *pos;
    }
    if (sz < hdr || *pos + sz > end) return 0;
    memcpy(type, h + 4, 4);
    *pay = *pos + hdr;
    *pend = *pos + sz;
    *pos = *pend;
    return 1;
}

static int mp4_child(FILE *f, uint64_t start, uint64_t end, const char *want,
                     uint64_t *pay, uint64_t *pend) {
    uint64_t pos = start;
    char t[4];
    while (mp4_next(f, &pos, end, t, pay, pend))
        if (!memcmp(t, want, 4)) return 1;
    return 0;
}

static uint8_t *mp4_read_box(FILE *f, uint64_t pay, uint64_t pend, size_t *out_len) {
    uint64_t n64 = pend > pay ? pend - pay : 0;
    if (n64 == 0 || n64 > (64u << 20)) return NULL;
    size_t n = (size_t)n64;
    uint8_t *b = malloc(n);
    if (!b) return NULL;
    if (fseeko(f, (off_t)pay, SEEK_SET) != 0 || fread(b, 1, n, f) != n) {
        free(b);
        return NULL;
    }
    *out_len = n;
    return b;
}

static int mp4_cmp_sample(const void *a, const void *b) {
    const struct mp4_sample *x = a, *y = b;
    if (x->hash < y->hash) return -1;
    if (x->hash > y->hash) return 1;
    if (x->size < y->size) return -1;
    if (x->size > y->size) return 1;
    if (x->pts_ms < y->pts_ms) return -1;
    if (x->pts_ms > y->pts_ms) return 1;
    return 0;
}

/* Parse one trak. Returns 1 and hands back its samples when it is an AAC
 * audio track. Every audio track is read: the guest's Alternate Audio setting
 * switches which track's AAC frames reach the DSP, and the picture must follow
 * whichever track the guest is decoding. */
static int mp4_parse_trak(FILE *f, uint64_t tstart, uint64_t tend,
                          struct mp4_sample **out, int *out_n,
                          int *rate_out, int *duration_out) {
    uint64_t mdia_p, mdia_e;
    if (!mp4_child(f, tstart, tend, "mdia", &mdia_p, &mdia_e)) return 0;
    uint64_t mdhd_p = 0, mdhd_e = 0, hdlr_p = 0, hdlr_e = 0, minf_p = 0, minf_e = 0;
    uint64_t pos = mdia_p, pay, pe;
    char t[4];
    while (mp4_next(f, &pos, mdia_e, t, &pay, &pe)) {
        if (!memcmp(t, "mdhd", 4)) { mdhd_p = pay; mdhd_e = pe; }
        else if (!memcmp(t, "hdlr", 4)) { hdlr_p = pay; hdlr_e = pe; }
        else if (!memcmp(t, "minf", 4)) { minf_p = pay; minf_e = pe; }
    }
    if (!mdhd_p || !hdlr_p || !minf_p) return 0;
    size_t n = 0;
    uint8_t *b = mp4_read_box(f, mdhd_p, mdhd_e, &n);
    if (!b || n < 20) { free(b); return 0; }
    int ver = b[0];
    uint32_t timescale = ver == 1 ? (n >= 28 ? be32(b + 20) : 0) : be32(b + 12);
    uint64_t duration = ver == 1 ? (n >= 32 ? be64(b + 24) : 0) : (n >= 20 ? be32(b + 16) : 0);
    free(b);
    b = mp4_read_box(f, hdlr_p, hdlr_e, &n);
    if (!b || n < 12 || memcmp(b + 8, "soun", 4)) { free(b); return 0; }
    free(b);
    if (timescale < 8000 || timescale > 96000) return 0;

    /* AAC tracks usually begin with priming samples excluded by the edit
     * list (media_time > 0). Subtract that so matched PTS is the movie clock
     * the guest's player and the picture share, not the raw media tick. */
    int64_t edit_start = 0;
    uint64_t edts_p, edts_e, elst_p, elst_e;
    if (mp4_child(f, tstart, tend, "edts", &edts_p, &edts_e) &&
        mp4_child(f, edts_p, edts_e, "elst", &elst_p, &elst_e)) {
        size_t en = 0;
        uint8_t *eb = mp4_read_box(f, elst_p, elst_e, &en);
        if (eb && en >= 16 && be32(eb + 4) > 0) {
            if (eb[0] == 1 && en >= 24) {
                int64_t mt = (int64_t)be64(eb + 16);
                if (mt >= 0) edit_start = mt;
            } else if (eb[0] == 0) {
                int32_t mt = (int32_t)be32(eb + 12);
                if (mt >= 0) edit_start = mt;
            }
        }
        free(eb);
    }

    uint64_t stbl_p, stbl_e;
    if (!mp4_child(f, minf_p, minf_e, "stbl", &stbl_p, &stbl_e)) return 0;
    uint8_t *stts = NULL, *stsc = NULL, *stsz = NULL, *stco = NULL;
    size_t stts_n = 0, stsc_n = 0, stsz_n = 0, stco_n = 0;
    int co64 = 0, is_mp4a = 0;
    pos = stbl_p;
    while (mp4_next(f, &pos, stbl_e, t, &pay, &pe)) {
        if (!memcmp(t, "stsd", 4)) {
            size_t sn = 0; uint8_t *sb = mp4_read_box(f, pay, pe, &sn);
            if (sb && sn >= 16) is_mp4a = !memcmp(sb + 12, "mp4a", 4) ||
                                              !memcmp(sb + 12, "enca", 4);
            free(sb);
        }
        else if (!memcmp(t, "stts", 4)) { free(stts); stts = mp4_read_box(f, pay, pe, &stts_n); }
        else if (!memcmp(t, "stsc", 4)) { free(stsc); stsc = mp4_read_box(f, pay, pe, &stsc_n); }
        else if (!memcmp(t, "stsz", 4)) { free(stsz); stsz = mp4_read_box(f, pay, pe, &stsz_n); }
        else if (!memcmp(t, "stco", 4)) {
            free(stco); stco = mp4_read_box(f, pay, pe, &stco_n); co64 = 0;
        } else if (!memcmp(t, "co64", 4)) {
            free(stco); stco = mp4_read_box(f, pay, pe, &stco_n); co64 = 1;
        }
    }
    int ok = 0;
    if (!is_mp4a || !stts || !stsc || !stsz || !stco ||
        stts_n < 8 || stsc_n < 8 || stsz_n < 12 || stco_n < 8) goto out;
    uint32_t stts_cnt = be32(stts + 4), stsc_cnt = be32(stsc + 4);
    uint32_t fixed = be32(stsz + 4), count = be32(stsz + 8);
    if (!stts_cnt || stts_n < 8 + (size_t)stts_cnt * 8) goto out;
    if (!stsc_cnt || stsc_n < 8 + (size_t)stsc_cnt * 12) goto out;
    if (!count || count > 400000 ||
        (!fixed && stsz_n < 12 + (size_t)count * 4)) goto out;
    uint32_t chunks = be32(stco + 4);
    if (!chunks || (co64 ? stco_n < 8 + (size_t)chunks * 8 : stco_n < 8 + (size_t)chunks * 4))
        goto out;

    struct mp4_sample *s = calloc(count, sizeof *s);
    if (!s) goto out;
    uint64_t tick = 0;
    uint32_t si = 0;
    for (uint32_t e = 0; e < stts_cnt && si < count; e++) {
        uint32_t cnt = be32(stts + 8 + (size_t)e * 8);
        uint32_t delta = be32(stts + 8 + (size_t)e * 8 + 4);
        for (uint32_t k = 0; k < cnt && si < count; k++, si++) {
            int64_t tt = (int64_t)tick - edit_start;
            if (tt < 0) tt = 0;
            s[si].pts_ms = (uint32_t)(tt * 1000 / timescale);
            s[si].rate = timescale;
            tick += delta;
        }
    }
    for (; si < count; si++) {
        int64_t tt = (int64_t)tick - edit_start;
        if (tt < 0) tt = 0;
        s[si].pts_ms = (uint32_t)(tt * 1000 / timescale);
        s[si].rate = timescale;
    }

    uint8_t *tmp = NULL;
    size_t tmp_cap = 0;
    uint32_t entry = 0, sidx = 0, hashed = 0;
    int bad = 0;
    /* Hash every audio sample: consecutive silent or identical AAC access
     * units share a hash, and the nearest-PTS hint cannot tell them apart when
     * samples are skipped. Every frame gives the lookup an exact clock. */
    for (uint32_t c = 1; c <= chunks && sidx < count && !bad; c++) {
        while (entry + 1 < stsc_cnt && be32(stsc + 8 + (size_t)(entry + 1) * 12) <= c)
            entry++;
        uint32_t spc = be32(stsc + 8 + (size_t)entry * 12 + 4);
        uint64_t off = co64 ? be64(stco + 8 + (size_t)(c - 1) * 8)
                            : be32(stco + 8 + (size_t)(c - 1) * 4);
        for (uint32_t k = 0; k < spc && sidx < count; k++, sidx++) {
            uint32_t sz = fixed ? fixed : be32(stsz + 12 + (size_t)sidx * 4);
            if (sz == 0 || sz > (4u << 20)) { off += sz; continue; }
            if (sz > tmp_cap) {
                uint8_t *nb = realloc(tmp, sz);
                if (!nb) { bad = 1; break; }
                tmp = nb; tmp_cap = sz;
            }
            if (fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(tmp, 1, sz, f) == sz) {
                s[sidx].hash = mp4_hash(tmp, sz);
                s[sidx].size = sz;
                hashed++;
            }
            off += sz;
        }
    }
    free(tmp);
    if (bad || sidx == 0 || !hashed) { free(s); goto out; }
    *out = s;
    *out_n = (int)count;
    if (!*rate_out) *rate_out = (int)timescale;
    if (!*duration_out && duration > 0)
        *duration_out = (int)(duration * 1000u / timescale);
    ok = 1;
out:
    free(stts); free(stsc); free(stsz); free(stco);
    return ok;
}

/* Build the index for path. Cached when the same file is reopened for a seek. */
static int mp4_prepare(const char *path) {
    if (!path || !*path) return 0;
    if (g_idx_valid && !strcmp(g_idx_path, path)) {
        /* Reopening the same movie (replay after leaving): restore the movie
         * metadata as well as the cached sample table. */
        g_meta_from_file = 1;
        if (g_idx_rate && g_active) {
            g_audio_rate = g_idx_rate;
            g_rate_until = now_ms() + 5000;
        }
        if (g_idx_duration) g_duration = g_idx_duration;
        return 1;
    }
    /* A different file invalidates the old sample table before parsing. */
    if (g_idx_valid || strcmp(g_idx_path, path)) {
        free(g_idx); g_idx = NULL; g_idx_n = 0; g_idx_tracks = 0;
        g_idx_path[0] = 0;
        g_idx_valid = 0;
        g_meta_from_file = 0;
        g_idx_rate = g_idx_duration = 0;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseeko(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    uint64_t size = (uint64_t)ftello(f);
    uint64_t pos = 0, moov_p = 0, moov_e = 0;
    char t[4];
    uint64_t pay, pe;
    while (mp4_next(f, &pos, size, t, &pay, &pe)) {
        if (!memcmp(t, "moov", 4)) { moov_p = pay; moov_e = pe; break; }
    }
    if (!moov_p) { fclose(f); return 0; }
    int rate = 0, duration = 0;
    uint64_t mvhd_p, mvhd_e;
    if (mp4_child(f, moov_p, moov_e, "mvhd", &mvhd_p, &mvhd_e)) {
        size_t n = 0;
        uint8_t *b = mp4_read_box(f, mvhd_p, mvhd_e, &n);
        if (b && n >= 20) {
            int ver = b[0];
            uint32_t ts = ver == 1 ? (n >= 28 ? be32(b + 20) : 0) : be32(b + 12);
            uint64_t dur = ver == 1 ? (n >= 32 ? be64(b + 24) : 0) : (n >= 20 ? be32(b + 16) : 0);
            if (ts >= 1 && dur > 0) duration = (int)(dur * 1000u / ts);
        }
        free(b);
    }
    /* Parse every AAC trak, not only the first: Alternate Audio selects
     * another track and the picture must follow the guest's chosen clock. */
    struct mp4_sample *all = NULL;
    int total = 0, got = 0;
    pos = moov_p;
    while (mp4_next(f, &pos, moov_e, t, &pay, &pe)) {
        if (memcmp(t, "trak", 4)) continue;
        struct mp4_sample *tr = NULL;
        int tn = 0;
        if (!mp4_parse_trak(f, pay, pe, &tr, &tn, &rate, &duration)) continue;
        if (tn > 0 && total <= MAX_AUDIO_SAMPLES - tn) {
            struct mp4_sample *na = realloc(all, (size_t)(total + tn) * sizeof *na);
            if (na) {
                all = na;
                memcpy(all + total, tr, (size_t)tn * sizeof *tr);
                total += tn;
                if (got < MAX_AUDIO_TRACKS) got++;
            }
        }
        free(tr);
    }
    fclose(f);
    if (!got || !all || total <= 0) {
        free(all);
        free(g_idx); g_idx = NULL; g_idx_n = 0; g_idx_tracks = 0;
        return 0;
    }
    qsort(all, (size_t)total, sizeof *all, mp4_cmp_sample);
    free(g_idx);
    g_idx = all;
    g_idx_n = total;
    g_idx_tracks = got;
    snprintf(g_idx_path, sizeof g_idx_path, "%s", path);
    g_idx_valid = 1;
    g_meta_from_file = 1;
    g_idx_rate = rate;
    g_idx_duration = duration;
    if (duration > 0) g_duration = duration;
    /* Do not touch the live I2S rate yet: a library scan may be opening a
     * movie file while music plays. The VPU trigger or classic_start enables
     * the movie rate once the guest is actually in its player. */
    if (g_audio_rate && g_active) g_rate_until = now_ms() + 5000;
    const char *lag = getenv("VPOD_AV_LAG_MS");
    if (lag && *lag) {
        long v = strtol(lag, NULL, 10);
        if (v >= 0 && v <= 2000) g_av_lag_ms = v;
    }
    fprintf(stderr, "video: mp4 audio index: %d samples from %d audio track(s), %d Hz, duration %d ms, av lag %lld ms\n",
            g_idx_n, g_idx_tracks, g_idx_rate, g_duration, g_av_lag_ms);
    return 1;
}

/* hint selects between identical repeated frames (silence) by the expected
 * next presentation time; pass -1 when there is no prior position. */
static int mp4_lookup(const uint8_t *data, uint32_t len, int hint, int *pts, int *rate) {
    if (!g_idx_valid || !g_idx || g_idx_n <= 0 || !len) return 0;
    uint64_t h = mp4_hash(data, len);
    int lo = 0, hi = g_idx_n - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        const struct mp4_sample *s = &g_idx[mid];
        if (h < s->hash) hi = mid - 1;
        else if (h > s->hash) lo = mid + 1;
        else {
            int a = mid, b = mid;
            while (a > 0 && g_idx[a - 1].hash == h) a--;
            while (b + 1 < g_idx_n && g_idx[b + 1].hash == h) b++;
            int found = 0, best = 0, best_i = 0, best_dist = 0;
            for (int i = a; i <= b; i++) {
                if (g_idx[i].size != len) continue;
                int p = (int)g_idx[i].pts_ms;
                int d = hint < 0 ? 0 : (p > hint ? p - hint : hint - p);
                if (!found || d < best_dist) { found = 1; best = p; best_i = i; best_dist = d; }
            }
            if (found) {
                *pts = best;
                if (rate) *rate = (int)g_idx[best_i].rate;
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

/* Film time of the sound at the guest's audio output now, or -1 while the
 * guest's audio clock is not known yet. Before the first decoded frame
 * reaches the output (the guest's silent pre-roll) the film is at its start,
 * 0: the picture holds there until the sound does. */
static long long audio_out_now_ms(long long now) {
    if (g_out_valid) {
        long long adv = now - g_out_at;
        if (adv < 0) adv = 0;
        if (g_out_step_ms > 0 && adv > g_out_step_ms) adv = g_out_step_ms;
        return (long long)g_out_ms + adv;
    }
    if (g_audio_pts_valid && g_match_rate && g_decoded_frames > 0) return 0;
    return -1;
}

/* FNV-1a over the first DEC_SIG_BYTES of a PCM item, and whether any of
 * those bytes is non-zero (the player's pre-roll is digital silence). */
static uint64_t pcm_sig(const void *pcm, unsigned frames, int *silent) {
    const uint8_t *p = pcm;
    size_t total = (size_t)frames * 4u;
    size_t n = total > DEC_SIG_BYTES ? DEC_SIG_BYTES : total;
    uint64_t h = 1469598103934665603ULL;
    int quiet = 1;
    for (size_t i = 0; i < total; i++)
        if (p[i]) { quiet = 0; break; }
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    if (silent) *silent = quiet;
    return h;
}

void video_note_decoded(unsigned frames, const void *pcm) {
    if (!g_match_pending) return;
    g_match_pending = 0;
    if (!frames || !g_match_rate) return;
    g_decoded_frames += frames;
    g_audio_end_ms = g_match_pts + (int)((long long)frames * 1000 / g_match_rate);
    if (pcm) {
        struct dec_slot *s = &g_dec[g_dec_n % DEC_RING];
        s->hash = pcm_sig(pcm, frames, &s->silent);
        s->pts = g_match_pts;
        s->cum = g_decoded_frames;
        s->valid = 1;
        g_dec_n++;
    }
}

/* The guest's I2S/DMA output is playing `frames` stereo frames at `rate` Hz.
 * The first item that matches a non-silent decoded movie frame anchors the
 * clock at that frame's film time; after that the clock follows the decoded
 * stream less the frames still buffered ahead of the output. */
void video_note_audio_out(const void *pcm, unsigned frames, unsigned rate) {
    if (!frames || !g_audio_pts_valid || !g_match_rate) return;
    if (rate < 8000 || rate > 96000 || (int)rate != g_match_rate) return;
    if (g_decoded_frames <= 0) return;
    long long now = now_ms();
    if (!g_out_anchored && pcm) {
        int silent = 1;
        uint64_t h = pcm_sig(pcm, frames, &silent);
        if (!silent) {
            for (unsigned k = 0; k < g_dec_n && k < DEC_RING; k++) {
                const struct dec_slot *s = &g_dec[(g_dec_n - 1 - k) % DEC_RING];
                if (!s->valid || s->silent || s->hash != h) continue;
                g_out_ms = s->pts;
                g_out_at = now;
                g_out_step_ms = (int)((long long)frames * 1000 / g_match_rate);
                g_out_frames = s->cum;
                g_out_valid = 1;
                g_out_anchored = 1;
                return;
            }
        }
        if (!g_out_valid) {
            if (++g_out_misses < AV_ANCHOR_MISSES) return;
            /* Content never matched (a guest that scales or mixes its own
             * PCM): fall back to the decoded-less-played count. */
        }
    }
    long long buffered = g_decoded_frames - g_out_frames;
    long long ms = (long long)g_audio_end_ms - buffered * 1000 / g_match_rate;
    if (ms < 0) ms = 0;
    g_out_ms = (int)ms;
    g_out_at = now;
    g_out_step_ms = (int)((long long)frames * 1000 / g_match_rate);
    g_out_valid = 1;
    g_out_frames += frames;
}

static void sound_clock_reset(void) {
    g_match_pending = 0;
    g_match_pts = 0;
    g_match_rate = 0;
    g_audio_end_ms = 0;
    g_decoded_frames = 0;
    g_out_frames = 0;
    g_out_ms = 0;
    g_out_at = 0;
    g_out_step_ms = 0;
    g_out_valid = 0;
    g_out_anchored = 0;
    g_out_misses = 0;
    g_dec_n = 0;
    memset(g_dec, 0, sizeof g_dec);
}

void video_note_vpu(void) {
    if (!g_idx_valid || !g_idx_rate) return;
    g_audio_rate = g_idx_rate;
    g_rate_until = now_ms() + 5000;
}

void video_note_aac(const uint8_t *data, uint32_t len) {
    g_aac_jobs++;
    g_match_pending = 0;
    int pts, rate = 0;
    int hint = g_audio_pts_valid ? g_last_audio_pts + 22 : -1;
    if (!mp4_lookup(data, len, hint, &pts, &rate)) {
        if (g_aac_jobs == 200 && !g_aac_matched)
            fprintf(stderr, "video: warning: no AAC frame matched the mp4 index (last len %u)\n", len);
        return;
    }
    if (!g_aac_matched)
        fprintf(stderr, "video: audio clock matched first frame at %d ms\n", pts);
    g_aac_matched++;
    g_match_pending = 1;
    g_match_pts = pts;
    g_match_rate = rate >= 8000 && rate <= 96000 ? rate : (g_audio_rate ? g_audio_rate : 48000);
    long long now = now_ms();
    /* Alternate Audio can switch to a track with its own sample rate: keep
     * the output at the rate of the track the guest is actually decoding. */
    if (rate >= 8000 && rate <= 96000 && rate != g_audio_rate) {
        g_audio_rate = rate;
        g_rate_until = now + 5000;
    }
    int first = !g_audio_pts_valid;
    int jump = 0;
    if (!first) {
        long long elapsed = now - g_audio_pts_at;
        if (pts < g_last_audio_pts - 50 || pts > g_last_audio_pts + 320)
            jump = 1;
        else if (elapsed >= 0 && elapsed < 300) {
            long long drift = (long long)(pts - g_last_audio_pts) - elapsed;
            if (drift > 180 || drift < -180) jump = 1;
        }
    }
    if (jump) {
        fprintf(stderr, "video: guest audio jump %d -> %d ms\n", g_last_audio_pts, pts);
        sound_clock_reset();
        g_match_pending = 1;
        g_match_pts = pts;
        g_match_rate = rate >= 8000 && rate <= 96000 ? rate : (g_audio_rate ? g_audio_rate : 48000);
        if (g_active) g_sync_target_ms = pts;
        else g_start_hint_ms = pts > g_av_lag_ms ? pts - (int)g_av_lag_ms : 0;
    } else if (!g_active) {
        g_start_hint_ms = pts > g_av_lag_ms ? pts - (int)g_av_lag_ms : 0;
    } else if (first && pts > 500) {
        /* The player started mid-film or the helper began well after the
         * guest's first AAC job: move the picture to the guest's clock. */
        fprintf(stderr, "video: first guest audio frame at %d ms; aligning picture\n", pts);
        g_sync_target_ms = pts;
    }
    g_last_audio_pts = pts;
    g_audio_pts_ms = pts;
    g_audio_pts_at = now;
    g_audio_pts_valid = 1;
}

/* The runtime's tmp may sit on a read-only mount (the conduit points it at
 * /media/sd/.vpod/run/ipod): a fifo needs a writable directory, so fall back
 * to the runner's own tmp or /tmp when the first choice refuses it. */
static int make_fifo(void) {
    const char *dirs[] = { getenv("RUNNER_TMP"), "/data/local/tmp/", "/tmp/" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        const char *d = dirs[i];
        if (!d || !*d) continue;
        snprintf(g_fifo, sizeof g_fifo, "%s/video.fifo", d);
        snprintf(g_meta, sizeof g_meta, "%s/video.meta", d);
        unlink(g_fifo);
        unlink(g_meta);
        if (mkfifo(g_fifo, 0666) == 0) {
            chmod(g_fifo, 0666);
            return 0;
        }
    }
    return -1;
}

/* The guest's select payload is a passthru stream, not a file; the media
 * service owns the file identity (see media.h). */
void video_select(const char *payload) {
    video_stop();
    media_select(payload);
}

static void read_meta(void) {
    char buf[256];
    int fd = open(g_meta, O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    const char *p = strstr(buf, "duration_ms=");
    if (p) {
        int d = atoi(p + 12);
        if (d > 0) g_duration = d;
    }
    /* The guest sends the movie's AAC frames to its DSP without changing its
     * codec clock; the file's audio rate is what those frames carry. */
    const char *q = strstr(buf, "audio_rate=");
    if (q) {
        int r = atoi(q + 11);
        if (r >= 8000 && r <= 96000) {
            g_audio_rate = r;
            g_rate_until = now_ms() + 5000;
        }
    }
}

/* 1 when this host has the podium-video helper the alternative film path
 * spawns: $PODIUM_VIDEO, or the packaged /data/podium/bin/podium-video. A
 * host without one lets the guest's own VPU decode the film instead. */
int video_host_helper_available(void) {
    const char *helper = getenv("PODIUM_VIDEO");
    if (!helper || !*helper) helper = "/data/podium/bin/podium-video";
    return access(helper, X_OK) == 0;
}

/* Start the decoder on the file the media named, at start_ms into the film. */
static int decode_start_at(int start_ms) {
    g_started_pts_ms = start_ms > 0 ? start_ms : 0;
    if (make_fifo() < 0) {
        fprintf(stderr, "video: no writable tmp for the video fifo\n");
        return -1;
    }
    g_fd = open(g_fifo, O_RDONLY | O_NONBLOCK);
    if (g_fd < 0) {
        fprintf(stderr, "video: cannot open %s: %s\n", g_fifo, strerror(errno));
        return -1;
    }
    if (!g_in) {
        g_in = malloc((size_t)MAX_W * MAX_H * 2 + FRAME_HDR);
        g_frame = malloc((size_t)MAX_W * MAX_H * 2);
        if (!g_in || !g_frame) { close(g_fd); g_fd = -1; return -1; }
    }
    g_in_len = 0;
    g_frames = g_seq = 0;
    g_hold_frame = 0;
    g_host_pts_ms = -1;
    if (!g_meta_from_file) {
        g_duration = 0;
        g_audio_rate = 0;
    } else if (g_audio_rate) {
        g_rate_until = now_ms() + 5000;
    }
    g_eof = g_paused = 0;
    g_paused_total = 0;
    g_dsp_jobs = 0;
    g_dsp_job_at = 0;
    g_started_wall = now_ms();
    g_started = g_started_wall - start_ms;

    g_pid = fork();
    if (g_pid == 0) {
        /* The helper gets only stdio: no runner descriptor outlives it. */
#ifdef __linux__
        prctl(PR_SET_PDEATHSIG, SIGKILL);   /* no stopped orphan after a runner restart */
#endif
        cloexec_from(3);
        const char *helper = getenv("PODIUM_VIDEO");
        if (!helper || !*helper) helper = "/data/podium/bin/podium-video";
        char arg[32], origin[32];
        snprintf(arg, sizeof arg, "%d", start_ms > 0 ? start_ms : 0);
        /* CLOCK_MONOTONIC origin of this start/seek: the helper catch-up
         * deadline is anchored here, not at the helper's later loop entry. */
        snprintf(origin, sizeof origin, "%lld", (long long)g_started_wall);
        const char *mode = g_yuv_sink ? "yuv" : "rgb";
        execl(helper, "podium-video", g_file, g_fifo, g_meta, arg, origin, mode, (char *)NULL);
        fprintf(stderr, "video: cannot run %s: %s\n", helper, strerror(errno));
        _exit(127);
    }
    if (g_pid < 0) {
        fprintf(stderr, "video: fork failed: %s\n", strerror(errno));
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    g_active = 1;
    if (g_host_hook) g_host_hook(1);
    fprintf(stderr, "video: decoding %s from %d ms (pid %d)\n", g_file, start_ms, (int)g_pid);
    return 0;
}

static int decode_start(void) { return decode_start_at(0); }

/* The select only arms the wait; decode_start runs when the media names a
 * file (or the wait ends and the fallback is used). */
int video_start(void) {
    if (g_active) return 0;                 /* already decoding; mp_play resumes it */
    video_stop();
    g_pending = 1;
    g_pending_serial = media_serial();
    g_pending_at = now_ms();
    fprintf(stderr, "video: waiting for the guest's movie read\n");
    return 0;
}

/* Resume or replay: mp_play is not a new selection, so the media's last movie
 * read is the film and the status can report it at once. */
int video_play(void) {
    if (g_pending) return 0;                /* the select's wait owns the start */
    if (g_active) return 0;                 /* paused: video_pause(0) resumes it */
    video_stop();
    if (media_current(g_file, sizeof g_file) < 0) return -1;
    return decode_start();
}

/* Stop the helper but keep the movie's audio rate and guest clock: a seek or
 * a restart swaps the decoder inside the same film. */
static void stop_decoder(void) {
    if (g_pid > 0) {
        kill(g_pid, SIGCONT);
        kill(g_pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            if (waitpid(g_pid, NULL, WNOHANG) == g_pid) { g_pid = -1; break; }
            usleep(10000);
        }
        if (g_pid > 0) {
            kill(g_pid, SIGKILL);
            waitpid(g_pid, NULL, 0);
            g_pid = -1;
        }
    }
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
    if (g_fifo[0]) unlink(g_fifo);
    if (g_meta[0]) unlink(g_meta);
    g_active = g_paused = g_eof = 0;
    g_in_len = 0;
    g_hold_frame = 0;
    g_host_pts_ms = -1;
}

void video_stop(void) {
    g_pending = 0;
    stop_decoder();
    if (g_host_hook) g_host_hook(0);
    g_audio_rate = 0;
    g_rate_until = 0;
    g_audio_pts_valid = 0;
    g_audio_pts_ms = 0;
    g_last_audio_pts = 0;
    g_sync_target_ms = -1;
    g_start_hint_ms = 0;
    sound_clock_reset();
}

/* Restart the same file while keeping the panel's host ownership across the
 * swap: the guest drops/clears its YUV plane on a seek or a reopen, and
 * showing that raw buffer in the gap is the green flash. */
static int video_restart_at(int ms) {
    if (!g_file[0]) return -1;
    stop_decoder();
    g_restart_at = now_ms();
    g_sync_target_ms = -1;
    return decode_start_at(ms);
}

void video_pause(int on) {
    if (g_pid <= 0) return;
    if (on && !g_paused) {
        kill(g_pid, SIGSTOP);
        g_paused = 1;
        g_paused_at = now_ms();
    } else if (!on && g_paused) {
        kill(g_pid, SIGCONT);
        g_paused = 0;
        g_paused_total += now_ms() - g_paused_at;
    }
}

int video_paused(void) { return g_paused; }

int video_seek(int ms) {
    if (!g_active && g_pid <= 0) return -1;
    if (!g_file[0]) return -1;
    if (ms < 0) ms = 0;
    if (g_duration > 0 && ms > g_duration) ms = g_duration;
    int paused = g_paused;
    stop_decoder();
    if (decode_start_at(ms) < 0) return -1;
    if (paused) video_pause(1);
    fprintf(stderr, "video: seek to %d ms%s\n", ms, paused ? " (paused)" : "");
    return 0;
}
int video_active(void) { return g_active; }
int video_audio_rate(void) {
    if (!g_audio_rate) return 0;
    if (g_active || (g_rate_until && now_ms() < g_rate_until)) return g_audio_rate;
    return 0;
}
void video_set_sink(int (*sink)(const uint8_t *, int, int)) { g_sink = sink; }
void video_set_yuv_sink(int (*sink)(const uint8_t *, int, int)) { g_yuv_sink = sink; }
void video_set_host_hook(void (*hook)(int)) { g_host_hook = hook; }
unsigned video_frames(void) { return (unsigned)g_frames; }

int video_duration_ms(void) { return g_duration; }

int video_elapsed_ms(void) {
    /* At the end of the film the player shows the full duration, not a clock
     * that keeps running past it (the decoder has already stopped). */
    if (g_eof) return g_duration;
    if (!g_active) return 0;
    long long e = (g_paused ? g_paused_at : now_ms()) - g_started - g_paused_total;
    if (e < 0) e = 0;
    /* the movie plays once: the clock stops at the duration, it does not wrap */
    if (g_duration > 0 && e > g_duration) e = g_duration;
    return (int)e;
}

const char *video_state(void) {
    if (g_active) return g_paused ? "suspended" : "playing";
    return g_eof ? "eof" : "idle";
}

/* a whole frame: header + RGB565, in g_in */
static int take_frame(void) {
    while (g_in_len >= FRAME_HDR) {
        uint32_t magic = rd32(g_in);
        int is_yuv = magic == FRAME_MAGIC_YUV;
        if (magic != FRAME_MAGIC && !is_yuv) { g_in_len = 0; return 0; }
        uint32_t w = rd16(g_in + 4), h = rd16(g_in + 6);
        if (w == 0 || h == 0 || w > MAX_W || h > MAX_H ||
            (is_yuv && ((w & 1) || (h & 1)))) { g_in_len = 0; return 0; }
        size_t need = FRAME_HDR + (is_yuv ? (size_t)w * h * 3 / 2 : (size_t)w * h * 2);
        if (g_in_len < need) return 0;
        int pts = (int)rd32(g_in + 12);
        /* Follow the guest's own sound clock when an index is available: the
         * film time of the audio leaving the guest, less the host's output
         * latency. A frame ahead of the speaker waits in g_in; a frame far
         * behind is dropped. Before the output clock starts (the guest's
         * look-ahead queue is still filling) the decoded stream less the
         * frames buffered ahead of the output gives the same position. */
        if (g_active && g_audio_pts_valid) {
            long long now = now_ms();
            long long out_now = audio_out_now_ms(now);
            long long audible;
            if (out_now >= 0) {
                audible = out_now - g_av_lag_ms;
            } else {
                long long adv = now - g_audio_pts_at;
                if (adv < 0) adv = 0;
                if (adv > 120) adv = 120;
                audible = (long long)g_audio_pts_ms - g_av_lag_ms + adv;
            }
            if (audible < 0) audible = 0;
            if (pts > audible + AV_LEAD_MS) {
                static long long hold_log_at;
                g_hold_frame = 1;
                if (now - hold_log_at >= 1000) {
                    hold_log_at = now;
                    fprintf(stderr, "video: hold pts %d audible %lld audio %d host %d\n",
                            pts, audible, g_audio_pts_ms, g_host_pts_ms);
                }
                return (int)g_frames;
            }
            g_hold_frame = 0;
            if (!g_paused && pts < audible - 400) {
                static long long drop_log_at;
                if (now - drop_log_at >= 1000) {
                    drop_log_at = now;
                    fprintf(stderr, "video: drop pts %d audible %lld audio %d host %d\n",
                            pts, audible, g_audio_pts_ms, g_host_pts_ms);
                }
                g_seq++; g_frames++;
                memmove(g_in, g_in + need, g_in_len - need);
                g_in_len -= need;
                continue;
            }
        } else {
            g_hold_frame = 0;
        }
        if (is_yuv && !g_yuv_sink) {
            /* No YUV consumer (VideoCore path): the helper is asked for RGB
             * there, so this is only a mismatched external helper. */
            g_seq++; g_frames++;
            memmove(g_in, g_in + need, g_in_len - need);
            g_in_len -= need;
            continue;
        }
        memcpy(g_frame, g_in + FRAME_HDR, is_yuv ? (size_t)w * h * 3 / 2 : (size_t)w * h * 2);
        int sink = is_yuv ? g_yuv_sink(g_frame, (int)w, (int)h)
                          : (g_sink ? g_sink(g_frame, (int)w, (int)h) : 0);
        if (sink < 0) {
            /* -1: no active movie plane yet; -2: the guest points the video
             * plane at a different layout (leaving the picture for a menu
             * backdrop or art). Drop frames and let video_classic_tick decide:
             * a brief plane transition during seek must not stop the decoder,
             * while a menu keeps the plane away long enough for it to stop. */
            if (sink == -2 && !g_no_plane) {
                g_no_plane = 1;
                fprintf(stderr, "video: Classic plane layout changed; holding frames\n");
            } else if (!g_no_plane) {
                g_no_plane = 1;
                fprintf(stderr, "video: Classic plane is not active; dropping frames\n");
            }
            g_seq++;
            g_frames++;
            memmove(g_in, g_in + need, g_in_len - need);
            g_in_len -= need;
            continue;
        }
        g_no_plane = 0;
        if (sink == 0 && !is_yuv)
            frameout_send(g_frame, w, h, w * 2, 2);
        g_host_pts_ms = pts;
        g_seq++;
        g_frames++;
        if (g_frames == 1 || g_frames % 15 == 0)
            fprintf(stderr, "video: frame %u on the panel (%ux%u, seq %u, pts %d ms)\n",
                    (unsigned)g_frames, w, h, g_seq, pts);
        memmove(g_in, g_in + need, g_in_len - need);
        g_in_len -= need;
    }
    return (int)g_frames;
}

/* Start on the movie the guest's disk read named. The plane is raised by
 * boot art, menu pane backdrops and the movie player alike, so the read is
 * what names a film. */
static void classic_start(void) {
    stop_decoder();
    if (media_current(g_file, sizeof g_file) < 0)
        return;
    if (mp4_prepare(g_file)) {
        if (g_idx_rate) g_audio_rate = g_idx_rate;
        g_rate_until = now_ms() + 5000;
    }
    int start = g_start_hint_ms;
    if (g_audio_pts_valid) {
        long long out_now = audio_out_now_ms(now_ms());
        if (out_now >= 0)
            start = out_now > g_av_lag_ms ? (int)(out_now - g_av_lag_ms) : 0;
    }
    g_start_hint_ms = 0;
    g_sync_target_ms = -1;
    if (start > 0)
        fprintf(stderr, "video: starting picture at %d ms to match guest audio\n", start);
    decode_start_at(start);
}

void video_classic_tick(int plane_active, int plane_valid, uint64_t dsp_jobs) {
    int serial = media_serial();
    long long now = now_ms();

    if (serial != g_classic_serial) {
        g_classic_serial = serial;
        /* A movie-file read names the picture. Library scans read the movie
         * file too, so the read only arms a start for a short window; a plane
         * that rises later without a fresh read is a menu backdrop and must
         * not start the last film the guest happened to scan. */
        if (serial > 0) {
            g_classic_read_at = now;
            g_classic_read_serial = serial;
            char path[sizeof g_file];
            if (media_current(path, sizeof path) == 0) {
                int changed = strcmp(path, g_file) != 0;
                if (changed) {
                    if (g_active) {
                        fprintf(stderr, "video: guest opened another movie: %s\n", path);
                        stop_decoder();
                        if (g_host_hook) g_host_hook(0);
                    }
                    g_audio_pts_valid = 0;
                    g_audio_pts_ms = 0;
                    g_last_audio_pts = 0;
                    g_sync_target_ms = -1;
                    g_start_hint_ms = 0;
                    g_plane_lost_at = 0;
                    sound_clock_reset();
                }
                if (changed || !g_idx_valid) {
                    snprintf(g_file, sizeof g_file, "%s", path);
                    mp4_prepare(path);
                }
            }
            if (g_active) {
                g_classic_started_serial = serial;
                /* The movie player re-reads the file header on the way into a
                 * seek or replay. With an audio index the guest's AAC clock
                 * carries the new position, so do not reset the picture to 0.
                 * Without an index (or for a video-only file) keep the old
                 * restart in the same tick, so the plane never shows the
                 * guest's cleared YUV buffer (green/blank). */
                if (!g_idx_valid && plane_active && now - g_restart_at >= 250) {
                    int ms = 0;
                    fprintf(stderr, "video: guest reopened the movie; restarting at %d ms\n", ms);
                    video_restart_at(ms);
                } else if (g_idx_valid) {
                    fprintf(stderr, "video: guest re-read movie; keeping picture on audio clock\n");
                }
            }
        } else {
            g_classic_read_at = 0;
            g_classic_read_serial = 0;
        }
    }

    if (s5l8702_vpu_on()) return;       /* the guest decodes and shows its film itself */

    /* The guest audio decoder matched a new AAC timestamp (seek or replay).
     * Move the host decoder there before the next frame is displayed. */
    if (g_sync_target_ms >= 0) {
        int target = g_sync_target_ms;
        if (g_active && g_pid > 0 && plane_active) {
            g_sync_target_ms = -1;
            int start = target > g_av_lag_ms ? target - (int)g_av_lag_ms : 0;
            int have = g_host_pts_ms >= 0 ? g_host_pts_ms : g_started_pts_ms;
            if (abs(start - have) > 200) {
                fprintf(stderr, "video: sync picture to guest audio %d ms (from %d ms; decoder at %d ms)\n",
                        target, start, have);
                video_restart_at(start);
            }
        } else if (!g_active) {
            g_sync_target_ms = -1;
            g_start_hint_ms = target > g_av_lag_ms ? target - (int)g_av_lag_ms : 0;
        }
        /* else: decoder restarting or plane between buffers; keep target */
    }

    if (!g_active && plane_active && g_classic_read_at &&
        g_classic_read_serial != g_classic_started_serial &&
        now - g_classic_read_at <= CLASSIC_START_WINDOW_MS) {
        g_classic_started_serial = g_classic_read_serial;
        classic_start();
    }

    /* A seek can stop the decoder (plane realloc, DSP jobs pause) without a
     * new movie read. Fresh AAC or a pending seek target restarts the picture
     * at the guest clock so audio does not run on over a blank plane. */
    if (!g_active && !g_eof && plane_active && g_file[0] && g_idx_valid &&
        (g_sync_target_ms >= 0 ||
         (g_audio_pts_valid && now - g_audio_pts_at < 500))) {
        classic_start();
    }

    if (g_active) {
        if (plane_active) {
            g_plane_lost_at = 0;
        } else {
            /* The movie player drops the plane when the guest leaves. Bridge a
             * one-frame transition, then stop promptly so the decoder cannot
             * paint a menu pane or keep running behind another screen. */
            if (!g_plane_lost_at) g_plane_lost_at = now + CLASSIC_PLANE_LOST_MS;
            else if (now >= g_plane_lost_at) {
                g_plane_lost_at = 0;
                video_stop();
            }
        }
    } else {
        g_plane_lost_at = 0;
    }

    /* The guest pauses a film by stopping its audio DSP jobs (Play/Pause key)
     * and resumes them on the second press. Freeze the host picture with the
     * guest's pause, so the frames do not run on while the clock stands. A
     * stale job count on a plane with no host frame means the guest has left
     * the player for another screen (Ken Burns art, menu backdrop): stop. */
    if (g_active && g_pid > 0 && plane_active) {
        if (!g_dsp_job_at) {
            g_dsp_jobs = dsp_jobs;
            g_dsp_job_at = now;
        } else if (dsp_jobs != g_dsp_jobs) {
            g_dsp_jobs = dsp_jobs;
            g_dsp_job_at = now;
        }
        /* Grace is wall time since this helper started, not film PTS: a seek
         * backdates g_started by start_ms, which would skip the 1.5 s window
         * and stop the decoder on the first tick while the plane is reallocating. */
        if (now - g_started_wall >= 1500 && now - g_dsp_job_at >= 700) {
            if (!plane_valid && !s5l8702_video_layout_held()) video_stop();
            else video_pause(1);
        } else if (now - g_dsp_job_at < 700) {
            video_pause(0);
        }
    }
    video_poll();
}

void video_drain(void) {
    if (g_fd < 0) return;
    for (;;) {
        if (g_in_len >= FRAME_HDR) {
            take_frame();
            if (g_hold_frame) break;
        }
        ssize_t n = read(g_fd, g_in + g_in_len,
                         (size_t)MAX_W * MAX_H * 2 + FRAME_HDR - g_in_len);
        if (n > 0) { g_in_len += (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        break;
    }
}

void video_poll(void) {
    if (g_pending) {
        /* the guest read a movie file after the select, or gave none in time */
        if (media_serial() != g_pending_serial || now_ms() - g_pending_at >= PENDING_MS) {
            g_pending = 0;
            if (media_file(g_file, sizeof g_file) < 0) {
                fprintf(stderr, "video: no movie to play\n");
            } else {
                decode_start();
            }
        }
    }
    if (g_active && g_pid > 0 && (!g_duration || !g_audio_rate)) read_meta();
    video_drain();
    if (g_pid > 0) {
        int status;
        if (waitpid(g_pid, &status, WNOHANG) == g_pid) {
            g_pid = -1;
            if (g_fd >= 0) { close(g_fd); g_fd = -1; }
            if (g_active) {
                g_active = 0;
                g_eof = 1;
                if (g_host_hook) g_host_hook(0);
                fprintf(stderr, "video: decoder ended after %u frames\n", (unsigned)g_frames);
                /* The guest's audio clock stays at the end of the old film;
                 * clear it so a replay or the next movie starts from its own
                 * first AAC frame instead of the old duration. */
                g_audio_pts_valid = 0;
                g_audio_pts_ms = 0;
                g_last_audio_pts = 0;
                g_sync_target_ms = -1;
                g_start_hint_ms = 0;
                sound_clock_reset();
            }
        }
    }
}
