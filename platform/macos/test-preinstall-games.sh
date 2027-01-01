#!/bin/sh
# test-preinstall-games.sh: the preinstalled RepriseOS homebrew games
# (docs/BUNDLING.md). Every build stages the set (2048 and the rest) and the
# drive helper installs it the first time a guest disk is prepared. A store
# build installs Freedoom in place of Doom and removes Apple-owned titles.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-preinstall-mac.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

tool="$root/tools/games-preinstall"
[ -x "$tool" ] || { echo "fail: tools/games-preinstall is missing"; exit 1; }
ok() { echo "ok   $1"; }
fail() { echo "fail: $1"; exit 1; }

export VPOD_ROOT="$root"
export VPOD_DATA_DIR="$tmp/data"
export VPOD_DRIVE_MODE=folder

# --- direct: the published set is installed on RepriseOS's first prepare -----
"$tool" --variant direct --out "$tmp/games-direct" >/dev/null
VPOD_PREINSTALL_GAMES="$tmp/games-direct" python3 "$here/vpod-drive-ctl" \
    prepare-guest reprise "$tmp/drive-direct" >/dev/null
for g in 2048 bounce gravity-defied invadrox spacerocks; do
    [ -f "$tmp/drive-direct/Reprise/Games/$g/Manifest.plist" ] ||
        fail "direct drive is missing the preinstalled game $g"
done
[ -f "$tmp/drive-direct/Reprise/Games/reprise-doom/Manifest.plist" ] ||
    fail "direct drive is missing the Doom package"
grep -q '<string>Doom</string>' "$tmp/drive-direct/Reprise/Games/reprise-doom/Manifest.plist" ||
    fail "direct drive renamed Doom"
[ -f "$tmp/drive-direct/Reprise/Apps/dice/Manifest.plist" ] ||
    fail "direct drive is missing the Dice app"
ok "direct build installs 2048 and the full homebrew set on the guest drive"

# --- idempotent: a second prepare neither re-installs nor duplicates ---------
VPOD_PREINSTALL_GAMES="$tmp/games-direct" python3 "$here/vpod-drive-ctl" \
    prepare-guest reprise "$tmp/drive-direct" >/dev/null
count=$(ls "$tmp/drive-direct/Reprise/Games" | wc -l | tr -d ' ')
[ "$count" = 6 ] || fail "second prepare changed the installed set ($count folders)"
ok "second prepare leaves the installed games alone"

# --- store: Freedoom in place of Doom, Apple-owned titles purged -------------
"$tool" --variant store --out "$tmp/games-store" >/dev/null
mkdir -p "$tmp/drive-store/Reprise/Games/Vortex"
cat > "$tmp/drive-store/Reprise/Games/Vortex/Manifest.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Name</key><string>Vortex</string>
<key>GUID</key><string>12345</string></dict></plist>
PLIST
VPOD_STORE_BUILD=1 VPOD_PREINSTALL_GAMES="$tmp/games-store" python3 "$here/vpod-drive-ctl" \
    prepare-guest osos "$tmp/drive-store" >/dev/null
grep -q '<string>Freedoom</string>' "$tmp/drive-store/Reprise/Games/reprise-doom/Manifest.plist" ||
    fail "store drive did not present Doom as Freedoom"
[ -f "$tmp/drive-store/Reprise/Games/2048/Manifest.plist" ] ||
    fail "store drive is missing 2048"
[ ! -e "$tmp/drive-store/Reprise/Games/Vortex" ] ||
    fail "store drive kept an Apple-owned title"
ok "store build installs Freedoom with the set and purges Apple-owned titles"

# --- an older Doom manifest on a store drive is renamed in place -------------
mkdir -p "$tmp/drive-old/Reprise/Games/reprise-doom"
cat > "$tmp/drive-old/Reprise/Games/reprise-doom/Manifest.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Name</key><string>Doom</string>
<key>GUID</key><string>reprise-doom</string></dict></plist>
PLIST
VPOD_STORE_BUILD=1 VPOD_PREINSTALL_GAMES="$tmp/games-store" python3 "$here/vpod-drive-ctl" \
    prepare-guest osos "$tmp/drive-old" >/dev/null
grep -q '<string>Freedoom</string>' "$tmp/drive-old/Reprise/Games/reprise-doom/Manifest.plist" ||
    fail "an existing Doom manifest on a store drive was not renamed"
ok "store build renames an older Doom manifest to Freedoom"

echo "test-preinstall-games: PASS"
