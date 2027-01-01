#!/bin/sh
# test-reborn-app.sh: host proof of the vPod and vPod Play Reborn apps with the
# Beta 10 SDK simulator (no player needed). Drives the real app sources through
# y2app sim with tests/mock-runner.py standing in for the vPod engine, and
# checks the frames, staged requests, key bytes and installed game files.
#
#   sh platform/y2reborn-sdk/test-reborn-app.sh [SHOTS_DIR]
set -eu

here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
shots=${1:-}
PY=${PYTHON:-}
if [ -z "$PY" ]; then
    for c in /opt/homebrew/bin/python3.12 python3.12 python3.11 python3; do
        if command -v "$c" >/dev/null 2>&1 && "$c" -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)'; then
            PY=$c; break
        fi
    done
fi
[ -n "$PY" ] || { echo "test-reborn-app: need Python 3.10+ (the SDK y2app uses PEP 604 types)" >&2; exit 1; }

sdk=${Y2_SDK_DIR:-}
if [ -z "$sdk" ]; then
    for c in "$here/build/sdk/sdk" "$HOME/Documents/GitHub/y2linux/sdk"; do
        if [ -f "$c/y2app" ]; then sdk=$c; break; fi
    done
fi
if [ -z "$sdk" ] || [ ! -f "$sdk/y2app" ]; then
    tmp_sdk=$(mktemp -d)
    git -C "${Y2LINUX_REPO:-$HOME/Documents/GitHub/y2linux}" archive origin/main sdk | tar -x -C "$tmp_sdk"
    sdk="$tmp_sdk/sdk"
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM
mkdir -p "$work/drive/Reprise/Games" "$work/data" "$work/pkg/Reprise/Games/gravity-defied"
cp "$here/icon.png" "$work/icon.png" 2>/dev/null || cp "$here/vpod/icon.png" "$work/icon.png"
if [ -f "$root/games/reprise/2048.zip" ]; then
    (cd "$work/drive" && unzip -q "$root/games/reprise/2048.zip")
fi
cat > "$work/pkg/Reprise/Games/gravity-defied/Manifest.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>Name</key><string>Gravity Defied</string>
<key>GUID</key><string>gravity-defied</string>
<key>Version</key><string>1.0</string>
</dict></plist>
EOF
printf 'eapp' > "$work/pkg/Reprise/Games/gravity-defied/gravity.eapp"
(cd "$work/pkg" && zip -q -r "$work/testgame.zip" Reprise)
"$PY" - "$work" <<'PY'
import hashlib, json, sys
from pathlib import Path
w = Path(sys.argv[1])
data = (w / "testgame.zip").read_bytes()
items = [{"kind": "game", "id": "gravity-defied", "name": "Gravity Defied", "version": "1.0",
          "author": "Test Author", "description": "Test game", "bytes": len(data),
          "url": "file://" + str(w / "testgame.zip"), "media_url": "file://" + str(w / "testgame.zip"),
          "sha256": hashlib.sha256(data).hexdigest()}]
(w / "catalog.json").write_text(json.dumps(items))
PY
printf 'body\n' > "$work/body.bin"
cp "$here/play-launcher/build/play-launcher.rvx" "$work/play-launcher.rvx" 2>/dev/null || \
    cp "$here/vpod-play/assets/play-launcher.rvx" "$work/play-launcher.rvx" 2>/dev/null || true

export VPOD_DRIVE="$work/drive" VPOD_CATALOG="$work/catalog.json" VPOD_BODY="$work/body.bin" \
       VPOD_PLAY_RVX="$work/play-launcher.rvx" VPOD_DATA_DIR="$work/data" \
       VPOD_RUNNER="$here/tests/mock-runner.py"
chmod +x "$here/tests/mock-runner.py"

run_sim() {
    app=$1; script=$2; log=$3; out=${4:-}
    rm -f "$log"
    args=""
    if [ -n "$out" ]; then mkdir -p "$out"; args="--shots $out"; fi
    MOCK_LOG="$log" Y2_SIM_SCRIPT_OVERRIDE= "$PY" "$sdk/y2app" sim "$here/$app" --script "$script" $args >/dev/null 2>"$work/sim.err" || {
        echo "test-reborn-app: y2app sim $app failed" >&2; tail -5 "$work/sim.err" >&2; exit 1;
    }
}
fail() { echo "FAIL: $*" >&2; exit 1; }

# 1. vPod Play picker: pick a game, engine gets the launch request and reports
#    GAME_LIFE 1, Back goes to the game, GAME_LIFE 0 returns to the picker.
export VPOD_START=picker
run_sim vpod-play "wait 300; shot 1-picker; select; wait 1200; shot 2-game; back; wait 800; shot 3-picker-after-quit; end" "$work/pick.log" "${shots:+$shots/play}"
grep -qx 'request=2048' "$work/pick.log" || fail "picker did not stage request=2048"
grep -qx "key='M'" "$work/pick.log" || fail "Back in game was not forwarded to the engine"
grep -qx 'event=GAME_LIFE:0' "$work/pick.log" || fail "mock engine did not report game exit"
echo "PASS: Play picker -> game (GAME_LIFE 1) -> Back -> guest stopped -> picker"

# 2. vPod Play default boot: stages @games and locks Back (never forwarded).
unset VPOD_START
run_sim vpod-play "wait 600; shot 1-games; back; wait 500; shot 2-picker; end" "$work/games.log" "${shots:+$shots/games}"
grep -qx 'request=@games' "$work/games.log" || fail "default boot did not stage @games"
if grep -q "key='M'" "$work/games.log"; then fail "Back on the Games screen was forwarded"; fi
echo "PASS: Play boots RepriseOS on the Games screen, locked (Back returns to picker)"

# 3. Add more: install a package from the catalog into Reprise/Games.
export VPOD_START=picker
run_sim vpod-play "wait 300; wheel 2; wait 100; select; wait 400; shot 1-catalog; select; wait 1800; shot 2-installed; back; wait 400; shot 3-picker; end" "$work/cat.log" "${shots:+$shots/catalog}"
test -f "$work/drive/Reprise/Games/gravity-defied/Manifest.plist" || fail "Add more did not install the package"
echo "PASS: Add more downloads, verifies and installs into Reprise/Games"

# 4. Full vPod: boots the engine, forwards wheel/select key bytes.
unset VPOD_START
run_sim vpod "wait 800; shot 1-full; wheel 2; wait 100; select; wait 300; end" "$work/full.log" "${shots:+$shots/full}"
[ "$(grep -c "^key='e'" "$work/full.log")" = "2" ] || fail "full vPod did not forward two wheel steps"
grep -qx "key='\\\\n'" "$work/full.log" || fail "full vPod did not forward Select"
grep -qx "key='0'" "$work/full.log" || fail "full vPod did not forward Select release"
echo "PASS: full vPod boots the engine and forwards wheel/select bytes"
echo "test-reborn-app: all checks passed"
