#!/bin/sh
# Checks iridium-themes: list/info/preview/get/install answers, the offline
# fallback, refusal of unsafe theme zips, container output for jobs, and that
# install never overwrites a different file. Runs on numbers and temp files
# only: no player, no network.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tool="$here/../iridium-themes"
[ -x "$tool" ] || tool="sh $tool"
TAB=$(printf '\t')
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-iridium-themes.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

data="$tmp/data"
state="$tmp/state"
site="$tmp/site"
mkdir -p "$data/previews" "$data/offline" "$site" "$tmp/work"

# Two tiny themes: one offline, one only on the "site".
mkdir -p "$tmp/work/.rockbox/themes" "$tmp/work/.rockbox/wps/Alpha" "$tmp/work/.rockbox/fonts"
printf 'wps: Alpha\n' > "$tmp/work/.rockbox/themes/Alpha.cfg"
printf 'skin\n' > "$tmp/work/.rockbox/wps/Alpha/Alpha.wps"
printf 'font\n' > "$tmp/work/.rockbox/fonts/alpha.fnt"
( cd "$tmp/work" && zip -q "$tmp/alpha.zip" .rockbox/themes/Alpha.cfg .rockbox/wps/Alpha/Alpha.wps .rockbox/fonts/alpha.fnt )
cp "$tmp/alpha.zip" "$data/offline/1001.zip"

mkdir -p "$tmp/bad/.rockbox/themes" "$tmp/bad/.rockbox/other"
printf 'x\n' > "$tmp/bad/.rockbox/themes/Bad.cfg"
printf 'x\n' > "$tmp/bad/.rockbox/other/evil.cfg"
( cd "$tmp/bad" && zip -q "$tmp/bad.zip" .rockbox/themes/Bad.cfg .rockbox/other/evil.cfg )
cp "$tmp/bad.zip" "$data/offline/1002.zip"

mkdir -p "$tmp/work2/.rockbox/themes" "$tmp/work2/.rockbox/wps/Beta"
printf 'wps: Beta\n' > "$tmp/work2/.rockbox/themes/Beta.cfg"
printf 'skin2\n' > "$tmp/work2/.rockbox/wps/Beta/Beta.wps"
( cd "$tmp/work2" && zip -q "$site/beta.zip" .rockbox/themes/Beta.cfg .rockbox/wps/Beta/Beta.wps )

python3 - "$tmp" <<'PY'
import gzip, sys
tmp = sys.argv[1]
packed = bytes(range(256)) * 37 + bytes(128)  # 9600 bytes
open(f"{tmp}/data/previews/1001.1bpp.gz", "wb").write(gzip.compress(packed, mtime=0))
PY

sha1001=$(shasum -a 256 "$data/offline/1001.zip" | awk '{print $1}')
sha1002=$(shasum -a 256 "$data/offline/1002.zip" | awk '{print $1}')
site_url="file://$site/beta.zip"
{
    printf 'id\tname\tauthor\tbytes\tlicence\tversion\timage\tarchive\tsha256\tdescription\n'
    printf '1001\tAlpha\tAnn Author\t1234\tCC-BY-SA 4.0\t1.2\tx.png\tfile://%s/nothing.zip\t%s\tA small theme.\n' "$site" "$sha1001"
    printf '1002\tBad\tBob\t99\t-\t1.0\tx.png\tfile://%s/nothing.zip\t%s\tNot allowed.\n' "$site" "$sha1002"
    printf '1003\tBeta\tBea\t2000\tPublic Domain\t2.0\tx.png\t%s\t-\tFrom the site.\n' "$site_url"
} > "$data/catalog.tsv"
printf '1001\n1002\n' > "$data/offline.txt"

run() { IRIDIUM_THEMES_DIR="$data" IRIDIUM_THEMES_STATE="$state" $tool "$@"; }

# list: rows, installed=0, total, ok at the end
out=$(IRIDIUM_THEMES_NO_NET=1 run list)
printf '%s\n' "$out" | grep -qx "1001${TAB}Alpha${TAB}Ann Author${TAB}1234${TAB}0" || fail "list row 1001: $out"
printf '%s\n' "$out" | tail -n 1 | grep -qx "ok${TAB}3" || fail "list total/ok: $out"
out=$(IRIDIUM_THEMES_NO_NET=1 run list 1)
printf '%s\n' "$out" | grep -qx "1002${TAB}Bad${TAB}Bob${TAB}99${TAB}0" || fail "list offset: $out"
printf '%s\n' "$out" | grep -q "1001" && fail "list offset returned the first theme"

# info
out=$(IRIDIUM_THEMES_NO_NET=1 run info 1001)
printf '%s\n' "$out" | grep -qx "name${TAB}Alpha" || fail "info name: $out"
printf '%s\n' "$out" | grep -qx "author${TAB}Ann Author" || fail "info author: $out"
printf '%s\n' "$out" | grep -qx "licence${TAB}CC-BY-SA 4.0" || fail "info licence: $out"
printf '%s\n' "$out" | grep -qx "version${TAB}1.2" || fail "info version: $out"
printf '%s\n' "$out" | grep -qx "description${TAB}A small theme." || fail "info description: $out"
printf '%s\n' "$out" | tail -n 1 | grep -qx "ok" || fail "info ok"
out=$(IRIDIUM_THEMES_NO_NET=1 run info 9999 || true)
printf '%s\n' "$out" | grep -q "^error${TAB}" || fail "unknown info must be an error: $out"

