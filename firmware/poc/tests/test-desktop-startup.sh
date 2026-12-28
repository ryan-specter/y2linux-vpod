#!/bin/sh
# Host/stub test for iridium-desktop startup ordering, home ownership, stale
# X lock cleanup, early Xorg failure detection, Xorg.log preservation before
# unbind_host, and vPod unmount cleanup on failure and normal exit.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tool=$poc/iridium-desktop
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

# Build a stub environment with fake root/mount/chroot/Xorg helpers on PATH.
mkdir -p "$tmp/bin" "$tmp/desktop-ro/usr/share/dbus-1" "$tmp/root/etc/X11/xorg.conf.d" \
    "$tmp/root/etc/xdg/openbox" "$tmp/root/usr/bin" "$tmp/root/home/iridium" \
    "$tmp/root/tmp/.X11-unix" "$tmp/root/run/iridium" "$tmp/root/dev/shm" \
    "$tmp/root/media/iPod" "$tmp/root/media/sd" "$tmp/root/proc" "$tmp/root/sys" \
    "$tmp/run" "$tmp/state" "$tmp/podium" "$tmp/logs" "$tmp/mounts-state"

: > "$tmp/desktop-ro/usr/share/dbus-1/system.conf"
printf 'iridium:x:1000:1000::/home/iridium:/bin/sh\n' > "$tmp/root/etc/passwd"
printf 'audio:x:18:iridium\n' > "$tmp/root/etc/group"
: > "$tmp/mounts"
: > "$tmp/order"
: > "$tmp/chown.log"
: > "$tmp/vpod.log"

# Fake system utilities (chroot, id, mount, mountpoint, umount, chown, chgrp, chmod, pidof).
# Prefer native true/false binaries when present to avoid ~100 redundant sh forks on macOS.
true_bin=""; false_bin=""
for b in /usr/bin/true /bin/true; do [ -x "$b" ] && { true_bin=$b; break; }; done
for b in /usr/bin/false /bin/false; do [ -x "$b" ] && { false_bin=$b; break; }; done
make_true() { if [ -n "$true_bin" ]; then ln -sf "$true_bin" "$1"; else printf '#!/bin/sh\nexit 0\n' > "$1"; fi; }
make_false() { if [ -n "$false_bin" ]; then ln -sf "$false_bin" "$1"; else printf '#!/bin/sh\nexit 1\n' > "$1"; fi; }
real_chmod=$(command -v chmod)

cat > "$tmp/bin/id" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "-u" ] && [ "$#" -eq 1 ]; then echo 0; exit 0; fi
if [ "${1:-}" = "-u" ] && [ "${2:-}" = "iridium" ]; then echo 1000; exit 0; fi
if [ "${1:-}" = "-g" ] && [ "${2:-}" = "iridium" ]; then echo 1000; exit 0; fi
echo "uid=1000(iridium) gid=1000(iridium)"
EOF

cat > "$tmp/bin/chroot" <<EOF
#!/bin/sh
root=\$1; shift
# Export fake root so Xorg/dbus-daemon/su stubs act inside \$root.
export FAKE_ROOT="\$root"
cmd=\$1; shift
case "\$cmd" in
    /usr/bin/Xorg|/usr/bin/Xvfb) exec "\$FAKE_ROOT\$cmd" "\$@" ;;
    dbus-uuidgen|dbus-daemon|su|x11vnc|mkpasswd|chpasswd) exec "\$cmd" "\$@" ;;
    id) exec id "\$@" ;;
    *) exit 0 ;;
esac
EOF

cat > "$tmp/bin/mount" <<EOF
#!/bin/sh
# Track bind_desktop_ro and tmpfs mounts and simulate /usr/share becoming visible.
last=""
for a in "\$@"; do last=\$a; done
if [ "\$last" = "$tmp/root/usr/share" ]; then
    echo "bind_desktop_ro" >> "$tmp/order"
    cp -R "$tmp/desktop-ro/usr/share/." "$tmp/root/usr/share/"
fi
printf '%s\n' "\$*" >> "$tmp/mounts-recorded"
mkdir -p "$tmp/mounts-state\$last"
: > "$tmp/mounts-state\$last/.mounted"
EOF

cat > "$tmp/bin/mountpoint" <<EOF
#!/bin/sh
[ "\${1:-}" = "-q" ] && shift
[ -f "$tmp/mounts-state\$1/.mounted" ]
EOF

