#!/bin/sh
# iridium-reprise-update.sh: install the latest RepriseOS release on the Y2
# without a PC and without python3.
#
# The published release is a zip with manifest.json and <sha256>.blob files.
# This tool downloads it over Wi-Fi, verifies every blob against its digest,
# and installs the .rvx set into the vPod volume's /Reprise/Extensions with the
# same staging and rollback rules as iridium-reprise-update (the python3
# version). It prints "@progress <pct> <message>" lines so the Iridium menu
# can show a live progress bar.
#
# Usage: iridium-reprise-update.sh --update   download, verify and install
#        iridium-reprise-update.sh --status   installed and latest version
#        iridium-reprise-update.sh --seed     install the seeded set only
#        iridium-reprise-update.sh            same as --seed
set -u
MODE=${1:---seed}
VPOD=${IRIDIUM_VPOD:-/usr/bin/iridium-vpod}
GUEST=${IRIDIUM_CLASSIC_GUEST:-/data/podium/guest/classic}
SEED=${IRIDIUM_REPRISE_SEED:-$GUEST/extensions}
VERSION=$GUEST/REPRISE-VERSION
API=${IRIDIUM_REPRISE_API:-https://api.github.com/repos/RepriseOS/repriseos/releases/latest}
ASSET=repriseos-classic.zip
EXCLUDE=battery-percentage
MNT=
TMP=

progress() { printf '@progress %s %s\n' "$1" "$2"; }
die() { echo "error: $*" >&2; exit 1; }
cleanup() {
    [ -n "$MNT" ] && { "$VPOD" umount "$MNT" >/dev/null 2>&1 || umount "$MNT" >/dev/null 2>&1 || :; rmdir "$MNT" 2>/dev/null || :; }
    [ -n "$TMP" ] && rm -rf "$TMP"
}
trap cleanup EXIT INT TERM

# The RepriseOS core loads no extension unless the body it runs is also at
# /Reprise/Firmware/reprise.bin, where a RepriseOS install leaves it on an
# iPod (measured 2026-12-22: with the file, Settings lists CFW Info and the
# extension rows; without it, none). The runner boots the body from /data, so
# the volume gets the same bytes. Copied and compared before it replaces the
# old copy, so a short write never leaves a truncated body on the volume.
# shortcut: the core accepts only the release file with its 2048-byte header
# (measured on 0.5.1 and 0.5.5); a bare body is copied but ignored, so a
# build that stages a bare body must stage the headed release file instead.
BODY=${IRIDIUM_REPRISE_BODY:-/data/podium/guest/classic/reprise.bin}
install_body() {
    fw="$MNT/Reprise/Firmware/reprise.bin"
    [ -f "$BODY" ] || return 0
    cmp -s "$BODY" "$fw" && return 0
    if mkdir -p "$MNT/Reprise/Firmware" && cp "$BODY" "$fw.new" && cmp -s "$BODY" "$fw.new" &&
        mv "$fw.new" "$fw"; then
        echo "installed: the RepriseOS body at /Reprise/Firmware/reprise.bin"
        return 0
    fi
    rm -f "$fw.new"
    echo "error: cannot copy the RepriseOS body to the vPod volume (is it full?)" >&2
    return 1
}

[ -x "$VPOD" ] || die "iridium-vpod is missing"
if pidof runner-y2 >/dev/null 2>&1 || pidof podium-emulator >/dev/null 2>&1; then
    die "stop the iPod before updating"
fi

if [ "$MODE" = "--seed" ] || [ "$MODE" = "" ]; then
    exec /usr/bin/iridium-reprise-sync apply
fi

if [ "$MODE" = "--status" ]; then
    # The installed marker lives on the vPod volume, not in the seeded image
    # (the seed stays at the packaged release after an update). Read it from
    # the card; only fall back to the seed record when the card has no marker.
    tag=""
    src="no marker"
    m=$(mktemp -d /tmp/reprise-status.XXXXXX 2>/dev/null) || m=
    if [ -n "$m" ]; then
        if "$VPOD" mount "$m" ro >/dev/null 2>&1; then
            if [ -s "$m/Reprise/reprise-version" ]; then
                tag=$(sed -n '1p' "$m/Reprise/reprise-version" 2>/dev/null | tr -d '[:space:]')
                [ -n "$tag" ] && src="vPod /Reprise/reprise-version"
            fi
            "$VPOD" umount "$m" >/dev/null 2>&1 || umount "$m" >/dev/null 2>&1 || :
        fi
        rmdir "$m" 2>/dev/null || :
    fi
    if [ -z "$tag" ]; then
        tag=$(grep -o '"tag"[[:space:]]*:[[:space:]]*"[^"]*"' "$VERSION" 2>/dev/null | head -n1 | cut -d'"' -f4)
        [ -n "$tag" ] && src="seed $VERSION"
    fi
    echo "installed	${tag:-none}	$src"
    latest=$(curl -fsSL --connect-timeout 10 --max-time 30 "$API" 2>/dev/null |
        sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)
    if [ -z "$latest" ]; then
        final=$(curl -sSL --connect-timeout 10 --max-time 30 -o /dev/null -w '%{url_effective}' \
            "https://github.com/RepriseOS/repriseos/releases/latest" 2>/dev/null)
        latest=${final##*/}
        case "$latest" in v[0-9]*) ;; *) latest=;; esac
    fi
    if [ -n "$latest" ]; then echo "latest		$latest"; else echo "offline		no network"; fi
    exit 0
