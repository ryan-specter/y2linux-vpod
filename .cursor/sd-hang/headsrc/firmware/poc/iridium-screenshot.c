/*
 * iridium-screenshot: save the Y2 panel as a PNG in the vPod Photos folder.
 *
 * Reads /dev/fb0 (the panel the Iridium menu and the iPod guest draw into)
 * and writes a 24-bit RGB PNG to /data/podium/screenshots/. Then asks
 * iridium-vpod to copy the queue into the vPod drive's /Photos folder; while
 * the iPod guest owns the drive, the copy stays queued and is flushed when
 * the guest stops. The PNG uses stored deflate blocks, so this tool needs no
 * zlib or PNG library and builds static with the other small tools.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define OUT_DIR "/data/podium/screenshots"

static uint32_t crc_table[256];

static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static uint32_t adler32_buf(const uint8_t *p, size_t n)
{
    uint32_t a = 1, b = 0;
    while (n--) {
        a = (a + *p++) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int write_chunk(FILE *f, const char *type, const uint8_t *data, size_t len)
{
    uint8_t h[8];
    be32(h, (uint32_t)len);
    memcpy(h + 4, type, 4);
    if (fwrite(h, 1, 8, f) != 8)
        return -1;
    if (len && fwrite(data, 1, len, f) != len)
        return -1;
    /* CRC covers type and data. */
    uint32_t crc = 0xffffffffu;
    for (int i = 0; i < 4; i++)
        crc = crc_table[(crc ^ (uint8_t)type[i]) & 0xff] ^ (crc >> 8);
    for (size_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
    crc ^= 0xffffffffu;
    uint8_t cb[4];
    be32(cb, crc);
    return fwrite(cb, 1, 4, f) == 4 ? 0 : -1;
}

/* Write a stored-deflate zlib stream (no compression, no library). */
static int write_idat(FILE *f, const uint8_t *raw, size_t rawlen)
{
    uint8_t zhead[2] = { 0x78, 0x01 };
    uint32_t adler = adler32_buf(raw, rawlen);
    uint8_t tail[4];
    be32(tail, adler);
    size_t outlen = 2 + rawlen + ((rawlen + 65534) / 65535) * 5 + 4;
    uint8_t *z = malloc(outlen);
    if (!z)
        return -1;
    size_t o = 0;
    z[o++] = zhead[0];
    z[o++] = zhead[1];
    size_t off = 0;
    while (off < rawlen) {
        size_t n = rawlen - off;
        if (n > 65535)
            n = 65535;
        int last = off + n >= rawlen;
        z[o++] = (uint8_t)(last ? 1 : 0);       /* BFINAL, stored block */
        z[o++] = (uint8_t)(n & 0xff);
        z[o++] = (uint8_t)(n >> 8);
        uint16_t nl = (uint16_t)~n;
        z[o++] = (uint8_t)(nl & 0xff);
        z[o++] = (uint8_t)(nl >> 8);
        memcpy(z + o, raw + off, n);
        o += n;
        off += n;
    }
    if (rawlen == 0) {
        z[o++] = 1;
        z[o++] = 0; z[o++] = 0; z[o++] = 0xff; z[o++] = 0xff;
    }
    memcpy(z + o, tail, 4);
    o += 4;
    int rc = write_chunk(f, "IDAT", z, o);
    free(z);
    return rc;
}

static uint8_t scale_bits(uint32_t v, int bits)
{
    if (bits <= 0)
        return 0;
    if (bits >= 8)
        return (uint8_t)(v >> (bits - 8));
    uint32_t max = (1u << bits) - 1u;
    return (uint8_t)((v * 255u + max / 2u) / max);
}

int main(void)
{
    int fd = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        perror("iridium-screenshot: /dev/fb0");
        return 1;
    }
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo fi;
    memset(&v, 0, sizeof v);
    memset(&fi, 0, sizeof fi);
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) != 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fi) != 0) {
        perror("iridium-screenshot: FBIOGET");
        close(fd);
        return 1;
    }
    int w = (int)v.xres, h = (int)v.yres, bpp = (int)v.bits_per_pixel;
    size_t stride = fi.line_length ? fi.line_length : (size_t)w * (size_t)(bpp / 8);
    size_t maplen = fi.smem_len ? fi.smem_len : stride * (size_t)h;
    if (w <= 0 || h <= 0 || (bpp != 16 && bpp != 32) || maplen < stride * (size_t)h) {
        fprintf(stderr, "iridium-screenshot: unsupported panel %dx%d %dbpp stride %zu\n",
                w, h, bpp, stride);
        close(fd);
        return 1;
    }
    uint8_t *fb = mmap(NULL, maplen, PROT_READ, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        perror("iridium-screenshot: mmap");
        close(fd);
        return 1;
    }

    size_t row = 1 + (size_t)w * 3, rawlen = row * (size_t)h;
    uint8_t *raw = malloc(rawlen);
    if (!raw) {
        munmap(fb, maplen);
        close(fd);
        return 1;
    }
    for (int y = 0; y < h; y++) {
        uint8_t *o = raw + (size_t)y * row;
        *o++ = 0;                               /* filter: None */
        const uint8_t *p = fb + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            uint32_t val;
            if (bpp == 32) {
                val = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
                      (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
                p += 4;
            } else {
                val = (uint32_t)p[0] | (uint32_t)p[1] << 8;
                p += 2;
            }
            uint32_t r = (val >> v.red.offset) & ((1u << v.red.length) - 1u);
            uint32_t g = (val >> v.green.offset) & ((1u << v.green.length) - 1u);
            uint32_t b = (val >> v.blue.offset) & ((1u << v.blue.length) - 1u);
            *o++ = scale_bits(r, v.red.length);
            *o++ = scale_bits(g, v.green.length);
            *o++ = scale_bits(b, v.blue.length);
        }
    }
    munmap(fb, maplen);
    close(fd);

    mkdir("/data/podium", 0700);
    mkdir(OUT_DIR, 0755);
    crc_init();
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char path[256];
    for (int n = 0; n < 100; n++) {
        if (n == 0)
            snprintf(path, sizeof path, OUT_DIR "/screenshot-%04d%02d%02d-%02d%02d%02d.png",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec);
        else
            snprintf(path, sizeof path, OUT_DIR "/screenshot-%04d%02d%02d-%02d%02d%02d-%d.png",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec, n);
        if (access(path, F_OK) != 0)
            break;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "iridium-screenshot: %s: %s\n", path, strerror(errno));
        free(raw);
        return 1;
    }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w);
    be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    int ok = fwrite(sig, 1, sizeof sig, f) == sizeof sig &&
             write_chunk(f, "IHDR", ihdr, sizeof ihdr) == 0 &&
             write_idat(f, raw, rawlen) == 0 &&
             write_chunk(f, "IEND", NULL, 0) == 0 &&
             fclose(f) == 0;
    if (!ok) {
        fprintf(stderr, "iridium-screenshot: could not write %s\n", path);
        free(raw);
        return 1;
    }
    free(raw);
    printf("saved %s\n", path);
    /* Queue the copy into the vPod Photos folder. The helper is a no-op when
     * the guest owns the drive; the conduit flushes the queue when it stops. */
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "screenshots", (char *)NULL);
        _exit(0);
    }
    if (pid > 0)
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
    return 0;
}