# preview
IRIDIUM_THEMES_NO_NET=1 run preview 1001 "$tmp/preview.bin" >/dev/null
[ "$(wc -c < "$tmp/preview.bin" | tr -d ' ')" = 9600 ] || fail "preview size"
out=$(IRIDIUM_THEMES_NO_NET=1 run preview 1002 "$tmp/p2.bin" || true)
printf '%s\n' "$out" | grep -q "^error${TAB}" || fail "missing preview must be an error: $out"

# get from the offline copy (no network) into a folder
IRIDIUM_THEMES_NO_NET=1 run get 1001 "$tmp/got" >/dev/null
[ -f "$tmp/got/.rockbox/themes/Alpha.cfg" ] || fail "get unpacked the theme cfg"
[ -f "$tmp/got/.rockbox/wps/Alpha/Alpha.wps" ] || fail "get unpacked the wps"
[ -f "$tmp/got/.rockbox/fonts/alpha.fnt" ] || fail "get unpacked the font"

# get uses the theme site first (file:// works with curl on this machine)
out=$(run get 1003 "$tmp/got3")
[ -f "$tmp/got3/.rockbox/themes/Beta.cfg" ] || fail "get from site did not unpack: $out"
grep -q "Beta" "$tmp/got3/.rockbox/wps/Beta/Beta.wps" || fail "get from site content"

# unsafe zip (file outside the theme folders) is refused
out=$(IRIDIUM_THEMES_NO_NET=1 run get 1002 "$tmp/badout" || true)
printf '%s\n' "$out" | grep -q "^error${TAB}" || fail "unsafe zip must be an error: $out"
[ ! -e "$tmp/badout/.rockbox/other/evil.cfg" ] || fail "unsafe member was written"

# job container: one file with its header and bytes
out=$(IRIDIUM_THEMES_NO_NET=1 IRIDIUM_THEMES_OUT="$tmp/out" run get 1001)
mkdir -p "$tmp/out"
out=$(IRIDIUM_THEMES_NO_NET=1 IRIDIUM_THEMES_OUT="$tmp/out" run get 1001)
printf '%s\n' "$out" | grep -q "^ok${TAB}$tmp/out/1001.theme" || fail "job get answer: $out"
[ -f "$tmp/out/1001.theme" ] || fail "container file missing"
head -n 1 "$tmp/out/1001.theme" | grep -qx "IRTHEME1" || fail "container magic"
grep -q "^F${TAB}6${TAB}themes/Alpha.cfg$" "$tmp/out/1001.theme" || fail "container header"
grep -q "^D$" "$tmp/out/1001.theme" || fail "container data marker"

# install into every profile under ROOT, and never replace a different file
root="$tmp/card"
mkdir -p "$root/.rockbox/themes" "$root/.rockbox-ipod6g/themes"
printf 'owner cfg\n' > "$root/.rockbox/themes/Alpha.cfg"   # different on purpose
out=$(IRIDIUM_THEMES_NO_NET=1 run install 1001 "$root")
printf '%s\n' "$out" | grep -qx "installed${TAB}5" || fail "install count: $out"
printf '%s\n' "$out" | grep -qx "kept${TAB}1" || fail "install kept count: $out"
printf '%s\n' "$out" | tail -n 1 | grep -qx "ok" || fail "install ok"
[ "$(cat "$root/.rockbox/themes/Alpha.cfg")" = "owner cfg" ] || fail "install overwrote a different file"
[ -f "$root/.rockbox/wps/Alpha/Alpha.wps" ] || fail "install did not add the wps"
[ -f "$root/.rockbox/themes/.iridium-theme-1001" ] || fail "install marker (stock)"
[ -f "$root/.rockbox-ipod6g/themes/Alpha.cfg" ] &&
    grep -q "Alpha" "$root/.rockbox-ipod6g/themes/Alpha.cfg" || fail "install did not fill the fork profile"
[ -f "$root/.rockbox-ipod6g/themes/.iridium-theme-1001" ] || fail "install marker (fork)"

# a second install of the same theme replaces nothing and keeps the owner's file
out=$(IRIDIUM_THEMES_NO_NET=1 run install 1001 "$root")
printf '%s\n' "$out" | grep -qx "installed${TAB}0" || fail "second install count: $out"
printf '%s\n' "$out" | grep -qx "kept${TAB}1" || fail "second install kept: $out"
[ "$(cat "$root/.rockbox/themes/Alpha.cfg")" = "owner cfg" ] || fail "second install overwrote"

# installed status now says 1
out=$(IRIDIUM_THEMES_NO_NET=1 IRIDIUM_THEMES_PROFILES="$root/.rockbox" run list)
printf '%s\n' "$out" | grep -qx "1001${TAB}Alpha${TAB}Ann Author${TAB}1234${TAB}1" || fail "installed marker in list: $out"

echo "test-iridium-themes: PASS"
