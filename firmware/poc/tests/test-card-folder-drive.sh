#!/bin/sh
# test-card-folder-drive: the front end keeps the real vPod drive by default.
#
# Why: a normal card mounts its shared partition writable at /media/sd beside
# the vPod drive. Taking that folder as the guest's disk by default hid the
# owner's library and skipped the drive preparation and the USB export guard.
# The real card_folder_drive() is compiled out of podium-emulator.c against a
# faked writable mount point, so the test needs no card and no root.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../podium-emulator.c
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-card-folder.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cat > "$tmp/t.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* Every path is a writable directory; "/.." is on another file system. */
static int fake_stat(const char *p, struct stat *st) {
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFDIR | 0755;
    st->st_dev = strstr(p, "/..") ? 1 : 2;
    return 0;
}
static int fake_statvfs(const char *p, struct statvfs *v) { (void)p; memset(v, 0, sizeof *v); return 0; }
static int fake_access(const char *p, int m) { (void)p; (void)m; return 0; }
static int fake_store_claim(const char *loc, char *drive, size_t n) {
    snprintf(drive, n, "%s/.vpod-store/drive", loc);
    return 0;
}
#define stat(p, s) fake_stat(p, s)
#define statvfs(p, v) fake_statvfs(p, v)
#define access fake_access
#define store_claim fake_store_claim
EOF
sed -n '/^static int card_folder_drive(/,/^}/p' "$src" >> "$tmp/t.c"
grep -q card_folder_drive "$tmp/t.c" || fail "card_folder_drive() not found"
cat >> "$tmp/t.c" <<'EOF'

/* Ask with PODIUM_FOLDER_DRIVE set to value (NULL: unset). */
static int ask(const char *value) {
    char out[PATH_MAX] = "";
    if (value) setenv("PODIUM_FOLDER_DRIVE", value, 1);
    else unsetenv("PODIUM_FOLDER_DRIVE");
    int r = card_folder_drive(out, sizeof out);
    assert(!r || !strcmp(out, "/media/sd/.vpod-store/drive"));
    return r;
}

int main(void) {
    unsetenv("PODIUM_CARD");
    unsetenv("PODIUM_DISK");
    unsetenv("PODIUM_DISK_IMAGE");
    assert(ask(NULL) == 0);
    assert(ask("") == 0);
    assert(ask("0") == 0);
    assert(ask("off") == 0);
    assert(ask("1") == 1);
    assert(ask("ON") == 1);
    setenv("PODIUM_DISK_IMAGE", "/x.img", 1);
    assert(ask("1") == 0);
    return 0;
}
EOF
cc -Wall -Wextra "$tmp/t.c" -o "$tmp/t"
"$tmp/t" || fail "the card folder drive is not opt-in or not a protected store"

# The older folder disks keep the write overlay and the 512-byte layout.
sed -n '/setenv("VDISK", folder_disk, 1);/,/library_update(folder_disk)/p' "$src" > "$tmp/legacy"
grep -q 'if (!folder_drive)' "$tmp/legacy" || fail "legacy folder disks are not told apart"
grep -q 'setenv("VDISK_READONLY", "1"' "$tmp/legacy" || fail "legacy folder disks write through"
grep -q 'setenv("VDISK_SECTOR_SIZE", "512"' "$tmp/legacy" || fail "legacy folder disks lost 512-byte sectors"
# The runtime must still honour both switches.
grep -q 'getenv("VDISK_READONLY")' "$here/../../runner/vdisk.c" || fail "vdisk ignores VDISK_READONLY"
grep -q 'getenv("VDISK_SECTOR_SIZE")' "$here/../../runner/machine.c" || fail "runner ignores VDISK_SECTOR_SIZE"
echo "test-card-folder-drive: ok"
