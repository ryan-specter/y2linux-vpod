#!/bin/sh
# test-classic-inputs - the guest-set check accepts a complete manifest and
# refuses both a changed file and an untracked one.
#
# Runs tools/classic-inputs against a two-file fixture (CLASSIC_INPUTS_DIR), so
# the paths the build uses are exercised without copying the 21 MB guest set.
#   test-classic-inputs        prints ok, or the failing case
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

mkdir -p "$tmp/guest/extensions"
printf 'OSOS-PLACEHOLDER\n' > "$tmp/guest/osos.bin"
printf 'RVX-PLACEHOLDER\n' > "$tmp/guest/extensions/homebrew.rvx"

digest() { sha256sum "$1" | cut -d' ' -f1; }
{
    echo "# fixture manifest"
    echo "$(digest "$tmp/guest/osos.bin")  osos.bin"
    echo "$(digest "$tmp/guest/extensions/homebrew.rvx")  extensions/homebrew.rvx"
} > "$tmp/guest/MANIFEST.sha256"
printf 'fixture\n' > "$tmp/guest/README.md"

run() { CLASSIC_INPUTS_DIR="$tmp/guest" "$root/tools/classic-inputs"; }

run >"$tmp/out" 2>&1 || { echo "fail: a complete set was refused"; cat "$tmp/out"; exit 1; }
grep -q 'homebrew.rvx' "$tmp/out" || { echo "fail: listing skipped an extension"; exit 1; }

# A file the manifest does not name would ship untracked, so it must fail.
printf 'stray\n' > "$tmp/guest/extensions/stray.rvx"
if run >"$tmp/out" 2>&1; then echo "fail: an unlisted file was accepted"; exit 1; fi
grep -q 'unlisted extensions/stray.rvx' "$tmp/out" ||
    { echo "fail: no unlisted line"; cat "$tmp/out"; exit 1; }
rm -f "$tmp/guest/extensions/stray.rvx"

# A changed file is a different guest and must fail with its name.
printf 'RVX-CHANGED\n' > "$tmp/guest/extensions/homebrew.rvx"
if run >"$tmp/out" 2>&1; then echo "fail: a changed file was accepted"; exit 1; fi
grep -q 'changed  extensions/homebrew.rvx' "$tmp/out" ||
    { echo "fail: no changed line"; cat "$tmp/out"; exit 1; }

echo "ok: complete set accepted, unlisted file and changed byte both refused"
