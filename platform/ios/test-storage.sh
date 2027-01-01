#!/bin/sh
# Host check of the iOS storage helpers: content detection and a fresh start
# that empties only the drive folder. Run on a computer; no simulator needed.
set -eu
DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/work"
cp "$DIR/test-storage.swift" "$TMP/main.swift"
swiftc -warnings-as-errors "$DIR/VpodIOS/VpodStorage.swift" "$TMP/main.swift" -o "$TMP/test-storage"
"$TMP/test-storage" "$TMP/work"
