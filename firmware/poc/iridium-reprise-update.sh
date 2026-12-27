#!/bin/sh
# iridium-reprise-update.sh: install the latest RepriseOS release on the Y2
# without a PC and without python3.
#
# The published release is a zip with manifest.json, its Ed25519 signature
# manifest.json.sig and <sha256>.blob files. This tool downloads it over Wi-Fi,
# checks the signature against the RepriseOS release key the image carries and
# every blob against its digest, then:
#  - builds the OS body from the release's OS recipe and the iPod Classic
#    2.0.5 OS image the player keeps (reprise-assemble), and installs it;
#  - installs the release's .rvx set into the vPod volume's /Reprise/Extensions
#    when the release ships one (releases up to 0.5.3 did; 0.5.5 ships none,
#    so the extensions the image seeded stay), with the same staging and
#    rollback rules as iridium-reprise-update (the python3 version);
#  - keeps the release's extension-defaults policy, then updates installed
#    extensions and installs any new defaults from it (and Folder Sync).
# The release's files are kept in $GUEST/release, so --assemble can rebuild the
# body later without a network. It prints "@progress <pct> <message>" lines so
# the Iridium menu can show a live progress bar.
#
# Usage: iridium-reprise-update.sh --update    download, verify and install
#        iridium-reprise-update.sh --assemble  rebuild the body from the kept
#                                              release, then install the seed
#        iridium-reprise-update.sh --status    installed and latest version
#        iridium-reprise-update.sh --seed      install the seeded set only
#        iridium-reprise-update.sh             same as --seed
set -u
MODE=${1:---seed}
VPOD=${IRIDIUM_VPOD:-/usr/bin/iridium-vpod}
GUEST=${IRIDIUM_CLASSIC_GUEST:-/data/podium/guest/classic}
SEED=${IRIDIUM_REPRISE_SEED:-$GUEST/extensions}
VERSION=$GUEST/REPRISE-VERSION
API=${IRIDIUM_REPRISE_API:-https://api.github.com/repos/RepriseOS/repriseos/releases/latest}
ASSET=repriseos-classic.zip
EXCLUDE=battery-percentage
ASSEMBLE=${IRIDIUM_REPRISE_ASSEMBLE:-/usr/bin/reprise-assemble}
SYNC=${IRIDIUM_REPRISE_SYNC:-/usr/bin/iridium-reprise-sync}
FETCH=${IRIDIUM_FETCH:-/usr/bin/iridium-fetch}
CATALOG=${IRIDIUM_EXTENSION_TOOL:-/usr/bin/iridium-extension-catalog}
OSOS=$GUEST/osos-2.0.5.body
RELEASE=$GUEST/release
KEY=${IRIDIUM_REPRISE_KEY:-$GUEST/repriseos-release.pem}
MNT=
TMP=

progress() { printf '@progress %s %s\n' "$1" "$2"; }
die() { echo "error: $*" >&2; exit 1; }

# After a listing or download already failed: wifi when the radio is down,
# internet when Wi-Fi is joined but GitHub does not answer, else up.
# Host tests have no radio file, so they skip the wifi check.
update_why() {
    st=""
    if [ -x /usr/bin/podium-radio-ctl ]; then
        st=$(/usr/bin/podium-radio-ctl wifi-state 2>/dev/null || true)
    elif command -v podium-radio-ctl >/dev/null 2>&1; then
        st=$(podium-radio-ctl wifi-state 2>/dev/null || true)
    fi
    wifi=0
    printf '%s' "$st" | grep -q COMPLETED && wifi=1
    if [ -f /run/y2/network.json ] && grep -q Online /run/y2/network.json 2>/dev/null; then
        wifi=1
    fi
    if [ -n "$st" ] || [ -f /run/y2/network.json ]; then
        [ "$wifi" = 1 ] || { echo wifi; return; }
    fi
    if curl -fsS --connect-timeout 5 --max-time 8 -o /dev/null https://github.com/ >/dev/null 2>&1; then
        echo up
    else
        echo internet
    fi
}

# die_net PRODUCT FALLBACK: name Wi-Fi or the internet when that is the cause.
die_net() {
    case "$(update_why)" in
        wifi) die "Wi-Fi is not connected. Connect to Wi-Fi, or use the $1 already on this Y2." ;;
        internet) die "Wi-Fi is connected, but this Y2 cannot reach the internet. Use the $1 already on this Y2." ;;
        *) die "$2" ;;
    esac
}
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

