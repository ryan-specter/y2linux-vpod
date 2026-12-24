/*
 * podium-wireless-tap — copy the player's PCM to the wireless sender.
 *
 * Reborn and the guest's aplay both reach the speaker through libasound.
 * This shared object is preloaded into those processes only; it observes
 * snd_pcm_writei() and snd_pcm_mmap_writei() and sends each block, unchanged
 * and non-blocking, to /run/podium/wireless.sock. The real write is always
 * called, so the speaker keeps playing whether or not a sender is running.
 *
 * It deliberately does not change the PCM format, rate or channel count, and
 * it never waits for the network. The receiver validates the format; an
 * unopened socket is not an error and costs one failed sendto().
 *
 * Build: arm-none-linux-gnueabihf-gcc -O2 -Wall -Wextra -shared -fPIC \
 *        -o podium-wireless-tap.so podium-wireless-tap.c -ldl
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define TAP_SOCKET "/run/podium/wireless.sock"
#define TAP_MAGIC  0x31545057u          /* "WPT1"; catches a foreign datagram */
#define TAP_FRAMES 352                  /* one AirPlay frame: 8 ms at 44.1 kHz */
#define TAP_RATE   44100
#define TAP_CHANNELS 2
#define TAP_FORMAT 0                    /* 0 = S16_LE, the player's only rate */

/* The part of libasound's ABI this tap needs. These are opaque to callers. */
typedef struct snd_pcm snd_pcm_t;
typedef long snd_pcm_sframes_t;
typedef unsigned long snd_pcm_uframes_t;

struct tap_header {
    uint32_t magic;
    uint16_t rate;
    uint8_t channels;
    uint8_t format;
    uint32_t frames;
};

static int tap_fd = -1;
static int tap_tried;
static snd_pcm_sframes_t (*real_writei)(snd_pcm_t *, const void *, snd_pcm_uframes_t);
static snd_pcm_sframes_t (*real_mmap_writei)(snd_pcm_t *, const void *, snd_pcm_uframes_t);

/* Send one block in AirPlay-sized pieces. A larger write (aplay can hand over
 * a whole period) is split so the receiver can start before the block ends.
 * Every failure is ignored: audio must never stop because the network did. */
static void tap_send(const void *buf, snd_pcm_uframes_t frames)
{
    struct sockaddr_un sa;
    const uint8_t *pcm = buf;
    uint8_t packet[sizeof(struct tap_header) + TAP_FRAMES * 4];
    struct tap_header *h = (struct tap_header *)packet;

    if (!tap_tried) {
        tap_tried = 1;
        tap_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    }
    if (tap_fd < 0 || !frames)
        return;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, TAP_SOCKET, sizeof(sa.sun_path) - 1);
    sa.sun_path[sizeof(sa.sun_path) - 1] = 0;

    h->magic = TAP_MAGIC;
    h->rate = TAP_RATE;
    h->channels = TAP_CHANNELS;
    h->format = TAP_FORMAT;
    for (snd_pcm_uframes_t done = 0; done < frames; done += TAP_FRAMES) {
        snd_pcm_uframes_t n = frames - done;
        if (n > TAP_FRAMES)
            n = TAP_FRAMES;
        h->frames = (uint32_t)n;
        memcpy(packet + sizeof(*h), pcm + (size_t)done * 4, (size_t)n * 4);
        sendto(tap_fd, packet, sizeof(*h) + (size_t)n * 4,
               MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&sa, sizeof(sa));
    }
}

/* Intercept the two ways an application can submit PCM. Both symbols exist in
 * the device's libasound; a caller that never uses one simply never reaches it. */
snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *buf, snd_pcm_uframes_t frames)
{
    if (!real_writei)
        real_writei = (snd_pcm_sframes_t (*)(snd_pcm_t *, const void *, snd_pcm_uframes_t))
                      dlsym(RTLD_NEXT, "snd_pcm_writei");
    if (!real_writei)
        return -ENOSYS;
    tap_send(buf, frames);
    return real_writei(pcm, buf, frames);
}

snd_pcm_sframes_t snd_pcm_mmap_writei(snd_pcm_t *pcm, const void *buf, snd_pcm_uframes_t frames)
{
    if (!real_mmap_writei)
        real_mmap_writei = (snd_pcm_sframes_t (*)(snd_pcm_t *, const void *, snd_pcm_uframes_t))
                           dlsym(RTLD_NEXT, "snd_pcm_mmap_writei");
    if (!real_mmap_writei)
        return -ENOSYS;
    tap_send(buf, frames);
    return real_mmap_writei(pcm, buf, frames);
}
