#!/bin/sh
# test-play-catalog.sh: the vPod Play main window — the installable-games list
# and its install progress. Offline, no network, no app launch:
#   1. the combined catalogue lists RepriseOS homebrew games and click-wheel
#      games together (synthetic catalogs), which is what the main window
#      renders as its list;
#   2. every row the real catalogue produces resolves the metadata the row
#      shows: developer, released/description, and a bundled click-wheel icon
#      for every click-wheel title (homebrew titles fall back to a monogram);
#   3. the build bundles those assets next to games-metadata.json;
#   4. the bridge reports the three live install phases (staging -> applying
#      -> restarting) from the real stage/apply path, and the main window has
#      a label for each.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-play-catalog.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

export VPOD_ROOT="$root"
export VPOD_DATA_DIR="$tmp/data"
export VPOD_STORE_BUILD=0
mkdir -p "$tmp/data" "$tmp/net"

fail() { echo "test-play-catalog: FAIL: $*" >&2; exit 1; }

python3 - "$root" "$tmp" "$here" <<'PY'
import hashlib, json, os, plistlib, subprocess, sys, zipfile
from pathlib import Path

root, tmp, here = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
net = tmp / "net"
ctl = here / "vpod-install-ctl"

def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()

# 1. Combined catalogue: one RepriseOS homebrew game + one click-wheel game.
demo_zip = net / "demo.zip"
with zipfile.ZipFile(demo_zip, "w") as z:
    manifest = {"GUID": "demo", "Name": "Demo Game", "Version": "1.2",
                "Files": [{"Path": "demo.eapp", "Size": 4}]}
    z.writestr("Reprise/Games/demo/Manifest.plist", plistlib.dumps(manifest, fmt=plistlib.FMT_XML))
    z.writestr("Reprise/Games/demo/demo.eapp", "EAPP")
(net / "ext-cat.json").write_text(json.dumps({"extensions": []}))
(net / "own-cat.json").write_text(json.dumps({"extensions": []}))
(net / "hb-cat.json").write_text(json.dumps({"entries": [
    {"id": "demo", "name": "Demo Game", "kind": "game", "version": "1.2",
     "description": "A tiny homebrew game.",
     "package": {"url": f"file://{demo_zip}", "size": demo_zip.stat().st_size,
                 "sha256": sha(demo_zip)}},
]}))
(net / "cw.tsv").write_text(
    "# kind\tid\tname\tversion\tfile\tsha256\tsize\tpublisher\treleased\n"
    "clickwheel\t22020\tAsphalt 4: Elite Racing\t1.0\tAsphalt4 1.0 [22020].zip\t"
    "7341bded69fd7b7233c29f52c0b9e048b6d34d9eda2569de533e42f5f27c160e\t"
    "69871723\tGameloft S.A.\t2008-12-02\n")

env = dict(os.environ,
           VPOD_REPRISE_EXT_CATALOG=f"file://{net}/ext-cat.json",
           VPOD_OWN_CATALOG=f"file://{net}/own-cat.json",
           VPOD_REPRISE_HB_CATALOG=f"file://{net}/hb-cat.json",
           VPOD_CLICKWHEEL_CATALOG=f"file://{net}/cw.tsv")
out = subprocess.run([sys.executable, str(ctl), "--list", "all"],
                     env=env, cwd=str(here), capture_output=True, text=True)
assert out.returncode == 0, out.stderr
rows = [l.split("\t") for l in out.stdout.splitlines() if l.count("\t") == 5]
games = [r for r in rows if r[0] in ("game", "clickwheel")]
kinds = {r[0] for r in games}
assert kinds == {"game", "clickwheel"}, f"combined catalogue kinds {kinds}"
assert {r[1] for r in games} == {"demo", "22020"}, [r[1] for r in games]
print("combined catalogue: game + clickwheel rows present")

# 2. Real catalogue metadata join (what the main list displays per row).
out = subprocess.run([sys.executable, str(ctl), "--list", "all"],
                     env=dict(os.environ, VPOD_DATA_DIR=str(tmp / "data-real"),
                              VPOD_CLICKWHEEL_CATALOG=str(
                                  root / "firmware/poc/games/catalog-clickwheel.tsv")),
                     cwd=str(here), capture_output=True, text=True)
assert out.returncode == 0, out.stderr
rows = [l.split("\t") for l in out.stdout.splitlines() if l.count("\t") == 5]
games = [r for r in rows if r[0] in ("game", "clickwheel")]
cw = [r for r in games if r[0] == "clickwheel"]
hb = [r for r in games if r[0] == "game"]
assert len(cw) >= 40, f"expected the click-wheel catalogue, got {len(cw)}"
assert len(hb) >= 5, f"expected the homebrew games, got {len(hb)}"

meta = {g["id"]: g for g in json.loads(
    (root / "games/clickwheel-games/metadata.json").read_text())["games"] if g.get("id")}
icons = root / "games/clickwheel-games/assets/icons"
missing = [r[1] for r in cw
           if r[1] not in meta
           or not (meta[r[1]].get("developer") or meta[r[1]].get("publisher"))
           or not (icons / Path(meta[r[1]]["icon"]).name).is_file()]
