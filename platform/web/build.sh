#!/bin/sh
# Build the vPod browser target: copies the static iPod Classic shell to
# build/ and compiles the Classic runner to WebAssembly with Emscripten.
#
#   sh platform/web/build.sh            (uses Docker emscripten/emsdk:latest)
#   EMCC=emcc sh platform/web/build.sh  (uses a local Emscripten SDK)
#
# Environment:
#   VPOD_WEB_OUT       output directory (default: platform/web/build)
#   EMCC_IMAGE         Docker image (default: emscripten/emsdk:latest)
#   VPOD_STORE_BUILD=1 App Store / Play Store flavour: no proprietary Apple
#                      firmware, extensions, games or catalogs are bundled and
#                      online updates are disabled; firmware and game ZIPs are
#                      imported by hand.
#
# The runner is built for the host interpreter path: there is no ARM64/x86-64
# host JIT inside wasm32, so Performance and Accurate modes both use the
# interpreter; the shell shows that limit honestly.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
runner="$root/firmware/runner"
out="${VPOD_WEB_OUT:-$here/build}"
store="${VPOD_STORE_BUILD:-0}"
version="${VPOD_VERSION:-0.10.0}"
mkdir -p "$out/games" "$out/assets/firmware" "$out/assets/extensions" "$out/assets/games"

# Source list matches platform/macos/build.sh (Classic runner, host build).
sources="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c"

common_flags='-O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -D"__builtin___clear_cache(a,b)=((void)0)" -I.'
# 512 MB initial memory holds guest DRAM/IRAM plus the runner's own image and
# stack in one wasm32 linear memory; no growth so guest pointers stay fixed.
# workerfs.js gives the runner lazy File-backed reads (WORKERFS); ENV lets the
# shell set the environment the runner reads before main().
link_flags='-sINITIAL_MEMORY=805306368 -sALLOW_MEMORY_GROWTH=0 -sMODULARIZE=1 -sEXPORT_NAME=createVpodRunner -sENVIRONMENT=worker -sINVOKE_RUN=0 -sFORCE_FILESYSTEM=1 -lworkerfs.js -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_putenv,_getenv -sEXPORTED_RUNTIME_METHODS=FS,WORKERFS,callMain,FS_createDataFile,ccall,cwrap,UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU32,ENV'

if [ "${VPOD_WEB_SKIP_RUNNER:-0}" != "1" ]; then
    echo "vpod-web: compiling Classic runner to WebAssembly"
    if [ -n "${EMCC:-}" ]; then
        (cd "$runner" && $EMCC $common_flags $sources $link_flags -o "$out/vpod-runner.js")
    else
        docker run --rm -v "$root":/src -w /src/firmware/runner "${EMCC_IMAGE:-emscripten/emsdk:latest}" \
            sh -c "emcc $common_flags $sources $link_flags -o /src/${out#"$root"/}/vpod-runner.js"
    fi

    # Emscripten's stat shim reads stat fields WORKERFS nodes do not carry (the
    # ino of a File handle). Fill them so the vdisk scan survives a stat.
    python3 - "$out/vpod-runner.js" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
fixes = {
    "BigInt(stat.ino)": "BigInt(stat.ino || 0)",
    "BigInt(stat.size)": "BigInt(stat.size || 0)",
}
for old, new in fixes.items():
    s = s.replace(old, new)
open(p, "w", encoding="utf-8").write(s)
print("vpod-web: stat shim hardened for WORKERFS nodes")
PY
fi

for asset in index.html styles.css app.js worker.js web-core.js config.js audio-worklet.js; do
    cp "$here/$asset" "$out/$asset"
done

