#!/bin/sh
# test-y2reborn-panel.sh: the Y2 Reborn front end (vpod-y2reborn-panel.c).
# Compiles the panel, renders every screen to a PPM at the Y2 panel size
# (480x360) and drives it with the shared key bytes the physical wheel and
# buttons produce: onboarding choice persistence, Play launch request, Get
# More stage/apply, Gaming Extras toggle and gx.cmd verbs, catalog refresh,
# System mode persistence, and the guest frame stream (IPF1/IPE1) presented
# unmodified 1:1, gated in Play until GAME_LIFE says a game is running.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vpod-y2reborn-panel.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

if ! command -v cc >/dev/null 2>&1; then
    echo "test-y2reborn-panel: no host cc; skipping"
    exit 0
fi
cc -O2 -Wall -Wextra -std=c99 -o "$tmp/panel" "$here/vpod-y2reborn-panel.c" ||
    fail "panel does not compile"

python3 - "$tmp" <<'PY'
import plistlib, sys
from pathlib import Path
t = Path(sys.argv[1])
for gid, name, ver in (("doom", "Reprise Doom", "1.4.2"), ("klondike", "Klondike", "1.0")):
    d = t / "drive/Reprise/Games" / gid
    d.mkdir(parents=True)
    (d / "Manifest.plist").write_bytes(plistlib.dumps({
        "GUID": gid, "Name": name, "Version": ver, "Publisher": "Test Studio",
        "Released": "2026-01-01", "Description": "Fixture game.", "Files": []},
        fmt=plistlib.FMT_XML))
PY

mkdir -p "$tmp/state/tmp" "$tmp/sd"
cat > "$tmp/ctl" <<'EOF'
#!/bin/sh
echo "$*" >> "$CTL_LOG"
case "$1" in
--list) printf 'game\tdemo\tDemo Game\t1.2\t120000\t-\ngame\tfreedoom\tFreedoom\t0.12\t999\tupdate\nextension\thomebrew\tHomebrew\t0.4\t1536\tinstalled\n' ;;
--updates) printf 'game\tfreedoom\tFreedoom\t1.3\n' ;;
--catalog-refresh) printf 'PROGRESS\tcatalog\trefresh\t0\t0\trefreshing\nok\tcatalog\t5\t1\n' ;;
--stage) printf 'PROGRESS\t%s\t%s\t0\t100\tdownloading\nPROGRESS\t%s\t%s\t100\t100\tdownloaded\nok\n' "$2" "$3" "$2" "$3" ;;
--apply) printf 'PROGRESS\tapply\tall\t1\t1\tdone\nok\t1\n' ;;
--update-all) printf 'PROGRESS\tupdate\tfreedoom\t1\t1\tupdate staged\nok\t1\n' ;;
--install-file) printf 'ok\n' ;;
esac
EOF
chmod +x "$tmp/ctl"

# 1. Every screen renders a distinct, non-blank 480x360 frame.
shot() { # shot SCREEN KEYS OUT
    printf '%s' "$2" | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" \
        RUNNER_TMP="$tmp/state/tmp" VPOD_PLAY=1 \
        "$tmp/panel" --screen "$1" --state "$tmp/state" --drive "$tmp/drive" \
        --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$3" >/dev/null 2>&1
}
shot splash "" "$tmp/splash.ppm"
shot onboard "" "$tmp/onboard.ppm"
shot play "" "$tmp/play.ppm"
shot get-more "" "$tmp/get-more.ppm"
shot extras "" "$tmp/extras.ppm"
shot updates "" "$tmp/updates.ppm"
shot system "" "$tmp/system.ppm"
shot progress "" "$tmp/progress.ppm"
shot guest "" "$tmp/guest.ppm"
python3 - "$tmp" <<'PY'
import sys
from pathlib import Path
t = Path(sys.argv[1])
seen = {}
for name in ("splash", "onboard", "play", "get-more", "extras", "updates", "system", "progress", "guest"):
    data = (t / f"{name}.ppm").read_bytes()
    head, rest = data.split(b"\n255\n", 1)
    assert head == b"P6\n480 360", (name, head)
    assert len(rest) == 480 * 360 * 3, (name, len(rest))
    colors = set(rest[i:i+3] for i in range(0, len(rest), 3))
    assert len(colors) > 4, (name, len(colors))
    seen[name] = hash(rest)
assert len(set(seen.values())) == len(seen), "two screens rendered identically"
print("PASS: nine 480x360 screens render distinctly")
PY

# 2. Onboarding: wheel chooses a storage scope and saves the launcher choice.
rm -f "$tmp/state/storage.choice"
printf 'e\n' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_SD_ROOT="$tmp/sd" \
    "$tmp/panel" --screen onboard --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/on.ppm" >/dev/null
