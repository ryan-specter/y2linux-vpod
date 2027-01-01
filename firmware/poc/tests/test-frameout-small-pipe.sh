#!/bin/sh
# test-frameout-small-pipe: a frame pipe that cannot be grown (8 KiB on macOS)
# still carries every frame at once, and a reader that stops does not hold the
# guest. The small-pipe path is forced on Linux too, so every host checks it.
set -eu
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d /tmp/frameout.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/t.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#undef F_SETPIPE_SZ
#define fcntl(fd, cmd, arg) (-1)        /* the kernel refuses a larger pipe */
#include "frameout.c"
#undef fcntl

static uint8_t px[320 * 240 * 2], in[FRAMEOUT_HEADER + 320 * 240 * 2];
static volatile int go = 1, got;

/* Read 12 whole frames while `go` is set, as the app's reader thread does. */
static void *reader(void *arg) {
    int fd = *(int *)arg;
    while (got < 12) {
        size_t n = 0;
        while (n < sizeof in) {
            while (!go) usleep(1000);
            ssize_t r = read(fd, in + n, sizeof in - n);
            if (r > 0) n += (size_t)r;
        }
        /* Frame 12 replaces nothing; frame 11 was half sent, 12 is the newest. */
        assert(in[8] == (got < 11 ? got + 1 : 13) && !memcmp(in + FRAMEOUT_HEADER, px, sizeof px));
        got++;
    }
    return NULL;
}

/* Wait up to 5 s for `n` frames without calling frameout_poll(). */
static void wait_for(int n) {
    for (int i = 0; i < 5000 && got < n; i++) usleep(1000);
    assert(got == n);
}

int main(void) {
    pthread_t t;
    memset(px, 0x5a, sizeof px);
    writer();
    int fd = open(fifo_path(), O_RDONLY | O_NONBLOCK);
    assert(fd >= 0 && writer());
    pthread_create(&t, NULL, reader, &fd);
    for (int i = 1; i <= 10; i++) {
        frameout_send(px, 320, 240, 640, 2);
        wait_for(i);
    }
    /* A stopped reader holds nobody; the newest waiting frame survives. */
    go = 0;
    for (int i = 0; i < 3; i++) frameout_send(px, 320, 240, 640, 2);
    assert(frameout_drain(5) == 0);
    go = 1;
    wait_for(12);
    pthread_join(t, NULL);
    assert(frameout_drain(100) == 1);
    return 0;
}
EOF
${CC:-cc} -O1 -std=gnu99 -I"$ROOT/firmware/runner" "$tmp/t.c" -lpthread -o "$tmp/t"
FRAMES_FIFO="$tmp/f" "$tmp/t" || { echo "test-frameout-small-pipe: FAIL"; exit 1; }
echo "test-frameout-small-pipe: PASS"
