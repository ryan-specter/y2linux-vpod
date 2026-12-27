#!/bin/sh
# Host round-trip test for iridium-ctld and iridium-ctl.
#
# Covers:
#   - ping and status defaults (upscale=1, gpu=0, ram=1, video_alt=1, usb_mode, usb_rb)
#   - upscale flag parsing consistency with flag_file_on() (OFF, no, false, " 0")
#   - gpu/ram/vnc-mode toggles and invalid-argument rejections
#   - volume and brightness get/set/+/-/toggle/clamp and non-numeric rejections
#   - usb select writes <state>/rb-usb-fork only when rbroot exits 0, never
#     the hardcoded /data/iridium/rb-usb-fork
#   - allowlist rejections for unknown verbs and malformed arguments
#
# Requires Linux (<linux/input.h>). On non-Linux hosts it prints SKIP and exits 0.
set -eu

if [ "$(uname -s)" != "Linux" ]; then
    echo "SKIP: test-iridium-ctld requires Linux (<linux/input.h>)"
    exit 0
fi

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
pid=
cleanup() {
    [ -n "$pid" ] && kill "$pid" 2>/dev/null || :
    [ -n "$pid" ] && wait "$pid" 2>/dev/null || :
    rm -rf "$tmp"
}
trap cleanup EXIT INT TERM

fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -Wall -Wextra -O1 -I"$root" -o "$tmp/iridium-ctld" "$root/iridium-ctld.c" ||
    fail "iridium-ctld failed to compile"
cc -std=gnu99 -Wall -Wextra -O1 -o "$tmp/iridium-ctl" "$root/iridium-ctl.c" ||
    fail "iridium-ctl failed to compile"

mkdir -p "$tmp/state" "$tmp/bl/testbl" "$tmp/bin"
echo 100 > "$tmp/bl/testbl/brightness"
echo 255 > "$tmp/bl/testbl/max_brightness"
echo 30 > "$tmp/state/volume"
echo 0 > "$tmp/state/muted"

cat > "$tmp/bin/radio" <<'SH'
#!/bin/sh
case "$1" in
route) echo speaker ;;
bt-state) echo "off	-" ;;
wifi-state) echo "OFF		" ;;
*) echo "ok" ;;
esac
SH
cat > "$tmp/bin/usb" <<'SH'
#!/bin/sh
case "$1" in
mode) echo none ;;
*) echo "ok" ;;
esac
SH
cat > "$tmp/bin/drive" <<'SH'
#!/bin/sh
echo "/tmp/fake-drive.img"
SH
cat > "$tmp/bin/rbroot" <<'SH'
#!/bin/sh
if [ "$1" = select ] && [ "$3" = bad-fork ]; then
    echo "error	missing fork"
    exit 1
fi
if [ "$1" = select ] && [ "$3" = plain-fail ]; then
    echo "iridium-rbroot: missing .rockbox or .rockbox-plain-fail on disk" >&2
    exit 1
fi
if [ "$1" = select ] && [ "$3" = soft-err ]; then
    echo "error	soft failure"
    exit 0
fi
echo "ok	selected $3"
SH
chmod +x "$tmp/bin/radio" "$tmp/bin/usb" "$tmp/bin/drive" "$tmp/bin/rbroot"

sock="$tmp/ctl.sock"
export IRIDIUM_CTL_SOCK="$sock"
"$tmp/iridium-ctld" \
    --socket "$sock" \
    --radio-ctl "$tmp/bin/radio" \
    --yt-ctl "$tmp/bin/missing-yt" \
    --lib-ctl "$tmp/bin/missing-lib" \
    --rbroot "$tmp/bin/rbroot" \
    --drive "$tmp/bin/drive" \
    --usb-ctl "$tmp/bin/usb" \
    --backlight "$tmp/bl" \
    --state "$tmp/state" 2>"$tmp/ctld.log" &
pid=$!

i=0
while [ ! -S "$sock" ] && [ "$i" -lt 50 ]; do
    i=$((i + 1))
    sleep 0.05
done
[ -S "$sock" ] || fail "iridium-ctld did not create socket"

ctl() { "$tmp/iridium-ctl" "$@"; }
expect_eq() {
    got=$1; want=$2; label=$3
    [ "$got" = "$want" ] || fail "$label: got '$got', want '$want'"
}
expect_fail() {
    label=$1; shift
    if out=$("$tmp/iridium-ctl" "$@" 2>&1); then
        fail "$label: expected failure, got success ($out)"
    fi
}
status_field() {
    ctl status | awk -F'\t' -v k="$1" '$1 == k { print $2; exit }'
}

# ping + status defaults
expect_eq "$(ctl ping)" "ok" "ping"
expect_eq "$(status_field upscale)" "1" "default upscale"
expect_eq "$(status_field gpu)" "0" "default gpu"
expect_eq "$(status_field ram)" "1" "default ram"
expect_eq "$(status_field video_alt)" "1" "default video_alt"
expect_eq "$(status_field usb_mode)" "none" "default usb_mode"
expect_eq "$(status_field usb_rb)" "default" "default usb_rb"
expect_eq "$(status_field vnc_mode)" "mirror" "default vnc_mode"

