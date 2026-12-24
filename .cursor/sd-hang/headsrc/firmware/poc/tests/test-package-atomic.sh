#!/bin/sh
# Prove both package writers clean up a rejected build.  A malformed release
# fails before any image is written, but the writers create a hidden staging
# directory first; this test checks that neither the requested output nor a
# .building-* leftover survives the failure.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/y2-atomic.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

mkdir "$TMP/release"
PUB="$ROOT/firmware/iridium-release.pub"
[ -f "$PUB" ] || { echo "SKIP test-package-atomic: no iridium-release.pub"; exit 0; }

run_build_failure() {
    out="$TMP/build-package.out"
    set +e
    python3 "$ROOT/firmware/build-package.py" --release "$TMP/release" \
        --public-key "$PUB" --output "$out" >"$TMP/build-package.log" 2>&1
    rc=$?
    set -e
    [ "$rc" -ne 0 ] || {
        echo "FAIL build-package: builder accepted a malformed release" >&2
        exit 1
    }
    [ ! -e "$out" ] || {
        echo "FAIL build-package: rejected build left a flashable output folder" >&2
        exit 1
    }
    leftover=$(find "$TMP" -maxdepth 1 -name ".$(basename "$out").building-*" -print -quit)
    [ -z "$leftover" ] || {
        echo "FAIL build-package: rejected build left staging at $leftover" >&2
        exit 1
    }
    echo "PASS build-package: rejected build left no output or staging"
}

run_make_failure() {
    root="$TMP/make-package.root"
    set +e
    python3 "$ROOT/firmware/make-flash-package.py" --release "$TMP/release" \
        --ipsw "$TMP/missing.ipsw" --rockbox "$TMP/missing.zip" \
        --out "$root" >"$TMP/make-package.log" 2>&1
    rc=$?
    set -e
    [ "$rc" -ne 0 ] || {
        echo "FAIL make-package: builder accepted a malformed release" >&2
        exit 1
    }
    leftover=$(find "$root" -mindepth 1 -print -quit 2>/dev/null || true)
    [ -z "$leftover" ] || {
        echo "FAIL make-package: rejected build left an artifact at $leftover" >&2
        exit 1
    }
    echo "PASS make-package: rejected build left no output or staging"
}

run_build_failure
run_make_failure

echo "PASS test-package-atomic"