grep -qx 'VPOD_DRIVE_SCOPE=sd-folder' "$tmp/state/storage.choice" || fail "onboard card 2 did not save sd-folder"
grep -qx "VPOD_DRIVE_LOCATION=$tmp/sd/vpod" "$tmp/state/storage.choice" || fail "onboard card 2 location wrong"
[ -d "$tmp/sd/vpod" ] || fail "onboard card 2 did not create the folder on the card"
printf 'ee\n' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_SD_ROOT="$tmp/sd" \
    "$tmp/panel" --screen onboard --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/on2.ppm" >/dev/null
grep -qx 'VPOD_DRIVE_SCOPE=folder' "$tmp/state/storage.choice" || fail "onboard card 3 did not save folder"
printf '\n' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_SD_ROOT="$tmp/sd" \
    "$tmp/panel" --screen onboard --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/on3.ppm" >/dev/null
grep -qx 'VPOD_DRIVE_SCOPE=sd-root' "$tmp/state/storage.choice" || fail "onboard card 1 did not save sd-root"
echo "PASS: storage onboarding saves the choice for every option"

# 3. Play: wheel moves the selection, Select stages the launch request and
#    seeds the usb-debug Play defaults.
rm -rf "$tmp/drive/Reprise/Data"
printf 'e' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_PLAY=1 \
    "$tmp/panel" --screen play --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/play1.ppm" >/dev/null
printf 'e\n' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_PLAY=1 \
    "$tmp/panel" --screen play --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/play2.ppm" >/dev/null
python3 - "$tmp" <<'PY'
import sys
from pathlib import Path
t = Path(sys.argv[1])
a = (t / "play1.ppm").read_bytes(); b = (t / "play2.ppm").read_bytes()
assert a != b, "wheel did not move the Play selection"
PY
req=$(cat "$tmp/drive/Reprise/Data/Extensions/play-launcher/request" 2>/dev/null || :)
[ -n "$req" ] || fail "Select on a game did not stage the play-launcher request"
[ -f "$tmp/drive/Reprise/Data/Extensions/usb-debug/.settings/0003" ] ||
    fail "Play launch did not seed the usb-debug settings"
python3 - "$tmp/drive/Reprise/Data/Extensions/usb-debug/.settings" <<'PY'
import sys
from pathlib import Path
ud = Path(sys.argv[1])
assert (ud / "0003").read_bytes() == b"\x01\x04\x01\x00\x00\x00", (ud / "0003").read_bytes()
assert (ud / "0002").read_bytes() == b"\x01\x04\x00\x00\x00\x00", (ud / "0002").read_bytes()
PY
echo "PASS: Play shelf selection, launch request and exact 6-byte USB-debug seeding ($req)"

# 4. Get More: Select stages and applies the item through the Reborn bridge.
: > "$tmp/ctl.log"
printf '\n' | env CTL_LOG="$tmp/ctl.log" VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" \
    "$tmp/panel" --screen get-more --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/gm.ppm" >/dev/null
grep -qx -- "--stage game demo" "$tmp/ctl.log" || fail "Get More Select did not stage the item"
grep -qx -- "--apply $tmp/drive" "$tmp/ctl.log" || fail "Get More install did not apply to the drive"
# Right from Get More refreshes the catalog (Updates screen).
: > "$tmp/ctl.log"
printf 'F' | env CTL_LOG="$tmp/ctl.log" VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" \
    "$tmp/panel" --screen get-more --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/up.ppm" >/dev/null
grep -qx -- "--catalog-refresh" "$tmp/ctl.log" || fail "Get More Right did not refresh the catalog"
echo "PASS: Get More installs through the bridge and refreshes the catalog"

# 5. Gaming Extras: toggle persists, Pause writes gx.cmd with increasing seq,
#    state comes from gx.state.
printf 'enabled=1\npaused=1\nslots=slot1\nrewind_frames=14\nrewind_span_ms=12000\n' > "$tmp/state/tmp/gx.state"
printf '\n' | env VPOD_PLAY=1 VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" RUNNER_TMP="$tmp/state/tmp" \
    "$tmp/panel" --screen extras --gx 1 --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/ex1.ppm" >/dev/null
[ "$(cat "$tmp/state/gaming-extras" 2>/dev/null)" = "0" ] || fail "Gaming Extras toggle did not persist OFF"
rm -f "$tmp/state/tmp/gx.cmd"
printf 'e\n' | env VPOD_PLAY=1 VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" RUNNER_TMP="$tmp/state/tmp" \
    "$tmp/panel" --screen extras --gx 1 --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/ex2.ppm" >/dev/null
grep -qx '1 resume' "$tmp/state/tmp/gx.cmd" || fail "Pause row did not write gx.cmd ($(cat "$tmp/state/tmp/gx.cmd" 2>/dev/null))"
printf 'ee\n' | env VPOD_PLAY=1 VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" RUNNER_TMP="$tmp/state/tmp" \
    "$tmp/panel" --screen extras --gx 1 --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/ex3.ppm" >/dev/null
grep -qE '^[0-9]+ save slot1$' "$tmp/state/tmp/gx.cmd" || fail "Quick Save row did not write gx.cmd"
echo "PASS: Gaming Extras toggle, pause and save commands"