# verify_release DIR MANIFEST: MANIFEST carries the RepriseOS release
# signature (MANIFEST.sig, checked with the release key) and every blob in DIR
# hashes to its own name. The manifest names the blobs by digest, so this
# chains every file to the signature.
verify_release() {
    command -v openssl >/dev/null 2>&1 || die "openssl is missing, so the release signature cannot be checked"
    [ -s "$KEY" ] || die "the RepriseOS release key is missing ($KEY)"
    openssl pkeyutl -verify -pubin -inkey "$KEY" -rawin -in "$2" -sigfile "$2.sig" >/dev/null 2>&1 ||
        die "the release is not signed by RepriseOS"
    for b in "$1"/*.blob; do
        [ -e "$b" ] || continue
        [ "$(sha256sum "$b" | cut -c1-64)" = "$(basename "$b" .blob)" ] || die "$(basename "$b") is corrupt"
    done
}

# assemble_body DIR MANIFEST OUT: build the release's OS body from its OS
# recipe and the kept 2.0.5 image. Returns 1 when the release has no OS
# recipe; exits on any other failure.
assemble_body() {
    "$ASSEMBLE" --files "$2" osos > "$TMP/osos.files" 2>/dev/null || return 1
    fmt=$(awk '$1 == "format" { print $2 }' "$TMP/osos.files")
    [ "$fmt" = reprise-osos-recipe-v2 ] || die "this release's OS recipe ($fmt) needs a newer Iridium"
    rec=$(awk '$1 == "recipe" { print $2 }' "$TMP/osos.files")
    dat=$(awk '$1 == "data" { print $2 }' "$TMP/osos.files")
    [ -f "$1/$rec.blob" ] && [ -f "$1/$dat.blob" ] || die "the release is missing its OS recipe"
    [ -s "$OSOS" ] || die "the iPod Classic 2.0.5 base is missing ($OSOS)"
    "$ASSEMBLE" "$1/$rec.blob" "$1/$dat.blob" "$OSOS" "$3" >/dev/null 2>"$TMP/assemble.err" ||
        die "$(sed 's/^reprise-assemble: //' "$TMP/assemble.err")"
}

# replace_body NEW: make NEW the guest body, keeping the old one as .prev.
replace_body() {
    cp "$1" "$BODY.new" && cmp -s "$1" "$BODY.new" || { rm -f "$BODY.new"; die "cannot write the RepriseOS body (is /data full?)"; }
    [ -f "$BODY" ] && { mv "$BODY" "$BODY.prev" || die "cannot keep the previous RepriseOS body"; }
    mv "$BODY.new" "$BODY" || { [ -f "$BODY.prev" ] && mv "$BODY.prev" "$BODY"; die "cannot install the RepriseOS body"; }
}

[ -x "$VPOD" ] || die "iridium-vpod is missing"
if pidof runner-y2 >/dev/null 2>&1 || pidof podium-emulator >/dev/null 2>&1; then
    die "stop the iPod before updating"
fi

if [ "$MODE" = "--seed" ] || [ "$MODE" = "" ]; then
    exec "$SYNC" apply
fi

if [ "$MODE" = "--assemble" ]; then
    TMP=$(mktemp -d /tmp/reprise-assemble.XXXXXX) || die "cannot create a temporary folder"
    progress 10 "Checking the kept RepriseOS release"
    verify_release "$RELEASE" "$RELEASE/classic-manifest.json"
    progress 30 "Building RepriseOS"
    assemble_body "$RELEASE" "$RELEASE/classic-manifest.json" "$TMP/reprise.bin" ||
        die "the kept release has no OS recipe"
    replace_body "$TMP/reprise.bin"
    progress 60 "Installing RepriseOS"
    rm -rf "$TMP"
    TMP=
    exec "$SYNC" apply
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
api_got=0
if curl -fsSL --connect-timeout 10 --max-time 30 -o "$TMP/release.json" "$API" 2>/dev/null; then
    api_got=1
    tag=$(sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$TMP/release.json" | head -n1)
    url=$(grep -o '"browser_download_url"[[:space:]]*:[[:space:]]*"[^"]*"' "$TMP/release.json" |
        grep "$ASSET" | sed 's/.*"\(https[^"]*\)".*/\1/' | head -n1)
fi
if [ -z "$tag" ] || [ -z "$url" ]; then
    final=$(curl -sSL --connect-timeout 10 --max-time 30 -o /dev/null -w '%{url_effective}' \
        "https://github.com/RepriseOS/repriseos/releases/latest" 2>/dev/null)
    tag=${final##*/}
    case "$tag" in v[0-9]*) ;; *) tag=;; esac
    if [ -z "$tag" ]; then
        if [ "$api_got" = 1 ]; then
            die "The RepriseOS update listing is empty. Use the RepriseOS already on this Y2."
        fi
        die_net RepriseOS "The RepriseOS release server could not be reached. Use the RepriseOS already on this Y2."
    fi
    url="https://github.com/RepriseOS/repriseos/releases/download/$tag/$ASSET"
