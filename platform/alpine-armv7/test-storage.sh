#!/bin/sh
# test-storage.sh: the unified storage contract on the Linux desktop host.
# 1. test-storage.c unit checks (claim, reuse, refusal, preservation).
# 2. Host integration with a fake runner: VPOD_DRIVE_LOCATION and the saved
#    settings choice both put the guest's VDISK at the chosen <location> itself
#    (metadata in <location>/.vpod-store); an unowned .vpod-store falls back to
#    the app-owned drive; foreign files keep their bytes across a claim and a
#    guest restart. Legacy <location>/.vpod-store/drive installs are kept.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -std=gnu99 -Wall -Wextra -Werror}

# 1. Unit checks.
"$CC" $CFLAGS "$here/test-storage.c" -o "$tmp/test-storage"
"$tmp/test-storage" || fail "unit checks"

# 2. Build the host headless (no SDL2 needed) and run it with a fake runner.
"$CC" $CFLAGS -I"$here/../../firmware/runner" -I"$here/../../firmware/poc" \
    "$here/vpod-host.c" "$here/../../firmware/poc/vpod-calendar.c" -o "$tmp/vpod-host" -lm -lpthread

cat > "$tmp/fake-runner" <<EOF
#!/bin/sh
env | sort > "\$FAKE_RUNNER_OUT"
exit 0
EOF
chmod +x "$tmp/fake-runner"

# 2a. VPOD_DRIVE_LOCATION claims the store and points VDISK at its drive;
#     foreign files keep their bytes and the marker is written once.
mkdir -p "$tmp/card/Music" "$tmp/data"
printf 'owner file\n' > "$tmp/card/keep.txt"
printf 'ID3 song\n' > "$tmp/card/Music/song.mp3"
stat -f '%m %z' "$tmp/card/keep.txt" > "$tmp/keep.before" 2>/dev/null ||
    stat -c '%Y %s' "$tmp/card/keep.txt" > "$tmp/keep.before"

env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env1" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    VPOD_DRIVE_LOCATION="$tmp/card" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log1"

grep -qx "VDISK=$tmp/card" "$tmp/env1" ||
    fail "VDISK is not the chosen folder (see $tmp/env1)"
[ "$(cat "$tmp/card/.vpod-store/vpod-owned")" = "vpod-store 1" ] ||
    fail "marker missing or wrong"
[ ! -e "$tmp/card/.vpod-store/drive" ] || fail "nested drive was made"
[ "$(cat "$tmp/card/keep.txt")" = "owner file" ] || fail "foreign file altered"
mkdir -p "$tmp/card/iPod_Control"
printf 'guest wrote this\n' > "$tmp/card/iPod_Control/guest.txt"

# The menu's Save writes the same key=value line the other toggles write
# (settings_set_str -> settings_write_value; the writer keeping unrelated
# keys is already covered by the host self-test's battery toggle).
printf 'theme=dark\n' > "$tmp/settings.conf"
printf 'storage_location=%s\n' "$tmp/card" >> "$tmp/settings.conf"

# 2b. Restart without the env var: the saved settings choice reclaims the
#     same store; the guest's files and the foreign files are still there.
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env2" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log2"

grep -qx "VDISK=$tmp/card" "$tmp/env2" ||
    fail "settings storage_location not honoured on restart"
[ "$(cat "$tmp/card/keep.txt")" = "owner file" ] || fail "foreign file altered after restart"
[ "$(cat "$tmp/card/iPod_Control/guest.txt")" = "guest wrote this" ] ||
    fail "guest files lost across restart"
[ "$(cat "$tmp/card/Music/song.mp3")" = "ID3 song" ] || fail "media outside the store altered"

# 2c. An unowned .vpod-store is refused: the host keeps the app-owned drive
#     and the folder's contents are untouched.
mkdir -p "$tmp/badcard/.vpod-store"
printf 'not vpods\n' > "$tmp/badcard/.vpod-store/secret"
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env3" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    VPOD_DRIVE_LOCATION="$tmp/badcard" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log3" || true

