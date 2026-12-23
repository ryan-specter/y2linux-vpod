#!/bin/sh
# Upload the six first-install zips as rom_y2.zip on the existing preview
# releases. Run only after Colima first-install-rig has passed for RepriseOS
# and for Rockbox, PodBox and RockPod.
#
# Usage: tools/publish-flavour-roms.sh
# Needs: gh, the zips in firmware/out/first-install-20261223, updater.png
# from the current 0.5.5 Iridium Full release (or a local copy).
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out="$root/firmware/out/first-install-20261223"
icon=${UPDATER_PNG:-"$root/updater.png"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

die() { echo "publish-flavour-roms: $*" >&2; exit 1; }
[ -d "$out" ] || die "missing $out"
[ -f "$icon" ] || die "missing updater.png at $icon (download the 0.5.5 asset)"

publish() {          # REPO TAG ZIP
    repo=$1 tag=$2 zip=$3
    [ -f "$zip" ] || die "missing $zip"
    dir="$work/$tag-$repo"
    mkdir -p "$dir"
    cp "$zip" "$dir/rom_y2.zip"
    cp "$icon" "$dir/updater.png"
    ( cd "$dir" && shasum -a 256 rom_y2.zip updater.png > SHA256SUMS )
    echo "upload $repo $tag"
    gh release upload "$tag" "$dir/rom_y2.zip" "$dir/updater.png" "$dir/SHA256SUMS" \
        --clobber -R "$repo"
}

publish y1-community/repriseos-vpod 0.5.5 "$out/RepriseOS-1.0.0-beta.9.3.71-r1-first-flash.zip"
publish y1-community/rockbox-vpod 4.0 "$out/Rockbox-6G-1.0.0-beta.9.3.71-r1-first-flash.zip"
publish y1-community/podbox-vpod 26.12.19 "$out/PodBox-1.0.0-beta.9.3.71-r1-first-flash.zip"
publish y1-community/rockpod-vpod 5.5 "$out/RockPod-1.0.0-beta.9.3.71-r1-first-flash.zip"
publish y1-community/ipod-classic-vpod 2.0.5 "$out/iPod-Classic-1.0.0-beta.9.3.71-r1-first-flash.zip"
publish ryan-specter/y2linux-vpod 0.9.0 "$out/Iridium-1.0.0-beta.9.3.71-r1-first-flash.zip"
echo "publish-flavour-roms: uploaded"
