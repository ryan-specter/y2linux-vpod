#!/bin/sh
# test-emulator-ui: builds and runs the emulator UI presentation test on the
# host (scalar scaler path). The same 480x360 front end serves both panels, so
# the test runs against both device profiles: the Y2 default and the Y1
# (-DIR_DEVICE_Y1_NUGGET=1). Exit status is the test's own.
#
# Set VPOD_UI_FRAME_DIR to a folder to keep the presented pixels as PPM files
# (boot-screen.ppm, guest-frame-scaled.ppm) for evidence.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if command -v cc >/dev/null 2>&1 && [ -e /usr/include/linux/fb.h ] && [ -e /usr/include/linux/input.h ]; then
    for profile in y2 y1; do
        def=""
        [ "$profile" = y1 ] && def="-DIR_DEVICE_Y1_NUGGET=1"
        cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 $def \
            -I"$poc" -I"$poc/../runner" \
            -o "$tmp/test-emulator-ui-$profile" "$here/test-emulator-ui.c" \
            "$poc/snapshot_guard.c" "$poc/keep_awake.c" -lm -lpthread
        if [ "$profile" = y1 ] && [ -n "${VPOD_UI_FRAME_DIR:-}" ]; then
            VPOD_UI_FRAME_DIR="$VPOD_UI_FRAME_DIR" "$tmp/test-emulator-ui-$profile"
        else
            "$tmp/test-emulator-ui-$profile"
        fi
    done
    exit 0
fi

# No host compiler or Linux UAPI headers: run the same tests in a disposable
# Debian container.
frames="${VPOD_UI_FRAME_DIR:-}"
if [ -n "$frames" ]; then
    mkdir -p "$frames"
    docker run --rm --network host -e VPOD_UI_FRAME_DIR=/frames \
        -v "$root":/src -v "$(cd "$frames" && pwd)":/frames -w /src debian:bookworm \
        sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
                DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
                for profile in y2 y1; do
                    def=""
                    [ "$profile" = y1 ] && def="-DIR_DEVICE_Y1_NUGGET=1"
                    cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 $def \
                        -I/src/firmware/poc -I/src/firmware/runner \
                        -o /tmp/test-emulator-ui-$profile /src/firmware/poc/tests/test-emulator-ui.c \
                        /src/firmware/poc/snapshot_guard.c /src/firmware/poc/keep_awake.c -lm -lpthread || exit 1
                    /tmp/test-emulator-ui-$profile || exit 1
                done'
    exit 0
fi

docker run --rm --network host -v "$root":/src -w /src debian:bookworm \
    sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
            DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
            for profile in y2 y1; do
                def=""
                [ "$profile" = y1 ] && def="-DIR_DEVICE_Y1_NUGGET=1"
                cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 $def \
                    -I/src/firmware/poc -I/src/firmware/runner \
                    -o /tmp/test-emulator-ui-$profile /src/firmware/poc/tests/test-emulator-ui.c \
                    /src/firmware/poc/snapshot_guard.c /src/firmware/poc/keep_awake.c -lm -lpthread || exit 1
                /tmp/test-emulator-ui-$profile || exit 1
            done'