fi

"$FETCH" "$TMP/bundle.zip" 0 "RepriseOS ${tag#v}" "$url" ||
    die_net RepriseOS "The RepriseOS download failed. Try again, or use the RepriseOS already on this Y2."
progress 70 "Verifying RepriseOS $tag"
unzip -tqq "$TMP/bundle.zip" >/dev/null 2>&1 || die "the downloaded release is corrupt"
mkdir -p "$TMP/release" "$TMP/extensions" || die "cannot stage the release"
unzip -qo "$TMP/bundle.zip" -d "$TMP/release" >/dev/null 2>&1 || die "cannot unpack the release"
M="$TMP/release/manifest.json"
[ -s "$M" ] || die "the release has no manifest.json"
verify_release "$TMP/release" "$M"

# The OS body, when the release carries an OS recipe (0.5.5 and later).
body=0
progress 74 "Building RepriseOS $tag"
assemble_body "$TMP/release" "$M" "$TMP/reprise.bin" && body=1

# The release's default-extension policy, when it carries one (0.5.5 and
# later): list of ids installed and updated after the body is in place.
defaults_blob=""
if "$ASSEMBLE" --files "$M" extension_defaults > "$TMP/defaults.files" 2>/dev/null; then
    dformat=$(awk '$1 == "format" { print $2 }' "$TMP/defaults.files")
    [ "$dformat" = reprise-extension-defaults-v1 ] ||
        die "this release's extension defaults ($dformat) need a newer Iridium"
    defaults_blob=$(awk '$1 == "policy" { print $2 }' "$TMP/defaults.files")
    [ -f "$TMP/release/$defaults_blob.blob" ] || die "the release is missing its extension defaults"
    cp "$TMP/release/$defaults_blob.blob" "$TMP/extension-defaults.json" ||
        die "cannot stage the extension defaults"
fi

# The extension set, when the release ships one (releases up to 0.5.3).
count=0
if "$ASSEMBLE" --files "$M" extensions > "$TMP/pairs" 2>/dev/null; then
    while read -r key digest; do
        [ "$key" = format ] && continue
        ext=$(printf '%s' "$key" | tr '_' '-')
        [ "$ext" = "$EXCLUDE" ] && continue
        [ -f "$TMP/release/$digest.blob" ] || die "the release is missing $key"
        cp "$TMP/release/$digest.blob" "$TMP/extensions/$ext.rvx" || die "cannot stage $ext"
        count=$((count + 1))
    done < "$TMP/pairs"
fi
[ "$body" = 1 ] || [ "$count" -gt 0 ] || die "RepriseOS $tag has neither an OS recipe nor extensions"