# Rockbox 6G bodies live inside the pinned release zips as .rockbox/rockbox.ipod.
extract_rockbox_body() {  # zip -> dest file
    [ -f "$1" ] || return 1
    tmpd=$(mktemp -d "${TMPDIR:-/tmp}/vpod-rb-extract.XXXXXX")
    if unzip -qq -o "$1" '.rockbox/rockbox.ipod' -d "$tmpd" 2>/dev/null &&
        [ -f "$tmpd/.rockbox/rockbox.ipod" ]; then
        cp "$tmpd/.rockbox/rockbox.ipod" "$2"
        rm -rf "$tmpd"
        return 0
    fi
    rm -rf "$tmpd"
    return 1
}
mkdir -p "$out/assets/firmware"
extract_rockbox_body "$root/firmware/.cache/ci-inputs/rockbox-ipod6g-4.0.zip" "$out/assets/firmware/rockbox.bin" || true
extract_rockbox_body "$root/firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip" "$out/assets/firmware/podbox.bin" || true
extract_rockbox_body "$root/firmware/.cache/ci-inputs/rockpod-rockbox-ipod6g.zip" "$out/assets/firmware/rockpod.bin" || true

if [ "$store" = "1" ]; then
    cat > "$out/config.js" <<EOF
window.VPOD_WEB_CONFIG = { storeBuild: true, version: "$version" };
EOF
    echo "vpod-web: store flavour — no proprietary firmware, extensions, games or online catalog bundled"
    for f in "$out/assets/firmware/reprise.bin" "$out/assets/firmware/osos.bin" \
             "$out/assets/extensions/play-launcher.rvx"; do
        rm -f "$f"
    done
    rm -f "$out/assets/extensions/"*.rvx "$out/assets/games/"* "$out/games/"*.zip
    python3 - "$out" <<'PY'
import json, os, sys
out = sys.argv[1]
firmware = {}
for name in ("rockbox.bin", "podbox.bin", "rockpod.bin"):
    if os.path.isfile(os.path.join(out, "assets", "firmware", name)):
        firmware[name] = "assets/firmware/" + name
json.dump({"games": [], "packages": [], "metadata": {}}, open(os.path.join(out, "games", "catalog.json"), "w"))
json.dump({"store": True, "firmware": firmware, "extensions": [], "playLauncher": ""},
          open(os.path.join(out, "assets", "manifest.json"), "w"))
PY
else
    cat > "$out/config.js" <<EOF
window.VPOD_WEB_CONFIG = { storeBuild: false, version: "$version" };
EOF

    # Sideload/direct builds carry the canonical firmware and extensions.
    mkdir -p "$out/assets/firmware" "$out/assets/extensions"
    for f in reprise.bin osos.bin; do
        src="$root/firmware/guest/classic-2.0.5/$f"
        [ -f "$src" ] && cp "$src" "$out/assets/firmware/$f"
    done
    if [ -d "$root/firmware/guest/classic-2.0.5/extensions" ]; then
        for rvx in "$root/firmware/guest/classic-2.0.5/extensions/"*.rvx; do
            [ -f "$rvx" ] || continue
            id=$(basename "$rvx" .rvx)
            if [ -f "$here/excluded-extensions.txt" ] && grep -qx "$id" "$here/excluded-extensions.txt"; then
                continue
            fi
            cp "$rvx" "$out/assets/extensions/$id.rvx"
        done
    fi
    play_rvx="$root/repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx"
    [ -f "$play_rvx" ] && cp "$play_rvx" "$out/assets/extensions/play-launcher.rvx"

    # Built-in game catalogue and rich metadata. Click-wheel icons/manifests
    # extracted into games/clickwheel-games/ (metadata.json or icons/) are
    # copied beside the catalogue when present.
    python3 - "$root" "$out" <<'PY'
import json, os, shutil, sys, urllib.parse
root, out = sys.argv[1], sys.argv[2]
games, packages = [], []
metadata = {}

