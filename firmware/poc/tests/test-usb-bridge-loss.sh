#!/bin/sh
# Compile the runner's disconnect decisions without the Linux raw-gadget API.
# Supply monotonic milliseconds and cable samples instead of sleeping.
set -eu
runner=$(cd "$(dirname "$0")/../../runner" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$runner/usb_bridge.c
sed -n '/^static long long g_cable_out_until;/,/^#define HOST_LOST_DEBOUNCE_MS /p' "$src" > "$tmp/timers.h"
awk '/^void usb_bridge_poll\(/ { poll=1 }
     poll && /int want = access\(BRIDGE_REQUEST/ { take=1; next }
     take && /Only start on power/ { exit }
     take { print }' "$src" > "$tmp/loss.h"
cat > "$tmp/test.c" <<'EOF'
#include <assert.h>
#include <stdio.h>
#include "timers.h"

static int g_fd = 1, disconnected, stopped;
/* Count guest disconnects separately from releasing the host controller. */
static void disconnect(void) { ++disconnected; }
static void bridge_stop(void) { ++stopped; g_fd = -1; }
static const struct { void (*disconnect)(void); } controller = { disconnect }, *g_ctl = &controller;
#define usb_bridge_log(...) ((void)0)
#define usb_bridge_cable() cable
#define usb_bridge_host_attached() host

/* One sample at the runner's 100 ms poll boundary. */
static void sample(long long now, int cable, int host) {
#include "loss.h"
}

/* A brief classification loss must not count towards the next outage.
 * Cable removal has its own shorter deadline, even with a stale host bit. */
int main(void) {
    sample(100, 1, 0);
    sample(2500, 1, 0);
    sample(2600, 1, 1);
    sample(2700, 1, 0);
    sample(5100, 1, 0);
    assert(!disconnected && !stopped);
    sample(5200, 1, 0);
    assert(disconnected == 1 && stopped == 1 && !g_cable_out_until);
    sample(5300, 1, 0);
    assert(disconnected == 1 && stopped == 1);

    g_fd = 1;
    sample(5400, 1, 1);
    sample(5500, 0, 0);
    sample(6900, 0, 0);
    sample(7000, 1, 1);
    sample(7100, 0, 1);
    sample(8500, 0, 1);
    assert(disconnected == 1 && stopped == 1);
    sample(8600, 0, 1);
    assert(disconnected == 2 && stopped == 2 && g_cable_out_until == 13600);
    puts("test-usb-bridge-loss: ok");
}
EOF
cc -std=c99 -Wall -Wextra -Werror "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
