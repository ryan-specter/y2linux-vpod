#!/bin/sh
# fetch-youtube-tools: put the ARM yt-dlp the player runs into the build cache.
#
# Downloads yt-dlp's own ARMv7 release (no Python on the player) from its GitHub
# releases, checks it against the SHA-256 digest the same API publishes, and
# installs it at firmware/.cache/media-tools/yt-dlp with the PyInstaller
# _internal folder (when the release has one) at yt-dlp_internal beside it.
# install-vpod.py and make-flash-package.py stage both as /data/podium/bin/yt-dlp
# and /data/podium/bin/_internal, inside the seed that S90conduit installs on
# first boot.
#
# ffmpeg is not fetched: there is no upstream static ARMv7 build whose digest
# this script can check. Put one in /data/bin/ffmpeg yourself if you want
# conversion and cover art (docs/YOUTUBE.md).
#
# Usage: firmware/poc/fetch-youtube-tools.sh [DEST]
# Exit: 0 installed or already current, 1 download or digest failure.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
cache=$(cd "$here/.." && pwd)/.cache/media-tools
dest=${1:-$cache/yt-dlp}
repo=yt-dlp/yt-dlp

die() { echo "fetch-youtube-tools: $*" >&2; exit 1; }

command -v curl >/dev/null 2>&1 || die "curl is required"
command -v python3 >/dev/null 2>&1 || die "python3 is required"
command -v unzip >/dev/null 2>&1 || die "unzip is required"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

echo "fetch-youtube-tools: asking GitHub for the latest release"
curl -fsSL -m 60 "https://api.github.com/repos/$repo/releases/latest" -o "$tmp/release.json" ||
    die "cannot read the release"

# The asset's URL and its digest, from the same response, so what is checked is
# what is downloaded.
url=$(python3 - "$tmp/release.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1]))
for asset in data.get("assets", []):
    if asset.get("name") == "yt-dlp_linux_armv7l.zip":
        print(asset.get("browser_download_url", ""))
        break
PY
)
digest=$(python3 - "$tmp/release.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1]))
for asset in data.get("assets", []):
    if asset.get("name") == "yt-dlp_linux_armv7l.zip":
        print(asset.get("digest", ""))
        break
PY
)
[ -n "$url" ] || die "the release has no yt-dlp_linux_armv7l.zip"
[ -n "$digest" ] || die "the release does not publish a digest for the ARMv7 asset"

echo "fetch-youtube-tools: downloading $url"
curl -fsSL -m 300 "$url" -o "$tmp/yt-dlp.zip" || die "download failed"

got="sha256:$(python3 - "$tmp/yt-dlp.zip" <<'PY'
import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for block in iter(lambda: f.read(1 << 20), b""):
        h.update(block)
print(h.hexdigest())
PY
)"
[ "$got" = "$digest" ] || die "digest mismatch: expected $digest, got $got"

mkdir -p "$tmp/out" "$(dirname "$dest")"
unzip -q "$tmp/yt-dlp.zip" -d "$tmp/out" || die "cannot unpack the archive"
bin=$(find "$tmp/out" -maxdepth 1 -type f -name 'yt-dlp*' | head -1)
[ -n "$bin" ] || die "the archive holds no program"
cp "$bin" "$dest.new" && chmod 755 "$dest.new" && mv "$dest.new" "$dest" ||
    die "cannot install $dest"
# The 2026.12 ARM release is a PyInstaller onedir program: it needs _internal
# next to the executable. Keep the pair together in the cache.
internal="${dest}_internal"
if [ -d "$tmp/out/_internal" ]; then
    rm -rf "$internal.new" && cp -R "$tmp/out/_internal" "$internal.new" &&
        rm -rf "$internal" && mv "$internal.new" "$internal" ||
        die "cannot install $internal"
fi

version=$(python3 - "$tmp/release.json" <<'PY'
import json, sys
print(json.load(open(sys.argv[1])).get("tag_name", "unknown"))
PY
)
echo "fetch-youtube-tools: $dest ($version)"
echo "fetch-youtube-tools: the package builders now stage it as /data/podium/bin/yt-dlp"
