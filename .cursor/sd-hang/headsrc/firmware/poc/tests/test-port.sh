#!/bin/sh
# The port's owner: one claim at a time, guest sessions only while alive, and
# disk mode never shared with a guest. Uses a temporary run directory, so it
# changes nothing on this host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
port="$here/../podium-port"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export PODIUM_RUN_DIR="$tmp"
export PODIUM_BRIDGE_FILE="$tmp/bridge"
export PODIUM_DISK_STATE="$tmp/disk"

[ -x "$port" ] || { echo "test-port: $port is not executable" >&2; exit 2; }

sh "$port" status | grep -qx free || { echo "FAIL: a fresh port is not free" >&2; exit 1; }

# A guest claim wins, and a second one from the same pid is idempotent.
sh "$port" claim guest rockbox:podbox $$ >/dev/null
[ "$(sh "$port" status)" = "guest rockbox:podbox $$" ] || { echo "FAIL: the guest claim was not stored" >&2; exit 1; }
sh "$port" claim guest rockbox:podbox $$ >/dev/null || { echo "FAIL: the same session could not re-claim" >&2; exit 1; }

# Linux may not take the port from a live guest, and neither may a second
# guest session.
if sh "$port" check linux >/dev/null 2>&1; then echo "FAIL: Linux may claim a live guest's port" >&2; exit 1; fi
if sh "$port" claim linux ipod >/dev/null 2>&1; then echo "FAIL: Linux claimed a live guest's port" >&2; exit 1; fi
if sh "$port" claim guest ipod 999999 >/dev/null 2>&1; then echo "FAIL: a second guest took a live session's port" >&2; exit 1; fi

# The bridge file is the controller's other witness: even with no live guest,
# Linux may not rebind while it exists.
sh "$port" release guest >/dev/null
: > "$tmp/bridge"
if sh "$port" check linux >/dev/null 2>&1; then echo "FAIL: Linux may claim while the bridge holds the controller" >&2; exit 1; fi
rm -f "$tmp/bridge"

# A stale guest claim (dead pid) is taken over, and is reported as stale.
sh "$port" claim guest rockbox 999999 >/dev/null
sh "$port" status | grep -q '^free stale-guest 999999$' || { echo "FAIL: a dead guest claim was not stale" >&2; exit 1; }
sh "$port" claim linux ipod >/dev/null || { echo "FAIL: Linux could not take a stale claim" >&2; exit 1; }
[ "$(sh "$port" status)" = "linux ipod -" ] || { echo "FAIL: the Linux claim was not stored" >&2; exit 1; }

# Disk mode excludes a guest: with the drive on USB, a guest claim is refused.
: > "$tmp/disk"
sh "$port" release linux >/dev/null
if sh "$port" claim guest ipod $$ >/dev/null 2>&1; then echo "FAIL: a guest claimed the port while the drive is on USB" >&2; exit 1; fi
rm -f "$tmp/disk"

# Linux pauses and resumes only what it stopped. A stand-in for the platform's
# responder is matched by cmdline, so use a real process with that argv.
# A stand-in for the platform's responder: a script whose name is what the
# arbiter matches, running an ordinary sleep so its state is readable.
printf '#!/bin/sh\nsleep 30\n' > "$tmp/platform-supervise"
chmod +x "$tmp/platform-supervise"
setsid "$tmp/platform-supervise" >/dev/null 2>&1 &
fake=$!
sleep 0.2
sh "$port" linux-pause >/dev/null
st=$(sed -n '1s/^[^)]*) \([A-Za-z]\).*/\1/p' "/proc/$fake/stat" 2>/dev/null || echo gone)
[ "$st" = T ] || { echo "FAIL: the platform responder was not stopped (state $st)" >&2; kill -9 "$fake" 2>/dev/null || :; exit 1; }
# A second pause while it is already stopped must keep the first list: the
# resume that follows is the only thing that starts the stopped responders
# again, so losing the list leaves MTP and the USB network down for good.
sh "$port" linux-pause >/dev/null
sh "$port" linux-resume >/dev/null
st=$(sed -n '1s/^[^)]*) \([A-Za-z]\).*/\1/p' "/proc/$fake/stat" 2>/dev/null || echo gone)
[ "$st" = S ] || [ "$st" = R ] || { echo "FAIL: a second pause lost the first list (state $st)" >&2; kill -9 "$fake" 2>/dev/null || :; exit 1; }
kill -9 "$fake" 2>/dev/null || :

echo "test-port: ok"