grep -qx "VDISK=$tmp/data/drive" "$tmp/env3" ||
    fail "refused store did not fall back to the app-owned drive"
[ "$(cat "$tmp/badcard/.vpod-store/secret")" = "not vpods" ] ||
    fail "refused store contents altered"
[ ! -e "$tmp/badcard/.vpod-store/vpod-owned" ] || fail "marker written into a refused store"
grep -q "refusing\|not vPod\|vpod-store" "$tmp/log3" || cat "$tmp/log3" || true
grep -q "vpod-host: storage:" "$tmp/log3" || fail "no explanation on stderr for the refused store"

# 2d. A missing card location also falls back (nothing erased anywhere).
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env4" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    VPOD_DRIVE_LOCATION="$tmp/gone-card" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log4" || true

grep -qx "VDISK=$tmp/data/drive" "$tmp/env4" ||
    fail "absent location did not fall back to the app-owned drive"
grep -q "keeping the app-owned drive" "$tmp/log4" ||
    fail "absent-location fallback is not explained"

# 2e. The saved card pulled while the guest runs stops it cleanly: the
#     runner is reaped on its own (the bounded stop), the row is marked, and
#     the saved location survives for the next boot.
cat > "$tmp/stub-runner" <<'EOF'
#!/bin/sh
env | sort > "$FAKE_RUNNER_OUT"
exec sleep 30
EOF
chmod +x "$tmp/stub-runner"
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env5" \
    VPOD_RUNNER="$tmp/stub-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    "$tmp/vpod-host" --system reprise >"$tmp/out5" 2>"$tmp/log5" &
host5=$!
for i in $(seq 1 50); do [ -f "$tmp/env5" ] && break; sleep 0.1; done
[ -f "$tmp/env5" ] || { kill "$host5" 2>/dev/null; fail "stub runner never started (see $tmp/log5)"; }
grep -qx "VDISK=$tmp/card" "$tmp/env5" ||
    fail "2e: saved card not used before removal"
mv "$tmp/card" "$tmp/card.gone"
for i in $(seq 1 80); do
    [ -z "$(pgrep -P "$host5" 2>/dev/null)" ] && break
    sleep 0.1
done
grep -q "vPod's drive folder is gone" "$tmp/log5" || fail "no drive-gone line before the stop"
grep -q "vPod stopped. Set up its drive again to continue." "$tmp/log5" ||
    fail "no stopped/set-up-again line after the stop"
[ -z "$(pgrep -P "$host5" 2>/dev/null)" ] || fail "stub runner survived the drive loss"
kill "$host5" 2>/dev/null || true
wait "$host5" 2>/dev/null || true
mv "$tmp/card.gone" "$tmp/card"

# 2f. The same boot cycle with the card back reclaims it: the failed claim
#     is re-judged every boot, never latched.
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env6" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log6"
grep -qx "VDISK=$tmp/card" "$tmp/env6" ||
    fail "reclaimed card not used after the card came back"

# 2g. Legacy installs keep using their nested .vpod-store/drive.
mkdir -p "$tmp/legacy/.vpod-store/drive"
printf 'vpod-store 1\n' > "$tmp/legacy/.vpod-store/vpod-owned"
env -i PATH="$PATH" HOME="$tmp" FAKE_RUNNER_OUT="$tmp/env7" \
    VPOD_RUNNER="$tmp/fake-runner" VPOD_DATA_DIR="$tmp/data" \
    VPOD_SETTINGS_FILE="$tmp/settings.conf" \
    VPOD_DRIVE_LOCATION="$tmp/legacy" \
    "$tmp/vpod-host" --system reprise >/dev/null 2>"$tmp/log7"
grep -qx "VDISK=$tmp/legacy/.vpod-store/drive" "$tmp/env7" ||
    fail "legacy nested drive not used"

echo "test-storage.sh: ok"
