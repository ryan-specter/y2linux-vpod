#!/bin/sh
# Host test for iridium-repair's mode check: a lost execute bit on
# /usr/bin/podium-flags must be reported by check and restored by repair.
# This is the failure that left the live player with no flag watcher or
# Wi-Fi Dropbear even though the file's contents were intact. One pass also
# hides stat -c, as BusyBox on the player does, to exercise the ls fallback.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root="$tmp/root"
state="$tmp/state"
mkdir -p "$root/usr/bin" "$state"
cp "$poc/podium-flags" "$root/usr/bin/podium-flags"
chmod 755 "$root/usr/bin/podium-flags"
cp "$poc/iridium-repair" "$root/usr/bin/iridium-repair"
chmod 755 "$root/usr/bin/iridium-repair"
printf 'old deployed front end\n' > "$root/usr/bin/podium-emulator"
chmod 755 "$root/usr/bin/podium-emulator"

# A stat that rejects the GNU form makes mode_octal take the ls path.
mkdir -p "$tmp/no-gnu-stat"
cat > "$tmp/no-gnu-stat/stat" <<'NO_STAT'
#!/bin/sh
exit 1
NO_STAT
chmod 755 "$tmp/no-gnu-stat/stat"

run_repair()
{
    IRIDIUM_ROOT="$root" IRIDIUM_DATA="$state" \
        sh "$root/usr/bin/iridium-repair" "$@"
}

run_repair_busybox()
{
    PATH="$tmp/no-gnu-stat:$PATH" IRIDIUM_ROOT="$root" IRIDIUM_DATA="$state" \
        sh "$root/usr/bin/iridium-repair" "$@"
}

run_repair snapshot >/dev/null 2>&1 ||
    { echo "FAIL: snapshot failed" >&2; exit 1; }

if ! run_repair check --quiet; then
    echo "FAIL: a clean snapshot reported drift" >&2
    exit 1
fi
if ! run_repair_busybox check --quiet; then
    echo "FAIL: the BusyBox-style stat fallback reported drift" >&2
    exit 1
fi

# A deployment without a snapshot is drift: the overlay build returns. The
# deploy path must snapshot after it copies a new binary.
printf 'fixed deployed front end\n' > "$root/usr/bin/podium-emulator"
chmod 755 "$root/usr/bin/podium-emulator"
if run_repair check --quiet; then
    echo "FAIL: an unsnapshotted front end passed check" >&2
    exit 1
fi
run_repair repair >/dev/null 2>&1 ||
    { echo "FAIL: repair failed after a deployment" >&2; exit 1; }
[ "$(cat "$root/usr/bin/podium-emulator")" = "old deployed front end" ] ||
    { echo "FAIL: repair did not restore the snapshot front end" >&2; exit 1; }

# After the deploy snapshots it, the fixed build is the one repaired against.
printf 'fixed deployed front end\n' > "$root/usr/bin/podium-emulator"
chmod 755 "$root/usr/bin/podium-emulator"
run_repair snapshot >/dev/null 2>&1 ||
    { echo "FAIL: snapshot after deployment failed" >&2; exit 1; }
if ! run_repair check --quiet; then
    echo "FAIL: the deployed build still reports drift" >&2
    exit 1
fi
printf 'stale rootfs build\n' > "$root/usr/bin/podium-emulator"
chmod 755 "$root/usr/bin/podium-emulator"
run_repair repair >/dev/null 2>&1 ||
    { echo "FAIL: repair failed against a stale front end" >&2; exit 1; }
[ "$(cat "$root/usr/bin/podium-emulator")" = "fixed deployed front end" ] ||
    { echo "FAIL: repair did not restore the snapshotted fixed build" >&2; exit 1; }

chmod 644 "$root/usr/bin/podium-flags"
if run_repair check --quiet; then
    echo "FAIL: a non-executable podium-flags passed check" >&2
    exit 1
fi
if run_repair_busybox check --quiet; then
    echo "FAIL: the BusyBox fallback missed a non-executable file" >&2
    exit 1
fi

run_repair repair >/dev/null 2>&1 ||
    { echo "FAIL: repair failed" >&2; exit 1; }

[ "$(ls -ld "$root/usr/bin/podium-flags" | cut -c2-10)" = "rwxr-xr-x" ] ||
    { echo "FAIL: repair did not restore mode 755" >&2; exit 1; }
if ! run_repair check --quiet; then
    echo "FAIL: the restored file still reports drift" >&2
    exit 1
fi
if ! run_repair_busybox check --quiet; then
    echo "FAIL: the BusyBox fallback still reports drift after repair" >&2
    exit 1
fi

echo "test-repair-mode: ok"