# upscale flag parsing must match flag_file_on()
for val in OFF off no false " 0" 0; do
    printf '%s\n' "$val" > "$tmp/state/upscale"
    expect_eq "$(status_field upscale)" "0" "upscale='$val'"
done
ctl upscale on >/dev/null || fail "upscale on failed"
expect_eq "$(status_field upscale)" "1" "upscale on"
ctl upscale off >/dev/null || fail "upscale off failed"
expect_eq "$(status_field upscale)" "0" "upscale off"

# gpu, ram, vnc-mode toggles + validation
expect_eq "$(ctl gpu on)" "ok	on" "gpu on"
expect_eq "$(status_field gpu)" "1" "status gpu on"
expect_eq "$(ctl ram off)" "ok	off" "ram off"
expect_eq "$(status_field ram)" "0" "status ram off"
expect_eq "$(ctl vnc-mode remote)" "ok	remote" "vnc-mode remote"
expect_eq "$(status_field vnc_mode)" "remote" "status vnc_mode remote"
expect_eq "$(ctl video-alt off)" "ok	off" "video-alt off"
expect_eq "$(status_field video_alt)" "0" "status video_alt off"
expect_eq "$(ctl video-alt on)" "ok	on" "video-alt on"
expect_eq "$(status_field video_alt)" "1" "status video_alt on"
expect_fail "upscale invalid" upscale maybe
expect_fail "video-alt invalid" video-alt maybe
expect_fail "vnc-mode invalid" vnc-mode sideways

# volume validation + arithmetic
expect_eq "$(ctl volume get)" "30	0" "volume get"
expect_eq "$(ctl volume set 42)" "42	0" "volume set 42"
expect_eq "$(ctl volume +8)" "50	0" "volume +8"
expect_eq "$(ctl volume -10)" "40	0" "volume -10"
expect_eq "$(ctl volume toggle)" "40	1" "volume toggle mute"
expect_fail "volume set abc" volume set abc
expect_fail "volume set 42x" volume set 42x
expect_fail "volume set leading space" volume set " 42"
expect_fail "volume +abc" volume +abc
expect_fail "volume set overflow" volume set 999999999999999999999
expect_eq "$(ctl volume get)" "40	1" "volume unchanged after bad commands"

# brightness validation + clamping
expect_eq "$(ctl brightness get)" "100	255" "brightness get"
expect_eq "$(ctl brightness set 120)" "120	255" "brightness set 120"
expect_eq "$(ctl brightness +20)" "140	255" "brightness +20"
expect_eq "$(ctl brightness -200)" "5	255" "brightness clamp min"
expect_eq "$(ctl brightness set 999)" "255	255" "brightness clamp max"
expect_fail "brightness set abc" brightness set abc
expect_fail "brightness +abc" brightness +abc
expect_eq "$(ctl brightness get)" "255	255" "brightness unchanged after bad commands"

# usb select respects --state, propagates plain-stderr and soft error\t failures,
# only persists on success, and normalizes .rockbox- / .rockbox names
had_default_rb=0
[ -e /data/iridium/rb-usb-fork ] && had_default_rb=1
expect_fail "usb select failure" usb select bad-fork
expect_fail "usb select plain stderr failure" usb select plain-fail
expect_fail "usb select soft error\\t exit 0" usb select soft-err
[ ! -e "$tmp/state/rb-usb-fork" ] || fail "failed usb select wrote state/rb-usb-fork"
expect_eq "$(ctl usb select good-fork)" "ok	selected good-fork" "usb select good-fork"
expect_eq "$(cat "$tmp/state/rb-usb-fork")" "good-fork" "state/rb-usb-fork content"
expect_eq "$(status_field usb_rb)" "good-fork" "status usb_rb updated"
expect_eq "$(ctl usb select .rockbox-rockpod)" "ok	selected .rockbox-rockpod" "usb select .rockbox-rockpod"
expect_eq "$(cat "$tmp/state/rb-usb-fork")" "rockpod" "normalized .rockbox-rockpod"
expect_eq "$(ctl usb select .rockbox)" "ok	selected .rockbox" "usb select .rockbox"
expect_eq "$(cat "$tmp/state/rb-usb-fork")" "default" "normalized .rockbox"
if [ "$had_default_rb" -eq 0 ] && [ -e /data/iridium/rb-usb-fork ]; then
    rm -f /data/iridium/rb-usb-fork
    fail "usb select leaked into hardcoded /data/iridium/rb-usb-fork"
fi

# allowlist rejections
expect_fail "unknown verb" nope
expect_fail "bt connect bad mac" bt connect not-a-mac
expect_fail "audio wireless-start traversal" audio wireless-start ../evil
expect_fail "wifi forget metachar" wifi forget "a;b"
expect_fail "usb mode bogus" usb mode bogus

echo "test-iridium-ctld: PASS"
