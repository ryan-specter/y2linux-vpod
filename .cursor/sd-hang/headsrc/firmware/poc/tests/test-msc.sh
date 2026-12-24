#!/bin/sh
# Host unit test for podium-msc (SCSI BOT commands & Apple Checkpoint EVPD).
# Runs inside debian:bookworm if Linux headers are absent on the host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/linux/fs.h ]; then
    # The Colima container network intermittently refuses the Debian CDN; retries keep tests deterministic.
    exec docker run --rm --network host -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'for i in 1 2 3; do apt-get -o Acquire::Retries=10 update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc python3 dosfstools mtools >/dev/null && break; sleep 5; done; sh /src/firmware/poc/tests/test-msc.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -Werror -D_FILE_OFFSET_BITS=64 -I "$here/../../runner" \
    "$here/test-msc.c" -o "$tmp/test-msc"

# Build real FAT32 volumes with Enable Disk Use off and on, so the responder
# parses the same iTunesPrefs layout iTunes writes. The test is skipped only
# when the image tools are genuinely unavailable.
if command -v mkfs.vfat >/dev/null 2>&1 && command -v mcopy >/dev/null 2>&1 && command -v mmd >/dev/null 2>&1; then
    for disk_use in 0 1; do
        img="$tmp/prefs-$disk_use.img"
        truncate -s 64M "$img"
        mkfs.vfat -F 32 -n IPOD "$img" >/dev/null
        mmd -i "$img" ::iPod_Control ::iPod_Control/iTunes
        python3 - "$tmp/prefs-$disk_use" "$disk_use" <<'PY'
import sys
data = bytearray(128)
data[0:4] = b"frpd"
data[0x1F] = int(sys.argv[2])
with open(sys.argv[1], "wb") as f:
    f.write(data)
PY
        mcopy -i "$img" "$tmp/prefs-$disk_use" ::iPod_Control/iTunes/iTunesPrefs
    done
    TEST_MSC_PLIST_OUT="$tmp/checkpoint.plist" \
        PODIUM_TEST_PREFS_ENABLED="$tmp/prefs-1.img" \
        PODIUM_TEST_PREFS_DISABLED="$tmp/prefs-0.img" \
        "$tmp/test-msc"
else
    echo "test-msc: mkfs.vfat/mtools unavailable; FAT32 disk-use test skipped" >&2
    TEST_MSC_PLIST_OUT="$tmp/checkpoint.plist" "$tmp/test-msc"
fi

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
