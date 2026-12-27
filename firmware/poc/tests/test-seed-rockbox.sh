#!/bin/sh
# Test S90conduit's image seeding of Rockbox: every build keeps its complete
# template under /data/podium/rb/<id>/.rockbox (and the stock Video build under
# /data/podium/rb/.rockbox), the drive has one visible /.rockbox, a new package
# replaces each build template whole and removes legacy .rockbox-* folders,
# while owner forks and settings outside the package's files stay as before.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
data=$tmp/data/podium seed=$tmp/share/seed

# The step itself, on this folder instead of the player's.
sed -n '/^    SEED=\/usr\/share\/podium\/seed$/,/^    fi$/p' "$here/../S90conduit" |
    sed "s#/data/podium#$data#g; s#/usr/share/podium#$tmp/share#g; s#/dev/kmsg#$tmp/kmsg#g" >"$tmp/step.sh"
grep -q SUMS "$tmp/step.sh" || fail "the seed step was not found in S90conduit"
command -v sha256sum >/dev/null || {
    mkdir "$tmp/bin"
    printf '#!/bin/sh\nexec shasum -a 256 "$@"\n' >"$tmp/bin/sha256sum"
    chmod +x "$tmp/bin/sha256sum"
    PATH=$tmp/bin:$PATH
}

# package NAME FILE=TEXT...: a package's files under the seed folder.
package() {
    rm -rf "$seed"
    mkdir -p "$seed/podium/disk/.rockbox"
    name=$1
    shift
    for f do
        mkdir -p "$seed/podium/$(dirname "${f%%=*}")"
        echo "${f#*=}" >"$seed/podium/${f%%=*}"
    done
    (cd "$seed/podium" && find . -type f | sed 's#^./##' | xargs sha256sum | sed 's#  # #') >"$seed/SUMS"
    echo "$name" >"$seed/STAMP"
}
tree() { (cd "$data/rb/podbox/.rockbox" && find . -type f | sort | while read -r f; do echo "$f $(cat "$f")"; done); }

mkdir -p "$data/disk/.rockbox" "$data/disk/.rockbox-legacy" "$data/rb/keep/.rockbox"
echo old >"$data/disk/.rockbox-legacy/rockbox.ipod"
echo keep >"$data/rb/keep/.rockbox/rockbox.ipod"
package one rb/podbox/.rockbox/rockbox.ipod=fw1 rb/podbox/.rockbox/codecs/mpa.codec=mpa1 \
    rb/podbox/.rockbox/codecs/old.codec=old1 rb/podbox/.rockbox/codecs/same.codec=same \
    rb/ipod6g/.rockbox/rockbox.ipod=stock1 disk/.rockbox/rockbox.ipod=stock1 \
    guest/osos.bin=osos1 guest/other=other1 flags/ssh_no=
sh -eu "$tmp/step.sh"
[ "$(tree | wc -l | tr -d ' ')" = 4 ] || fail "first boot: the build template is not complete"
[ "$(cat "$data/disk/.rockbox/rockbox.ipod")" = stock1 ] || fail "first boot: visible .rockbox is not the default build"
[ ! -e "$data/disk/.rockbox-legacy" ] || fail "first boot: a legacy .rockbox-* folder stayed on the drive"
[ "$(cat "$data/rb/legacy/.rockbox/rockbox.ipod")" = old ] || fail "first boot: a legacy build was not kept as an internal template"
[ "$(cat "$data/rb/keep/.rockbox/rockbox.ipod")" = keep ] || fail "first boot: an owner fork template was touched"

# The player updated PodBox itself (same.codec did not change), the owner put
# in their own iPod software and removed a file.
rm "$data/rb/podbox/.rockbox/codecs/old.codec"
echo fw2 >"$data/rb/podbox/.rockbox/rockbox.ipod"
echo mpa2 >"$data/rb/podbox/.rockbox/codecs/mpa.codec"
echo opus2 >"$data/rb/podbox/.rockbox/codecs/opus.codec"
echo mine >"$data/guest/osos.bin"
rm "$data/guest/other" "$data/flags/ssh_no"
sh -eu "$tmp/step.sh"
[ "$(cat "$data/rb/podbox/.rockbox/rockbox.ipod")" = fw2 ] || fail "the same package undid the update"

# A new package carries a newer PodBox and Rockbox 6G; the old PodBox files
# go, the visible folder is replaced whole, legacy folders are removed and an
# owner fork template the package does not carry stays.
mkdir -p "$data/disk/.rockbox-myfork"
echo fork >"$data/disk/.rockbox-myfork/rockbox.ipod"
package two rb/podbox/.rockbox/rockbox.ipod=fw3 rb/podbox/.rockbox/codecs/mpa.codec=mpa3 \
    rb/ipod6g/.rockbox/rockbox.ipod=stock2 disk/.rockbox/rockbox.ipod=stock2 \
    guest/osos.bin=osos3 guest/other=other3 flags/ssh_no=
sh -eu "$tmp/step.sh"
[ "$(tree)" = "./codecs/mpa.codec mpa3
./rockbox.ipod fw3" ] || fail "new package left files of two PodBox builds: $(tree | tr '\n' ' ')"
[ "$(cat "$data/rb/ipod6g/.rockbox/rockbox.ipod")" = stock2 ] || fail "Rockbox 6G template was not replaced whole"
[ "$(cat "$data/disk/.rockbox/rockbox.ipod")" = stock2 ] || fail "visible .rockbox was not replaced whole"
[ ! -e "$data/disk/.rockbox-myfork" ] || fail "new package left a legacy .rockbox-* folder"
[ "$(cat "$data/rb/myfork/.rockbox/rockbox.ipod")" = fork ] || fail "new package did not keep a legacy owner fork as a template"
[ "$(cat "$data/guest/osos.bin")" = mine ] || fail "the owner's own iPod software was replaced"
[ ! -e "$data/guest/other" ] && [ ! -e "$data/flags/ssh_no" ] || fail "a file the owner removed came back"
[ "$(cat "$data/rb/keep/.rockbox/rockbox.ipod")" = keep ] || fail "a fork template the package does not carry was touched"
[ -d "$data/disk/.rockbox" ] || fail "the visible /.rockbox is gone"
echo "test-seed-rockbox: PASS"