cat > "$tmp/bin/umount" <<EOF
#!/bin/sh
[ "\${1:-}" = "-l" ] && shift
tgt=\$1
rm -f "$tmp/mounts-state\$tgt/.mounted"
if [ "\$tgt" = "$tmp/root/tmp" ]; then
    echo "umount_tmp" >> "$tmp/order"
    rm -rf "$tmp/root/tmp/"* "$tmp/root/tmp/".X* 2>/dev/null || :
fi
EOF

cat > "$tmp/bin/chown" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$tmp/chown.log"
EOF

make_true "$tmp/bin/chgrp"
make_true "$tmp/bin/chmod"
make_false "$tmp/bin/pidof"

# Fake dbus-daemon: fails unless bind_desktop_ro already exposed system.conf.
cat > "$tmp/bin/dbus-daemon" <<EOF
#!/bin/sh
echo "dbus-daemon" >> "$tmp/order"
if [ ! -f "$tmp/root/usr/share/dbus-1/system.conf" ]; then
    echo 'dbus[1]: Failed to start message bus: Failed to open "/usr/share/dbus-1/system.conf": No such file or directory' >&2
    exit 1
fi
mkdir -p "$tmp/root/run/dbus"
: > "$tmp/root/run/dbus/system_bus_socket"
exit 0
EOF

make_true "$tmp/bin/dbus-uuidgen"
make_true "$tmp/bin/x11vnc"

cat > "$tmp/bin/su" <<'EOF'
#!/bin/sh
echo "su:$*" >> "$FAKE_ROOT/../order"
exit 0
EOF

# Fake sudo and neofetch inside $ROOT so package bootstrap is skipped.
printf '#!/bin/sh\nexit 0\n' > "$tmp/root/usr/bin/sudo"
printf '#!/bin/sh\nexit 0\n' > "$tmp/root/usr/bin/neofetch"

# Fake iridium-pointer: writes two device lines and execs sleep so kill reaps it.
cat > "$tmp/bin/iridium-pointer" <<'EOF'
#!/bin/sh
echo /dev/input/event98
echo /dev/input/event99
exec sleep 30
EOF

# Fake iridium-vpod: records mount/bind/unshare/umount and updates fake /proc/mounts.
cat > "$tmp/bin/iridium-vpod" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$tmp/vpod.log"
case "\${1:-}" in
    mount)
        printf '/dev/loop9 %s vfat rw 0 0\n' "\$2" >> "$tmp/mounts"
        : > "$tmp/vpod-mounted"
        ;;
    bind)
        : > "$tmp/vpod-bound"
        ;;
    unshare)
        rm -f "$tmp/vpod-bound"
        ;;
    umount)
        rm -f "$tmp/vpod-mounted"
        ;;
esac
exit 0
EOF

# Fake iridium-desktop-storage: passes through $ROOT cleanly.
cat > "$tmp/bin/iridium-desktop-storage" <<EOF
#!/bin/sh
case "\${1:-}" in
    mount) echo "$tmp/root" ;;
    *) exit 0 ;;
esac
EOF

chmod +x "$tmp/bin/"* "$tmp/root/usr/bin/sudo" "$tmp/root/usr/bin/neofetch"

export PATH="$tmp/bin:$PATH"
export IRIDIUM_DESKTOP_ROOT="$tmp/root"
export IRIDIUM_DESKTOP_RO="$tmp/desktop-ro"
export IRIDIUM_STATE="$tmp/state"
export IRIDIUM_DESKTOP_LOG="$tmp/logs/desktop.log"
export IRIDIUM_POINTER="$tmp/bin/iridium-pointer"
export IRIDIUM_KMOD="$tmp/kmod"
export IRIDIUM_DESKTOP_RUN="$tmp/run"
export IRIDIUM_VPOD="$tmp/bin/iridium-vpod"
export IRIDIUM_PODIUM_DIR="$tmp/podium"
export IRIDIUM_DESKTOP_STORAGE="$tmp/bin/iridium-desktop-storage"
export IRIDIUM_MOUNTS_FILE="$tmp/mounts"

# --- Case 1: Early Xorg failure, stale lock cleanup, Xorg.log saved, vPod cleaned ---
: > "$tmp/root/tmp/.X0-lock"
: > "$tmp/root/tmp/.X11-unix/X0"
cat > "$tmp/root/usr/bin/Xorg" <<EOF
#!/bin/sh
# Fail if stale lock/socket was not removed before launching Xorg.
if [ -e "$tmp/root/tmp/.X0-lock" ] || [ -e "$tmp/root/tmp/.X11-unix/X0" ]; then
    echo "stale lock remained" > "$tmp/root/tmp/Xorg.log"
    exit 1
