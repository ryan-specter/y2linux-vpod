#!/bin/sh
# Our own RepriseOS catalog and packages, Linux extension payloads, Rockbox
# add-ons that follow every .rockbox* fork, and --update-all. No live network:
# file:// stand-ins for our repository and the official RepriseOS catalog.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
sum() { sha256sum "$1" | cut -c1-64; }
sz() { wc -c < "$1" | tr -d ' '; }
make_tar() { # OUT ROOTDIR
    python3 - "$1" "$2" <<'PYTAR'
import os, sys, tarfile
out, root = sys.argv[1], sys.argv[2]
os.makedirs(os.path.dirname(out), exist_ok=True)
with tarfile.open(out, "w:gz") as tar:
    for base, _, files in os.walk(root):
        for f in sorted(files):
            full = os.path.join(base, f)
            rel = os.path.relpath(full, root)
            info = tar.gettarinfo(full, rel)
            info.uid = info.gid = 0
            with open(full, "rb") as src:
                tar.addfile(info, src)
PYTAR
}
tar_tree() { # ROOT DIR
    mkdir -p "$1/$(dirname "$2")"
    printf '%s' "$3" > "$1/$2"
}
make_catalog() { # --dsp-version --dsp-body --yplugin-version --yplugin-body --evil
    dspver=$1 dspbody=$2 yver=$3 ybody=$4
    mkdir -p "$tmp/net/own/linux" "$tmp/net/own/rockbox" "$tmp/net/official/assets" "$tmp/net/official/versions"
    printf '%s' "$dspbody" > "$tmp/net/own/dsp.rvx"
    printf '%s' "$ybody" > "$tmp/net/own/yplugin.rvx"
    printf 'wifi-own' > "$tmp/net/own/wifi.rvx"
    rm -rf "$tmp/payload"
    tar_tree "$tmp/payload" usr/bin/yplugin "$ybody"
    make_tar "$tmp/net/own/linux/yplugin.tar.gz" "$tmp/payload"
    # Official catalog also has dsp, at the old version, so ours wins.
    printf 'dsp-official' > "$tmp/net/official/assets/dsp.rvx"
    cat > "$tmp/net/official/catalog-v2.json" <<JSON
{"schema_version":2,"extensions":[
 {"id":"dsp","name":"DSP","description":"Official DSP.","author":"RepriseOS contributors",
  "releases":[{"version":"0.2.0","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"assets/dsp.rvx","sha256":"$(sum "$tmp/net/official/assets/dsp.rvx")","size":$(sz "$tmp/net/official/assets/dsp.rvx")}}]},
 {"id":"old-only","name":"Old Only","description":"From official.","author":"RepriseOS contributors",
  "releases":[{"version":"0.1.0","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"assets/dsp.rvx","sha256":"$(sum "$tmp/net/official/assets/dsp.rvx")","size":$(sz "$tmp/net/official/assets/dsp.rvx")}}]}
]}
JSON
    python3 - "$tmp/net/official/catalog-v2.json" <<'PYOFFICIAL'
import json, sys
p = sys.argv[1]
with open(p) as f:
    doc = json.load(f)
with open(p, "w") as f:
    json.dump(doc, f, indent=2)
    f.write("\n")
PYOFFICIAL
    cat > "$tmp/net/own/catalog-v1.json" <<JSON
{"schema_version":2,"name":"vPod and Iridium RepriseOS extensions","extensions":[
 {"id":"dsp","name":"DSP","description":"Our DSP and limiter.","author":"Iridium",
  "releases":[{"version":"$dspver","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"dsp.rvx","sha256":"$(sum "$tmp/net/own/dsp.rvx")","size":$(sz "$tmp/net/own/dsp.rvx")}}]},
 {"id":"yplugin","name":"YouTube Music","description":"YouTube Music helper.","author":"Iridium",
  "releases":[{"version":"$yver","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"yplugin.rvx","sha256":"$(sum "$tmp/net/own/yplugin.rvx")","size":$(sz "$tmp/net/own/yplugin.rvx")},
   "linux":{"url":"linux/yplugin.tar.gz","sha256":"$(sum "$tmp/net/own/linux/yplugin.tar.gz")","size":$(sz "$tmp/net/own/linux/yplugin.tar.gz")}}]},
 {"id":"wifi","name":"Wi-Fi","description":"Join Wi-Fi from Settings.","author":"Iridium",
  "releases":[{"version":"0.1.0","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"wifi.rvx","sha256":"$(sum "$tmp/net/own/wifi.rvx")","size":$(sz "$tmp/net/own/wifi.rvx")}}]},
 {"id":"escape","name":"Escape","description":"Bad URL.","author":"Iridium",
  "releases":[{"version":"0.1.0","firmware_id":"660eb6ff","requires":[],"prerelease":false,
   "package":{"url":"../escape.rvx","sha256":"$(printf '%064d' 0)","size":1}}]}
]}
JSON
    python3 - "$tmp/net/own/catalog-v1.json" <<'PYPRETTY'
import json, sys
p = sys.argv[1]
with open(p) as f:
    doc = json.load(f)
with open(p, "w") as f:
    json.dump(doc, f, indent=2)
    f.write("\n")
PYPRETTY
    printf 'extra-rock' > "$tmp/net/own/rockbox/extra.rock"
    printf 'myaddon\tMy Add-on\t1.0.0\t%s\t%s\textra.rock\n' \
        "$(sum "$tmp/net/own/rockbox/extra.rock")" "$(sz "$tmp/net/own/rockbox/extra.rock")" \
        > "$tmp/net/own/rockbox/catalog-v1.tsv"
    printf '../evil\tEvil\t1.0.0\t%s\t%s\tevil.rock\n' \
        "$(sum "$tmp/net/own/rockbox/extra.rock")" "$(sz "$tmp/net/own/rockbox/extra.rock")" \
        >> "$tmp/net/own/rockbox/catalog-v1.tsv"
}

mkdir -p "$tmp/bin" "$tmp/net/own/linux" "$tmp/net/own/rockbox" "$tmp/net/official/assets" \
    "$tmp/games" "$tmp/seed" "$tmp/stage" "$tmp/cache" "$tmp/vol/Reprise/Extensions" \
    "$tmp/vol/Reprise/Games" "$tmp/vol/Reprise/Apps" "$tmp/rootfs/usr/bin" \
    "$tmp/vol/.rockbox/rocks/apps" "$tmp/vol/.rockbox-fork/rocks/apps" \
    "$tmp/disk/.rockbox/rocks/apps" "$tmp/disk/.rockbox-rockpod/rocks/apps" \
    "$tmp/seed-own/linux" "$tmp/seed-own/rockbox" "$tmp/body" "$tmp/data"
printf '%s\n' '{"schema":1,"entries":[]}' > "$tmp/games/homebrew.json"
# A new RockPod profile without a config gets its bundled theme selected;
# an existing config is left alone.
mkdir -p "$tmp/vol/.rockbox-rockpod/themes" "$tmp/disk/.rockbox-rockpod/themes"
printf 'theme-settings\n' > "$tmp/vol/.rockbox-rockpod/themes/Themify_2.cfg"
printf 'theme-settings\n' > "$tmp/disk/.rockbox-rockpod/themes/Themify_2.cfg"
printf 'existing\n' > "$tmp/disk/.rockbox-rockpod/config.cfg"
cat > "$tmp/bin/iridium-vpod" <<STUB
#!/bin/sh
case "\$1" in
mount) rmdir "\$2" 2>/dev/null || :; ln -s "$tmp/vol" "\$2" ;;
umount) rm -f "\$2"; mkdir -p "\$2" ;;
esac
STUB
cat > "$tmp/bin/pidof" <<STUB
#!/bin/sh
exit 1
STUB
cat > "$tmp/bin/iridium-fetch" <<STUB
#!/bin/sh
out=\$1; size=\$2; name=\$3; shift 3
for url in "\$@"; do
    src=
    case "\$url" in
        file://*) src=\${url#file://} ;;
    esac
    if [ -n "\$src" ] && [ -f "\$src" ]; then
        rm -f "\$out"; cp "\$src" "\$out" || exit 1
        total=\$(wc -c < "\$out" | tr -d ' ')
        printf '@download 0 %s %s\n' "\$total" "\$name"
        printf '@download %s %s %s\n' "\$total" "\$total" "\$name"
        exit 0
    fi
done
rm -f "\$out"; exit 1
STUB
chmod 755 "$tmp/bin"/*
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/bin/reprise-assemble" "$poc/reprise-assemble.c"

make_catalog 0.3.0 'dsp-own-030' 0.1.0 'yplugin-010'
printf 'old-rootfs' > "$tmp/rootfs/usr/bin/yplugin"

run() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_FETCH="$tmp/bin/iridium-fetch" \
    IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" IRIDIUM_GAMES="$tmp/games" \
    IRIDIUM_REPRISE_SEED="$tmp/seed" IRIDIUM_HOMEBREW_CATALOG="file://$tmp/games/homebrew.json" \
    IRIDIUM_REPRISE_BODY="$tmp/body-missing" IRIDIUM_STAGED="$tmp/stage" \
    IRIDIUM_INSTALL_CACHE="$tmp/cache" IRIDIUM_INSTALL_STATE="$tmp/cache/installed-state.tsv" \
    IRIDIUM_EXTENSION_CATALOG="file://$tmp/net/official" \
    IRIDIUM_OWN_PACKAGES="file://$tmp/net/own" IRIDIUM_OWN_CATALOG="file://$tmp/net/own/catalog-v1.json" \
    IRIDIUM_OWN_SHIPPED="$tmp/seed-own" IRIDIUM_OWN_CACHE="$tmp/cache/own-catalog.json" \
    IRIDIUM_ROCKBOX_CATALOG="file://$tmp/net/own/rockbox/catalog-v1.tsv" \
    IRIDIUM_ROCKBOX_CACHE="$tmp/cache/rockbox-catalog.tsv" \
    IRIDIUM_DATA="$tmp/data" IRIDIUM_ROOT="$tmp/rootfs" IRIDIUM_RB_DISK="$tmp/disk" \
    IRIDIUM_LINUX_DIR="$tmp/data/extensions" \
    IRIDIUM_ROCKBOX_ADDONS="$poc/iridium-rockbox-addons" \
        sh "$poc/iridium-install" "$@"
}

# Our catalog is merged over the official one; our dsp wins and the bad URL is left out.
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extensions"; }
grep -q "^extension	dsp	DSP	0.3.0	" "$tmp/out" || { cat "$tmp/out"; fail "own dsp did not win"; }
grep -q "^extension	dsp	DSP	0.2.0	" "$tmp/out" && fail "official dsp was listed twice"
grep -q "^extension	old-only	Old Only	0.1.0	" "$tmp/out" || { cat "$tmp/out"; fail "official extension missing"; }
grep -q "escape" "$tmp/out" && fail "unsafe own URL was accepted"
run --info extension dsp | grep -qx "author	Iridium" || fail "own info author"
run --info extension dsp | grep -qx "description	Our DSP and limiter." || fail "own info description"
run --info extension old-only | grep -qx "author	RepriseOS contributors" || fail "official info author"
echo "PASS: own catalog merged over official, own packages win"
run --stage extension dsp > "$tmp/out" || { cat "$tmp/out"; fail "stage own dsp"; }
run --stage extension yplugin > "$tmp/out" || { cat "$tmp/out"; fail "stage own yplugin"; }
[ -f "$tmp/stage/extension/yplugin.linux" ] || fail "Linux payload was not staged beside the extension"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "apply own packages"; }
cmp -s "$tmp/vol/Reprise/Extensions/dsp.rvx" "$tmp/net/own/dsp.rvx" || fail "own dsp package was not the one installed"
cmp -s "$tmp/rootfs/usr/bin/yplugin" "$tmp/net/own/yplugin.rvx" || fail "Linux payload was not applied"
cmp -s "$tmp/vol/.rockbox-rockpod/config.cfg" "$tmp/vol/.rockbox-rockpod/themes/Themify_2.cfg" ||
    fail "RockPod bundled theme was not selected as config"
[ "$(cat "$tmp/disk/.rockbox-rockpod/config.cfg")" = existing ] ||
    fail "existing RockPod config was overwritten"
echo "PASS: own extension and its Linux payload stage and apply"

# A rootfs update writes fresh files; --restore-linux puts the payload back.
printf 'fresh-rootfs' > "$tmp/rootfs/usr/bin/yplugin"
run --restore-linux > "$tmp/out" || { cat "$tmp/out"; fail "restore linux"; }
cmp -s "$tmp/rootfs/usr/bin/yplugin" "$tmp/net/own/yplugin.rvx" || fail "restore-linux did not restore the extension file"
# The file we replaced on first install is kept for removal.
[ -f "$tmp/data/extensions/yplugin/backup/usr/bin/yplugin" ] || fail "previous rootfs file was not backed up"
run --remove extension yplugin > /dev/null
run --apply > /dev/null || fail "remove linux extension"
[ "$(cat "$tmp/rootfs/usr/bin/yplugin")" = 'old-rootfs' ] || fail "removal did not restore the old rootfs file"
[ ! -d "$tmp/data/extensions/yplugin" ] || fail "removal left the Linux payload behind"
echo "PASS: Linux payload restores after a rootfs update and removal restores the old file"

# Put yplugin back at 0.1.0, then offer 0.4.0 / 0.2.0 updates.
run --stage extension yplugin > /dev/null
run --apply > /dev/null || fail "reinstall yplugin"
make_catalog 0.4.0 'dsp-own-040' 0.2.0 'yplugin-020'
touch -t 200001010000 "$tmp/cache/own-catalog.json" "$tmp/cache/rockbox-catalog.tsv"
run --update-all > "$tmp/out" || { cat "$tmp/out"; fail "update-all failed"; }
grep -q 'Updates are ready' "$tmp/out" || { cat "$tmp/out"; fail "update-all did not report updates"; }
[ -f "$tmp/stage/extension/dsp.meta" ] && [ -f "$tmp/stage/extension/yplugin.meta" ] || fail "installed extensions were not staged"
[ -f "$tmp/stage/rockbox/myaddon.meta" ] || fail "Rockbox add-on was not staged"
[ -f "$tmp/stage/extension/wifi.meta" ] && fail "an extension that was not installed was staged"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "apply update-all"; }
cmp -s "$tmp/vol/Reprise/Extensions/dsp.rvx" "$tmp/net/own/dsp.rvx" || fail "dsp update was not applied"
cmp -s "$tmp/rootfs/usr/bin/yplugin" "$tmp/net/own/yplugin.rvx" || fail "Linux payload update was not applied"
[ "$(cat "$tmp/rootfs/usr/bin/yplugin")" = 'yplugin-020' ] || fail "Linux payload update content is wrong"
echo "PASS: update-all stages and applies installed extensions, Linux payloads and Rockbox add-ons"

# Rockbox add-ons go into every .rockbox* profile on the vPod drive and the
# internal disk copy, with their catalog file name.
for rb in "$tmp/vol/.rockbox" "$tmp/vol/.rockbox-fork" "$tmp/disk/.rockbox" "$tmp/disk/.rockbox-rockpod"; do
    [ -f "$rb/rocks/apps/extra.rock" ] || fail "Rockbox add-on missing from $rb"
    cmp -s "$rb/rocks/apps/extra.rock" "$tmp/net/own/rockbox/extra.rock" || fail "wrong add-on in $rb"
done
[ ! -f "$tmp/vol/rocks/apps/extra.rock" ] || fail "add-on was placed outside a Rockbox profile"
run --list rockbox > "$tmp/out" || fail "list rockbox"
grep -q '^rockbox	myaddon	My Add-on	1.0.0	' "$tmp/out" || { cat "$tmp/out"; fail "Rockbox list"; }
grep -q 'evil' "$tmp/out" && fail "unsafe Rockbox catalog id was accepted"
if run --stage rockbox '../evil' > "$tmp/out" 2>&1; then fail "traversal Rockbox id was staged"; fi
grep -q 'Bad id' "$tmp/out" || { cat "$tmp/out"; fail "traversal id did not fail safely"; }
echo "PASS: Rockbox add-ons reach every fork"

# Reject a Linux payload that tries to escape the rootfs.
mkdir -p "$tmp/evilroot"
printf 'pwn' > "$tmp/evilroot/evil"
python3 - "$tmp/net/own/linux/yplugin.tar.gz" "$tmp/evilroot/evil" <<'PYEVIL'
import gzip, io, sys, tarfile
out, src = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
with tarfile.open(out, "w:gz") as tar:
    info = tarfile.TarInfo("../escaped")
    info.size = len(data)
    tar.addfile(info, io.BytesIO(data))
PYEVIL
make_own=$(sum "$tmp/net/own/linux/yplugin.tar.gz")
python3 - "$tmp/net/own/catalog-v1.json" "$tmp/net/own/yplugin.rvx" "$make_own" \
    "$(sz "$tmp/net/own/linux/yplugin.tar.gz")" <<'PYCAT'
import json, sys
path, rvx, lsha, lsize = sys.argv[1:]
c = json.load(open(path))
for e in c["extensions"]:
    if e["id"] == "yplugin":
        r = e["releases"][0]
        r["linux"] = {"url": "linux/yplugin.tar.gz", "sha256": lsha, "size": int(lsize)}
with open(path, "w") as f:
    json.dump(c, f, indent=2)
    f.write("\n")
PYCAT
touch -t 200001010000 "$tmp/cache/own-catalog.json"
rm -rf "$tmp/stage/extension"
run --stage extension yplugin > "$tmp/out" || { cat "$tmp/out"; fail "stage unsafe Linux payload"; }
if run --apply > "$tmp/out" 2>&1; then fail "unsafe Linux payload was applied"; fi
grep -q 'not safe to unpack' "$tmp/out" || { cat "$tmp/out"; fail "unsafe payload gave no safe error"; }
[ ! -e "$tmp/escaped" ] && [ ! -e "$tmp/rootfs/../escaped" ] || fail "unsafe payload escaped the rootfs"
echo "PASS: path traversal rejected"

# Offline: the same catalog and packages packed into the image are enough.
make_catalog 0.5.0 'dsp-shipped' 0.3.0 'yplugin-shipped'
rm -rf "$tmp/seed-own"; mkdir -p "$tmp/seed-own/linux" "$tmp/seed-own/rockbox"
cp "$tmp/net/own/catalog-v1.json" "$tmp/seed-own/catalog-v1.json"
cp "$tmp/net/own/dsp.rvx" "$tmp/seed-own/dsp.rvx"
cp "$tmp/net/own/yplugin.rvx" "$tmp/seed-own/yplugin.rvx"
cp "$tmp/net/own/linux/yplugin.tar.gz" "$tmp/seed-own/linux/yplugin.tar.gz"
cp "$tmp/net/own/rockbox/catalog-v1.tsv" "$tmp/net/own/rockbox/extra.rock" "$tmp/seed-own/rockbox/"
rm -rf "$tmp/cache-off"; mkdir -p "$tmp/cache-off" "$tmp/stage-off"
run_off() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_FETCH="$tmp/bin/iridium-fetch" \
    IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" IRIDIUM_GAMES="$tmp/games" \
    IRIDIUM_REPRISE_SEED="$tmp/seed" IRIDIUM_HOMEBREW_CATALOG="file://$tmp/games/homebrew.json" \
    IRIDIUM_REPRISE_BODY="$tmp/body-missing" IRIDIUM_STAGED="$tmp/stage-off" \
    IRIDIUM_INSTALL_CACHE="$tmp/cache-off" IRIDIUM_INSTALL_STATE="$tmp/cache-off/installed-state.tsv" \
    IRIDIUM_EXTENSION_CATALOG="file://$tmp/none/official-catalog" \
    IRIDIUM_OWN_PACKAGES="file://$tmp/none/own" IRIDIUM_OWN_CATALOG="file://$tmp/none/own/catalog-v1.json" \
    IRIDIUM_OWN_SHIPPED="$tmp/seed-own" IRIDIUM_OWN_CACHE="$tmp/cache-off/own-catalog.json" \
    IRIDIUM_ROCKBOX_CATALOG="file://$tmp/none/rockbox.tsv" \
    IRIDIUM_ROCKBOX_CACHE="$tmp/cache-off/rockbox-catalog.tsv" \
    IRIDIUM_DATA="$tmp/data-off" IRIDIUM_ROOT="$tmp/rootfs-off" IRIDIUM_RB_DISK="$tmp/disk-off" \
    IRIDIUM_LINUX_DIR="$tmp/data-off/extensions" \
        sh "$poc/iridium-install" "$@"
}
run_off --list extension > "$tmp/out" || { cat "$tmp/out"; fail "offline list"; }
grep -q '^extension	dsp	DSP	0.5.0	' "$tmp/out" || { cat "$tmp/out"; fail "offline shipped catalog missing"; }
run_off --stage extension yplugin > "$tmp/out" || { cat "$tmp/out"; fail "offline stage shipped extension"; }
[ -f "$tmp/stage-off/extension/yplugin.meta" ] && [ -f "$tmp/stage-off/extension/yplugin.linux" ] || fail "offline Linux payload missing"
run_off --apply > "$tmp/out" || { cat "$tmp/out"; fail "offline apply"; }
[ "$(cat "$tmp/rootfs-off/usr/bin/yplugin")" = 'yplugin-shipped' ] || fail "offline Linux payload not applied"
echo "PASS: offline image copy supplies catalog, packages and Linux payload"
echo "test-own-extensions: ok"
