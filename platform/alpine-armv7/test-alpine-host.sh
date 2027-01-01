#!/bin/sh
# test-alpine-host.sh — verify the Alpine armv7 host front-end.
#
#   sh test-alpine-host.sh [OUT_DIR]
#
# Runs, with no Alpine machine needed:
#   1. a headless build of vpod-host.c with -Wall -Wextra -Werror;
#   2. --self-test in Alpine Night, Alpine Ice, store and Play modes (shell
#      raster, palette contrast, input, storage row, battery passthrough, Play
#      shelf, Gaming Extras, Now Playing, fork backup guard, USB volumes);
#   3. the storage contract and the Get More catalog suites;
#   4. the CLI verbs: --now-playing, --gx (command file), --usb-volumes,
#      --import-usb (a synthetic USB volume into a folder drive);
#   5. the composed shell frames (Alpine Night/Ice, player/menu/shelf/now
#      playing) when OUT_DIR is given, plus sh -n on the package scripts;
#   6. the store bundle policy check when VPOD_BUNDLE_ROOT names a checkout
#      that carries firmware/ and games/ (optional; needs the payload).
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
out=${1:-}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vpod-alpine-host.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
step() { echo "== $*"; }

CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -std=gnu99 -Wall -Wextra -Werror}

step "headless build"
"$CC" $CFLAGS -I"$here/../../firmware/runner" -I"$here/../../firmware/poc" \
    "$here/vpod-host.c" "$here/../../firmware/poc/vpod-calendar.c" \
    -o "$tmp/vpod-host" -lm -lpthread || fail "vpod-host.c does not compile"

step "self-test: Alpine Night (default)"
"$tmp/vpod-host" --self-test | sed -n 's/^vpod-host self-test: /  /p' || fail "self-test default"

step "self-test: Alpine Ice (VPOD_THEME=light)"
VPOD_THEME=light "$tmp/vpod-host" --self-test >/dev/null || fail "self-test light"

step "self-test: store flavour"
VPOD_STORE_BUILD=1 "$tmp/vpod-host" --self-test >/dev/null || fail "self-test store"

step "self-test: vPod Play"
VPOD_PLAY=1 "$tmp/vpod-host" --self-test >/dev/null || fail "self-test play"

step "storage contract"
sh "$here/test-storage.sh" >"$tmp/storage.log" 2>&1 || { cat "$tmp/storage.log" >&2; fail "test-storage.sh"; }
tail -n 1 "$tmp/storage.log"

step "Get More catalog"
sh "$here/test-get-more.sh" >"$tmp/getmore.log" 2>&1 || { tail -n 20 "$tmp/getmore.log" >&2; fail "test-get-more.sh"; }
tail -n 1 "$tmp/getmore.log"

step "Now Playing and Gaming Extras CLI (RUNNER_TMP)"
rt="$tmp/rt"
mkdir -p "$rt"
printf '/Music/Northern Lights.mp3\n9\n' > "$rt/nowplaying"
printf 'enabled=1\npaused=1\nseq=9\nlast=saved quick\nslots=quick,slot1\nrewind_frames=24\n' > "$rt/gx.state"
RUNNER_TMP="$rt/" "$tmp/vpod-host" --now-playing >"$tmp/np.txt" || fail "--now-playing"
grep -qx 'track=Northern Lights' "$tmp/np.txt" || fail "--now-playing track: $(cat "$tmp/np.txt")"
grep -qx 'state=paused' "$tmp/np.txt" || fail "--now-playing state"
RUNNER_TMP="$rt/" "$tmp/vpod-host" --gx pause >"$tmp/gx.txt" || fail "--gx pause"
grep -q ' pause' "$rt/gx.cmd" || fail "--gx wrote no command: $(cat "$tmp/gx.txt")"
[ ! -e "$rt/gx.cmd.tmp" ] || fail "gx.cmd.tmp left behind"
RUNNER_TMP="$rt/" "$tmp/vpod-host" --gx state | grep -q 'paused=1' || fail "--gx state"
VPOD_HOST="$tmp/vpod-host" RUNNER_TMP="$rt/" "$here/vpod-nowplaying" | grep -q 'Northern Lights' \
    || fail "vpod-nowplaying helper"

step "USB volumes and import"
mkdir -p "$tmp/usb/STICK/Music"
printf 'ID3fake\n' > "$tmp/usb/STICK/Music/song.mp3"
VPOD_USB_ROOTS="$tmp/usb" "$tmp/vpod-host" --usb-volumes | grep -qx "$tmp/usb/STICK" \
    || fail "--usb-volumes"
mkdir -p "$tmp/drive"
VPOD_USB_ROOTS="$tmp/usb" VPOD_RUNNER="$tmp/no-runner" \
    "$tmp/vpod-host" --import-usb "$tmp/usb/STICK" "$tmp/drive" >"$tmp/usb.log" 2>&1 || true
[ -f "$tmp/drive/Import/song.mp3" ] || fail "USB import copied no audio"

step "package scripts parse"
for f in APKBUILD vpod-launch vpod-nowplaying check-bundle.sh; do
    sh -n "$here/$f" || fail "sh -n $f"
done

if [ -n "$out" ]; then
    step "compose frames into $out"
    mkdir -p "$out"
    for spec in "dark player" "dark menu" "light player" "dark nowplaying" "dark shelf"; do
        set -- $spec
        "$tmp/vpod-host" --compose-frame "$out/alpine-$1-$2.ppm" "$1" "$2" >/dev/null \
            || fail "compose $1 $2"
    done
    ls -1 "$out"/alpine-*.ppm
fi

if [ -n "${VPOD_BUNDLE_ROOT:-}" ]; then
    step "store bundle policy ($VPOD_BUNDLE_ROOT)"
    sh "$here/check-bundle.sh" direct "$VPOD_BUNDLE_ROOT" >"$tmp/bundle.log" 2>&1 || true
    tail -n 3 "$tmp/bundle.log"
    sh "$here/check-bundle.sh" store "$VPOD_BUNDLE_ROOT" >"$tmp/bundle-store.log" 2>&1 || true
    tail -n 1 "$tmp/bundle-store.log"
fi

echo "test-alpine-host: PASS"