fi
echo "(EE) Fatal server error: simulated-early-xorg-crash" > "$tmp/root/tmp/Xorg.log"
echo "stderr-xorg-boom" >&2
exit 1
EOF
"$real_chmod" +x "$tmp/root/usr/bin/Xorg"

t0=$(date +%s)
if sh "$tool" run iridium; then
    fail "expected run to fail when Xorg exits early"
fi
t1=$(date +%s)
elapsed=$((t1 - t0))
# The X poll ceiling is 20s (100 * 0.2s); an early Xorg exit must abort far sooner.
[ "$elapsed" -lt 15 ] || fail "early Xorg exit took ${elapsed}s instead of failing fast"

# Verify bind_desktop_ro ran before dbus-daemon and dbus-daemon succeeded.
ro_line=$(grep -n '^bind_desktop_ro$' "$tmp/order" | head -n1 | cut -d: -f1)
dbus_line=$(grep -n '^dbus-daemon$' "$tmp/order" | head -n1 | cut -d: -f1)
[ -n "$ro_line" ] && [ -n "$dbus_line" ] && [ "$ro_line" -lt "$dbus_line" ] || \
    fail "bind_desktop_ro ($ro_line) did not run before dbus-daemon ($dbus_line)"
! grep -q "system.conf" "$IRIDIUM_DESKTOP_LOG" || fail "dbus-daemon failed to read system.conf"

# Verify /home/iridium dirs and ownership fix ran.
for d in .cache .dbus .config .local; do
    [ -d "$tmp/root/home/iridium/$d" ] || fail "missing $d in user home"
done
grep -q -- "-R 1000:1000 $tmp/root/home/iridium" "$tmp/chown.log" || \
    fail "chown -R 1000:1000 not invoked on user home: $(cat "$tmp/chown.log")"

# Verify Xorg.log and stderr were saved to $LOG before unbind_host wiped $tmp/root/tmp.
grep -q "the X server exited early" "$IRIDIUM_DESKTOP_LOG" || fail "missing early-exit message in log"
grep -q "simulated-early-xorg-crash" "$IRIDIUM_DESKTOP_LOG" || fail "Xorg.log tail was not captured before unbind_host"
grep -q "stderr-xorg-boom" "$IRIDIUM_DESKTOP_LOG" || fail "Xorg stderr tail was not captured before unbind_host"
grep -q '^umount_tmp$' "$tmp/order" || fail "unbind_host did not unmount tmp"

# Verify umount_vpod released both /media/internal/music (unshare) and /media/iPod (umount).
grep -q '^unshare$' "$tmp/vpod.log" || fail "vpod unshare not called on failure"
grep -q "^umount $tmp/root/media/iPod$" "$tmp/vpod.log" || fail "vpod umount not called on failure"
[ ! -e "$tmp/vpod-bound" ] && [ ! -e "$tmp/vpod-mounted" ] || fail "vPod remained mounted after Xorg failure"

# --- Case 2: Successful Xorg socket creation and clean exit ---
rm -rf "$tmp/root/usr/share/"* "$tmp/order" "$tmp/vpod.log" "$tmp/chown.log" "$IRIDIUM_DESKTOP_LOG"
: > "$tmp/order"
: > "$tmp/vpod.log"
: > "$tmp/chown.log"
mkdir -p "$tmp/root/tmp/.X11-unix"

cat > "$tmp/root/usr/bin/Xorg" <<EOF
#!/bin/sh
mkdir -p "$tmp/root/tmp/.X11-unix"
exec python3 -c '
import os, socket, time, sys
p = sys.argv[1]
if os.path.exists(p): os.unlink(p)
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.bind(p)
s.listen(1)
while True:
    time.sleep(1)
' "$tmp/root/tmp/.X11-unix/X0"
EOF
"$real_chmod" +x "$tmp/root/usr/bin/Xorg"

sh "$tool" run iridium || fail "expected clean run to succeed"
grep -q "session on mirror" "$IRIDIUM_DESKTOP_LOG" || fail "missing session started log"
grep -q "desktop: stopped" "$IRIDIUM_DESKTOP_LOG" || fail "missing clean stop log"
[ ! -e "$tmp/vpod-bound" ] && [ ! -e "$tmp/vpod-mounted" ] || fail "vPod remained mounted after clean exit"

echo "test-desktop-startup: ok"