fi

[ "$MODE" = "--update" ] || die "unknown option $MODE"

TMP=$(mktemp -d /tmp/reprise-update.XXXXXX) || die "cannot create a temporary folder"
progress 0 "Checking the latest RepriseOS release"
tag=""
url=""
# The GitHub API is rate-limited for unauthenticated clients (60 requests an
# hour per address, shared by a whole network). Try it first for the asset
# list, then fall back to the public /releases/latest redirect, which has no
# such quota and gives the tag directly.
if curl -fsSL --connect-timeout 10 --max-time 30 -o "$TMP/release.json" "$API" 2>/dev/null; then
    tag=$(sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$TMP/release.json" | head -n1)
    url=$(grep -o '"browser_download_url"[[:space:]]*:[[:space:]]*"[^"]*"' "$TMP/release.json" |
        grep "$ASSET" | sed 's/.*"\(https[^"]*\)".*/\1/' | head -n1)
fi
if [ -z "$tag" ] || [ -z "$url" ]; then
    final=$(curl -sSL --connect-timeout 10 --max-time 30 -o /dev/null -w '%{url_effective}' \
        "https://github.com/RepriseOS/repriseos/releases/latest" 2>/dev/null)
    tag=${final##*/}
    case "$tag" in v[0-9]*) ;; *) tag=;; esac
    [ -n "$tag" ] || die "could not reach the RepriseOS release server (check Wi-Fi)"
    url="https://github.com/RepriseOS/repriseos/releases/download/$tag/$ASSET"
fi

# Download with a live percentage. Content-Length is read from the asset URL;
# when the server does not send one, the bar still advances with the bytes.
total=$(curl -sIL --connect-timeout 10 --max-time 30 "$url" 2>/dev/null | tr -d '\r' |
    awk 'tolower($1)=="content-length:" { n=$2 } END { print n+0 }')
[ "$total" -gt 0 ] 2>/dev/null || total=0
rm -f "$TMP/bundle.zip"
curl -fsSL --connect-timeout 10 --max-time 600 -o "$TMP/bundle.zip" "$url" 2>/dev/null &
pid=$!
while kill -0 "$pid" 2>/dev/null; do
    size=$(wc -c < "$TMP/bundle.zip" 2>/dev/null || echo 0)
    if [ "$total" -gt 0 ]; then
        pct=$((size * 100 / total))
        [ "$pct" -gt 99 ] && pct=99
    else
        pct=10
    fi
    progress "$pct" "Downloading RepriseOS $tag"
    sleep 1
done
wait "$pid" || die "download failed (check Wi-Fi)"
progress 70 "Verifying RepriseOS $tag"
unzip -tqq "$TMP/bundle.zip" >/dev/null 2>&1 || die "the downloaded release is corrupt"

# Read the manifest's extension map. The manifest is one JSON object; the
# "files" object maps extension ids to SHA-256 digests.
unzip -p "$TMP/bundle.zip" manifest.json > "$TMP/manifest.json" 2>/dev/null ||
    die "the release has no manifest.json"
files=$(tr -d '\n\r' < "$TMP/manifest.json" |
    sed -n 's/.*"files"[[:space:]]*:[[:space:]]*{\([^}]*\)}.*/\1/p')