# 6. System: Select toggles Performance/Accurate and persists it; the
#    Updates screen with rows stages and applies every update.
printf '\n' | env VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_EMU_MODE=performance \
    "$tmp/panel" --screen system --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/sys2.ppm" >/dev/null
[ "$(cat "$tmp/state/mode")" = "accurate" ] || fail "System mode toggle did not persist accurate"
: > "$tmp/ctl.log"
printf '\n' | env CTL_LOG="$tmp/ctl.log" VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" \
    "$tmp/panel" --screen updates --state "$tmp/state" --drive "$tmp/drive" \
    --tmp "$tmp/state/tmp" --ctl "$tmp/ctl" --shot "$tmp/upd.ppm" >/dev/null
grep -qx -- "--update-all" "$tmp/ctl.log" || fail "Updates Select did not run update-all"
grep -qx -- "--apply $tmp/drive" "$tmp/ctl.log" || fail "Updates did not apply"
echo "PASS: System mode persistence and update-all"

# 7. Guest frames: an IPF1 frame shows 1:1 centred on the 480x360 panel only
#    when the guest says a game is running (IPE1 GAME_LIFE=1), and the panel
#    returns to the shelf when the runner exits (exit to menu).
cat > "$tmp/frame-runner" <<'EOF'
#!/bin/sh
fifo="$FAKE_FIFO"
rm -f "$fifo"; mkfifo "$fifo"
exec 4>"$fifo"
python3 - "$GAME_LIFE" <<'PY' >&4
import struct, sys
w, h = 320, 240
hdr = b"IPF1" + struct.pack("<HHIB3x", w, h, 1, 0)
sys.stdout.buffer.write(hdr + struct.pack("<H", 0xF81F) * (w * h))
if sys.argv[1] == "1":
    sys.stdout.buffer.write(b"IPE1" + struct.pack("<H2xI4x", 7, 1))
sys.stdout.buffer.flush()
PY
sleep "${RUNNER_SLEEP:-2}"
EOF
chmod +x "$tmp/frame-runner"

guest_px() { # guest_px FB -> prints the RGB565 pixel at panel centre (240,180)
    python3 - "$1" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
print("%04x" % struct.unpack_from("<H", data, (180 * 480 + 240) * 2)[0])
PY
}

rm -f "$tmp/no-gui.fb" "$tmp/frames.fifo"
( sleep 3 ) | env FAKE_FIFO="$tmp/frames.fifo" GAME_LIFE=0 RUNNER_SLEEP=4 \
    VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_PLAY=1 \
    "$tmp/panel" --state "$tmp/state" --drive "$tmp/drive" --tmp "$tmp/state/tmp" \
    --ctl "$tmp/ctl" --play doom --runner "$tmp/frame-runner" \
    --guest-fifo "$tmp/frames.fifo" --fb "$tmp/no-gui.fb" >/dev/null 2>"$tmp/nogui.err" || true
[ "$(guest_px "$tmp/no-gui.fb")" != "f81f" ] ||
    fail "Play mode painted the guest before GAME_LIFE said a game runs"

rm -f "$tmp/game.fb" "$tmp/frames.fifo"
( sleep 3 ) | env FAKE_FIFO="$tmp/frames.fifo" GAME_LIFE=1 RUNNER_SLEEP=4 \
    VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_PLAY=1 \
    "$tmp/panel" --state "$tmp/state" --drive "$tmp/drive" --tmp "$tmp/state/tmp" \
    --ctl "$tmp/ctl" --play doom --runner "$tmp/frame-runner" \
    --guest-fifo "$tmp/frames.fifo" --fb "$tmp/game.fb" >/dev/null 2>"$tmp/game.err" || true
[ "$(guest_px "$tmp/game.fb")" = "f81f" ] ||
    fail "guest frame not presented unmodified 1:1 at the panel centre"
echo "PASS: guest frames gated by GAME_LIFE and presented 1:1 unmodified"

# 8. Exit to menu: when the runner exits the panel returns to the shelf.
rm -f "$tmp/back.fb" "$tmp/frames.fifo"
( sleep 4 ) | env FAKE_FIFO="$tmp/frames.fifo" GAME_LIFE=1 RUNNER_SLEEP=0.5 \
    VPOD_STATE_DIR="$tmp/state" VDISK="$tmp/drive" VPOD_PLAY=1 \
    "$tmp/panel" --state "$tmp/state" --drive "$tmp/drive" --tmp "$tmp/state/tmp" \
    --ctl "$tmp/ctl" --play doom --runner "$tmp/frame-runner" \
    --guest-fifo "$tmp/frames.fifo" --fb "$tmp/back.fb" >/dev/null 2>&1 || true
[ "$(guest_px "$tmp/back.fb")" != "f81f" ] ||
    fail "panel stayed on the guest after the runner exited"
echo "PASS: runner exit returns to the Play shelf"

echo "test-y2reborn-panel: ok"
