#!/bin/sh
# Host unit test for podium-msc (SCSI BOT commands & Apple Checkpoint EVPD).
# Runs inside debian:bookworm if Linux headers are absent on the host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/linux/fs.h ]; then
    # The Colima container network intermittently refuses the Debian CDN; retries keep tests deterministic.
    exec docker run --rm --network host -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'for i in 1 2 3; do apt-get -o Acquire::Retries=10 update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc python3 >/dev/null && break; sleep 5; done; sh /src/firmware/poc/tests/test-msc.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -Werror -D_FILE_OFFSET_BITS=64 -I "$here/../../runner" \
    "$here/test-msc.c" -o "$tmp/test-msc"
TEST_MSC_PLIST_OUT="$tmp/checkpoint.plist" "$tmp/test-msc"

python3 - "$tmp/checkpoint.plist" << 'PY'
import plistlib, sys
with open(sys.argv[1], "rb") as f:
    d = plistlib.load(f)
assert d["FamilyID"] == 6, d
assert d["SerialNumber"] == "8K912ABC9ZS", d
assert d["FireWireGUID"] == "000A270002ABCDEF", d
assert d["BuildID"] == 20119552, d
assert d["VisibleBuildID"] == "1.3", d
print("test-msc: plistlib verified checkpoint XML ok")
PY