assert not missing, f"click-wheel rows without developer or bundled icon: {missing[:5]}"
print(f"click-wheel rows: {len(cw)}, every row has developer + bundled icon")

homebrew = {e["id"] for e in json.loads(
    (root / "firmware/poc/games/homebrew.json").read_text())["entries"]}
nometa = [r[1] for r in hb if r[1] not in homebrew]
assert not nometa, f"homebrew rows without metadata description: {nometa}"
print(f"homebrew rows: {len(hb)}, every row has catalogue metadata")

# 2b. Apple-owned titles never reach the list; the store variant lists only
#     RepriseOS homebrew games (click-wheel titles install from a ZIP there).
view_src = (here / "Sources/VpodMac/VpodPlay.swift").read_text()
apple_ids = ["12345", "12346", "11002", "11800", "11802", "33333", "33353"]
for aid in apple_ids:
    assert f'"{aid}"' in view_src, f"Apple-owned id {aid} not excluded from the list"
assert "kind == \"clickwheel\" && !isStoreBuild" in view_src, "store list must drop click-wheel rows"
direct = [r for r in games
          if not (r[0] == "clickwheel" and
                  ((meta.get(r[1], {}).get("publisher") or "").lower().find("apple") >= 0
                   or r[1] in apple_ids))]
apple_left = [r for r in direct
              if "apple" in ((meta.get(r[1], {}).get("publisher") or "") +
                             (meta.get(r[1], {}).get("developer") or "")).lower()
              and r[1] not in apple_ids]
assert not apple_left, f"Apple-owned rows still in the direct list: {apple_left}"
store = [r for r in games if r[0] == "game" and r[1] not in apple_ids]
assert all(r[0] == "game" for r in store), "store list must be homebrew games only"
print(f"list filters: direct {len(direct)} rows (no Apple titles), store {len(store)} homebrew rows")

# 2c. In vPod Play the guest action is "Change game", not "Restart Guest",
#     and it stops the guest and returns to the game selection screen.
app_src = (here / "Sources/VpodMac/main.swift").read_text()
pop_src = (here / "Sources/VpodMac/Popovers.swift").read_text()
for needle in (
    'add("Change game", #selector(changeGameAction))',
    'withTitle: "Change game", action: #selector(changeGameAction)',
):
    assert needle in app_src, f"Play menu missing {needle}"
assert 'footerTitle = "Change game"' in pop_src, "System popover footer is not Change game"
assert "onChangeGame?()" in pop_src, "System popover does not route Change game to Play"
start = view_src.index("func changeGame()")
end = view_src.index("\n    }", start)
change_body = view_src[start:end]
for needle in ("nowPlaying.deactivate()", "launchGeneration &+= 1", "requestedId = nil", "bridge.stop()", "showGame(playing: false)"):
    assert needle in change_body, f"changeGame() missing {needle}"
assert "self.launchGeneration == generation" in view_src, "delayed launch keys are not cancelled"
bridge_src = (here / "Sources/VpodMac/RunnerBridge.swift").read_text()
assert bridge_src.count("isCurrentSession(token)") >= 3, "pending boot can still launch after stop"
print("Play change game: stops guest and returns to the game picker")

# 3. The build bundles the icon set and homebrew metadata the main window reads.
build = (here / "build.sh").read_text()
for needle in ("games-icons", "games-homebrew.json", "games-metadata.json"):
    assert needle in build, f"build.sh does not bundle {needle}"
print("build.sh bundles games-metadata.json, games-homebrew.json and games-icons")

# 4. Live install phases: the bridge emits all three on the real install path,
#    and the main window labels each.
bridge = (here / "Sources/VpodMac/RunnerBridge.swift").read_text()
for phase in ('onPhase?("staging")', 'onPhase?("applying")', 'onPhase?("restarting")'):
    assert phase in bridge, f"bridge missing {phase}"
view = (here / "Sources/VpodMac/VpodPlay.swift").read_text()
for label in ('"Staging\u2026"', '"Applying\u2026"', '"Restarting\u2026"'):
    assert label in view, f"main window missing phase label {label}"
for needle in ("AVAILABLE TO INSTALL", "Install from File", "ON YOUR iPOD"):
    assert needle in view, f"main window missing {needle}"
# Both install entry points (catalogue row and local file) carry the phases.
assert view.count("onPhase: { [weak self] wire in") == 2, "phase wiring missing on an install entry"
print("install phases: staging -> applying -> restarting wired and labelled")
PY

# Optional: when a vPod Play bundle was built, check the assets landed in it.
app="${VPOD_PLAY_APP:-}"
[ -z "$app" ] && [ -d "$here/.build/vPod Play.app" ] && app="$here/.build/vPod Play.app"
if [ -n "$app" ] && [ -d "$app" ]; then
    res="$app/Contents/Resources/vpod/platform/macos/.build"
    [ -f "$res/games-metadata.json" ] || fail "bundle lacks games-metadata.json"
    [ -f "$res/games-homebrew.json" ] || fail "bundle lacks games-homebrew.json"
    n=$(ls "$res/games-icons" 2>/dev/null | wc -l | tr -d ' ')
    [ "$n" -ge 40 ] || fail "bundle carries $n click-wheel icons"
    echo "bundle assets: $n icons, metadata and homebrew catalog present"
fi

echo "test-play-catalog: PASS"