progress 80 "Installing RepriseOS $tag"
total_files=$(ls "$TMP/extensions"/*.rvx 2>/dev/null | wc -l)
MNT=$(mktemp -d /tmp/reprise-update-mnt.XXXXXX) || die "cannot create a mount point"
why=$("$VPOD" mount "$MNT" rw 2>&1 >/dev/null) || die "${why:-Your iPod is busy. Try again.}"
# The body changes only once the volume it must also reach is writable.
if [ "$body" = 1 ]; then
    replace_body "$TMP/reprise.bin"
    # Keep this release's signed files, so --assemble can rebuild the body.
    rm -rf "$RELEASE.new"
    mkdir -p "$RELEASE.new" &&
        cp "$M" "$RELEASE.new/classic-manifest.json" &&
        cp "$M.sig" "$RELEASE.new/classic-manifest.json.sig" &&
        cp "$TMP/release/$rec.blob" "$TMP/release/$dat.blob" "$RELEASE.new/" &&
        { [ -z "$defaults_blob" ] || cp "$TMP/release/$defaults_blob.blob" "$RELEASE.new/"; } ||
        die "cannot keep the release files (is /data full?)"
    rm -rf "$RELEASE.old"
    { [ ! -d "$RELEASE" ] || mv "$RELEASE" "$RELEASE.old"; } && mv "$RELEASE.new" "$RELEASE" ||
        die "cannot keep the release files"
    rm -rf "$RELEASE.old"
fi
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
if [ "$body" = 1 ]; then done_msg="RepriseOS $tag installed"; elif [ "$count" = 1 ]; then done_msg="1 extension installed"; else done_msg="$count extensions installed"; fi
rm -f "$MNT/Reprise/Data/Extensions/reprise-update/request"
D="$MNT/Reprise/Data/Extensions/extension-manager"
# The guest makes this folder only when the app first saves something, so a
# fresh volume needs it made here or Extras > Extensions reads "None yet".
if [ -e "$target/extension-manager.rvx" ] && mkdir -p "$D"; then
    : > "$D/installed.txt"
    for f in "$target"/*.rvx; do
        [ -e "$f" ] && printf 'ext:%s\n' "$(basename "$f")" >> "$D/installed.txt"
    done
    for g in "$MNT/Reprise/Games"/*; do
        [ -d "$g" ] || continue
        # A click-wheel game's folder is its numeric id; the catalog's title
        # follows a tab so Extras > Extensions shows "PAC-MAN", not "14020".
        id=$(basename "$g")
        title=$(awk -F '\t' -v id="$id" '$1 == "clickwheel" && $2 == id { print $3; exit }' \
            "${IRIDIUM_GAMES:-/usr/share/iridium/games}/catalog-clickwheel.tsv" 2>/dev/null)
        if [ -n "$title" ]; then printf 'game:%s\t%s\n' "$id" "$title"; else printf 'game:%s\n' "$id"; fi >> "$D/installed.txt"
    done
    printf '%s\n%s\n' "$done_msg" "Start the iPod" > "$D/result.txt"
fi
sync
# A release since 0.5.5 ships no extensions: the ones on the iPod come from
# RepriseOS's own catalog. Update the installed ones and install any defaults
# the release names (plus Folder Sync). The new system is already in place and
# works with the old ones, so a catalog that cannot be reached is not a failed
# update.
"$VPOD" umount "$MNT" >/dev/null 2>&1 || umount "$MNT" >/dev/null 2>&1 || :
rmdir "$MNT" 2>/dev/null || :
MNT=
if [ -x "$CATALOG" ]; then
    if [ -n "$defaults_blob" ] && [ -s "$TMP/extension-defaults.json" ]; then
        "$CATALOG" defaults "$TMP/extension-defaults.json" 2>&1 | grep '^@' || :
    elif [ "$body" = 1 ]; then
        "$CATALOG" update 2>&1 | grep '^@' || :
    fi
fi
progress 100 "RepriseOS $tag installed"
if [ "$body" = 1 ]; then
    printf 'ok\trepriseOS %s installed (body built on the player, %d extensions from the release)\n' "$tag" "$count"
else
    printf 'ok\trepriseOS %s: %d extensions installed\n' "$tag" "$count"
fi