def read_tsv(path):
    if not os.path.exists(path):
        return []
    rows = []
    for line in open(path, encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        rows.append(line.rstrip("\n").split("\t"))
    return rows

# v2 catalog (kind id name version file sha256 size publisher released)
cw_path = os.path.join(root, "firmware", "poc", "games", "catalog-clickwheel.tsv")
if not os.path.exists(cw_path):
    cw_path = os.path.join(root, "games", "clickwheel-games", "catalog.tsv")
for parts in read_tsv(cw_path):
    if len(parts) < 7:
        continue
    kind, gid, name, version, package, sha, size = parts[:7]
    publisher = parts[7] if len(parts) > 7 else ""
    released = parts[8] if len(parts) > 8 else ""
    games.append({
        "id": gid, "name": name, "version": version, "source": "Apple click-wheel game",
        "size": int(size), "file": package, "sha256": sha,
        "publisher": publisher, "developer": publisher, "released": released,
        "url": "https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/games/clickwheel-games/"
               + urllib.parse.quote(package),
    })

for parts in read_tsv(os.path.join(root, "games", "reprise", "catalog.tsv")):
    if len(parts) < 7:
        continue
    kind, gid, name, version, package, sha, size = parts[:7]
    src = os.path.join(root, "games", "reprise", package)
    if os.path.exists(src):
        shutil.copyfile(src, os.path.join(out, "games", package))
    packages.append({
        "id": gid, "name": name, "version": version,
        "url": "games/" + urllib.parse.quote(package), "size": int(size),
    })
    games.append({
        "id": gid, "name": name, "version": version, "source": "RepriseOS homebrew",
        "size": int(size), "package": package, "url": "games/" + urllib.parse.quote(package),
    })

meta_candidates = [
    os.path.join(root, "games", "clickwheel-games", "metadata.json"),
    os.path.join(root, "games", "clickwheel-games", "games.json"),
]
raw_meta = None
for path in meta_candidates:
    if os.path.exists(path):
        raw_meta = json.load(open(path, encoding="utf-8"))
        meta_dir = os.path.dirname(path)
        break
if raw_meta is not None:
    entries = raw_meta
    if isinstance(raw_meta, dict):
        if isinstance(raw_meta.get("games"), list):
            entries = raw_meta["games"]
        elif isinstance(raw_meta.get("games"), dict):
            entries = raw_meta["games"]
        else:
            entries = {k: v for k, v in raw_meta.items() if isinstance(v, dict)}
    if isinstance(entries, list):
        entries = {str(e.get("id") or e.get("guid") or e.get("name")): e
                   for e in entries if isinstance(e, dict)}
    if isinstance(entries, dict):
        for key, entry in entries.items():
            if not isinstance(entry, dict):
                continue
            gid = str(entry.get("id") or entry.get("guid") or key)
            item = dict(entry)
            item["id"] = gid
            for field in ("icon", "splash"):
                rel = entry.get(field)
                if rel and not str(rel).startswith(("http://", "https://", "data:")):
                    src = os.path.normpath(os.path.join(meta_dir, str(rel)))
                    try:
                        inside = os.path.commonpath([meta_dir, src]) == meta_dir
                    except ValueError:
                        inside = False
                    if inside and os.path.isfile(src):
                        rel_out = "games/clickwheel-assets/" + gid + "-" + os.path.basename(src)
                        dst = os.path.join(out, rel_out)
                        os.makedirs(os.path.dirname(dst), exist_ok=True)
                        shutil.copyfile(src, dst)
                        item[field] = rel_out
                    else:
                        item[field] = ""
            metadata[gid.lower()] = item

for game in games:
    known = metadata.get(str(game["id"]).lower())
    if known:
        for field in ("name", "version", "publisher", "developer", "released", "description", "icon", "splash"):
            if known.get(field):
                game[field] = known[field]

with open(os.path.join(out, "games", "catalog.json"), "w") as f:
    json.dump({"games": games, "packages": packages, "metadata": metadata}, f)
extensions = sorted(n[:-4] for n in os.listdir(os.path.join(out, "assets", "extensions"))
                    if n.endswith(".rvx") and n != "play-launcher.rvx")
manifest = {
    "store": False,
    "firmware": {n: "assets/firmware/" + n for n in sorted(os.listdir(os.path.join(out, "assets", "firmware")))
                 if n.endswith(".bin")},
    "extensions": extensions,
    "playLauncher": ("assets/extensions/play-launcher.rvx"
                     if os.path.exists(os.path.join(out, "assets", "extensions", "play-launcher.rvx")) else ""),
}
with open(os.path.join(out, "assets", "manifest.json"), "w") as f:
    json.dump(manifest, f)
print(f"vpod-web: catalog {len(games)} games, {len(packages)} downloadable packages, "
      f"{len(extensions)} extensions")
PY
fi

echo "vpod-web: built $out (serve with: node platform/web/serve-demo.mjs)"
