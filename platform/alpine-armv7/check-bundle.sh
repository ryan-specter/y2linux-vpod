#!/bin/sh
# check-bundle.sh — stage the Alpine package layout and run the bundling policy
# checker (tools/check-bundle.py) on it.
#
#   sh check-bundle.sh [direct|store] [PAYLOAD_ROOT]
#
# PAYLOAD_ROOT is a checkout that carries firmware/ (and games/); the default
# is two levels above this directory. The host and runner binaries are not
# inspected by the checker; placeholders stand in when the build has not run.
#
# The direct (self-installed) variant is defined in tools/bundle-policy.json.
# The store flavour needs a policy entry from the bundling owner: until that
# lands, the checker answers "no such variant" (exit 2).
set -eu

variant=${1:-direct}
startdir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=${2:-$(CDPATH= cd -- "$startdir/../.." && pwd)}

case "$variant" in
    direct) store_flag=0 ;;
    store) store_flag=1 ;;
    *) echo "check-bundle.sh: unknown variant '$variant' (direct|store)" >&2; exit 2 ;;
esac

if [ ! -f "$repo/tools/check-bundle.py" ]; then
    echo "check-bundle.sh: tools/check-bundle.py not in $repo" >&2
    exit 2
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/vpod-alpine-bundle.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
pkgdir="$tmp/root"

# A staging build dir: the payload comes from PAYLOAD_ROOT, the two binaries
# are placeholders when the real build has not produced them.
bdir="$tmp/build"
mkdir -p "$bdir/firmware/runner"
ln -s "$repo/firmware/guest" "$bdir/firmware/guest" 2>/dev/null || true
ln -s "$repo/firmware/.cache" "$bdir/firmware/.cache" 2>/dev/null || true
ln -s "$repo/firmware/poc" "$bdir/firmware/poc" 2>/dev/null || true
[ -d "$repo/games" ] && ln -s "$repo/games" "$bdir/games"
: > "$bdir/vpod-host"
: > "$bdir/firmware/runner/vpod-runner"

# install -D is busybox/GNU; give BSD install the parent directories.
mkdir -p "$pkgdir/usr/lib/vpod" "$pkgdir/usr/bin" "$pkgdir/usr/share/vpod"     "$pkgdir/usr/share/vpod/extensions" "$pkgdir/usr/share/applications"     "$pkgdir/usr/share/vpod/games/clickwheel-games"     "$pkgdir/usr/share/vpod/firmware/poc/games" "$pkgdir/usr/share/vpod/games-reprise"

VPOD_STORE_BUILD=$store_flag
export VPOD_STORE_BUILD
# shellcheck disable=SC1090
. "$startdir/APKBUILD"
builddir="$bdir"
package

python3 "$repo/tools/check-bundle.py" --target alpine-armv7 --variant "$variant" --path "$pkgdir"