[ -n "$files" ] || die "the release manifest has no extension list"
printf '%s\n' "$files" | tr ',' '\n' > "$TMP/pairs"
mkdir -p "$TMP/extensions" || die "cannot stage the release"
count=0
while IFS= read -r line; do
    key=$(printf '%s' "$line" | sed -n 's/^[[:space:]]*"\([^"]*\)"[[:space:]]*:.*/\1/p')
    digest=$(printf '%s' "$line" | sed -n 's/.*:[[:space:]]*"\([0-9a-f]\{64\}\)".*/\1/p')
    [ -n "$key" ] && [ -n "$digest" ] || continue
    ext=$(printf '%s' "$key" | tr '_' '-')
    [ "$ext" = "$EXCLUDE" ] && continue
    unzip -p "$TMP/bundle.zip" "$digest.blob" > "$TMP/$digest.blob" 2>/dev/null ||
        die "the release is missing $key"
    got=$(sha256sum "$TMP/$digest.blob" | awk '{print $1}')
    [ "$got" = "$digest" ] || die "the release is corrupt ($key)"
    cp "$TMP/$digest.blob" "$TMP/extensions/$ext.rvx" || die "cannot stage $ext"
    count=$((count + 1))
done < "$TMP/pairs"
[ "$count" -gt 0 ] || die "the release has no extensions to install"

progress 80 "Installing RepriseOS $tag"
total_files=$(ls "$TMP/extensions"/*.rvx 2>/dev/null | wc -l)
[ "$total_files" -gt 0 ] || die "the release has no extensions to install"
MNT=$(mktemp -d /tmp/reprise-update-mnt.XXXXXX) || die "cannot create a mount point"
"$VPOD" mount "$MNT" rw >/dev/null 2>&1 || die "the vPod volume is busy (stop the iPod)"
root="$MNT/Reprise"
target="$root/Extensions"
stage="$root/Extensions.new"
old="$root/Extensions.old"
mkdir -p "$root" || die "cannot write to the vPod volume"
# Recover from an earlier run killed between moving the old set to .old and
# moving the staged set into place.
if [ ! -d "$target" ] && [ -d "$old" ]; then
    mv "$old" "$target" || die "cannot restore the previous extension set"
fi
rm -rf "$stage"
mkdir -p "$stage" || die "cannot stage on the vPod volume"
i=0
for f in "$TMP/extensions"/*.rvx; do
    [ -e "$f" ] || continue
    i=$((i + 1))
    progress "$((80 + i * 15 / total_files))" "Installing RepriseOS $tag"
    b=$(basename "$f")
    cp "$f" "$stage/$b" || die "cannot copy $b"
    cmp -s "$f" "$stage/$b" || die "$b did not copy"
done
progress 96 "Finalizing RepriseOS $tag"
# Keep extensions the release does not ship; they may belong to the device.
if [ -d "$target" ]; then
    for f in "$target"/*.rvx; do
        [ -e "$f" ] || continue
        b=$(basename "$f")
        [ "$b" = "$EXCLUDE.rvx" ] && continue
        [ -e "$stage/$b" ] || cp "$f" "$stage/$b" || die "cannot keep $b"
    done
fi
rm -rf "$old"
if [ -d "$target" ]; then
    mv "$target" "$old" || die "cannot keep the previous extension set"
fi
mv "$stage" "$target" || {
    [ -d "$old" ] && mv "$old" "$target"
    die "cannot switch to the new extension set"
}
printf '%s\n' "$tag" > "$root/reprise-version" || die "cannot write the release marker"
install_body || die "the extensions need the RepriseOS body on the volume"
rm -f "$MNT/Reprise/Data/Extensions/reprise-update/request"
D="$MNT/Reprise/Data/Extensions/extension-manager"
if [ -d "$D" ]; then
    : > "$D/installed.txt"
    for f in "$target"/*.rvx; do
        [ -e "$f" ] && printf 'ext:%s\n' "$(basename "$f")" >> "$D/installed.txt"
    done
    for g in "$MNT/Reprise/Games"/*; do
        [ -d "$g" ] && printf 'game:%s\n' "$(basename "$g")" >> "$D/installed.txt"
    done
    printf '%s\n%s\n' "$count extensions installed" "Start the iPod" > "$D/result.txt"
fi
sync
progress 100 "RepriseOS $tag installed"
printf 'ok\trepriseOS %s: %d extensions installed\n' "$tag" "$count"
