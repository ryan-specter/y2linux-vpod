#!/bin/sh
# Get More lists Click-wheel Games on Classic and Reprise packages, and the
# RepriseOS install rows when the Reprise body is present.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }
c="$poc/podium-conduit.c"

grep -q 'menu_add(m, "Click-wheel Games"' "$c" ||
    fail "Get More does not list Click-wheel Games"
grep -q 'menu_add(m, "RepriseOS Extensions"' "$c" ||
    fail "Get More does not list RepriseOS Extensions"
grep -q 'menu_add(m, "RepriseOS Apps"' "$c" ||
    fail "Get More does not list RepriseOS Apps"
grep -q 'menu_add(m, "RepriseOS Games"' "$c" ||
    fail "Get More does not list RepriseOS Games"
grep -q 'package_has_osos()' "$c" ||
    fail "Click-wheel Games is not gated on Classic/Reprise firmware"
# The old nested Get Games page hid Click-wheel Games one level down.
grep -q 'menu_add(m, "Get Games"' "$c" &&
    fail "Get More still hides games behind Get Games"
grep -q 'extras_catalog_page(p, in, "clickwheel", "Click-wheel Games")' "$c" ||
    fail "Click-wheel Games does not open the clickwheel catalog"
grep -q 'menu_add(m, "Update Extensions"' "$c" ||
    fail "Get More does not list Update Extensions"
grep -q 'update_extensions_page(p, in)' "$c" ||
    fail "Update Extensions does not open its page"
grep -q -- '--update-all' "$c" ||
    fail "Update Extensions does not run --update-all"
grep -q 'menu_add(m, "Erase as FAT32"' "$c" &&
    fail "Developer menu still calls the default erase Erase as FAT32"
grep -q 'const char \*title = mac ? "Erase as HFS+" : "Erase"' "$c" ||
    fail "default erase page is not titled Erase"
grep -q 'Click start to begin, then connect to your computer ' "$c" ||
    fail "ready fallback copy is missing"
r="$poc/podium-radio.c"
grep -q '"Update Extensions"' "$r" || fail "Quick Menu Get More has no Update Extensions"
grep -q -- '"--update-all", NULL, NULL' "$r" || fail "Quick Menu Update Extensions calls --update-all"
grep -q '"rockbox"' "$r" || fail "Quick Menu does not check staged Rockbox add-ons"
m="$poc/../rvx/extension-manager/main.c"
grep -q 'update_extensions()' "$m" || fail "RepriseOS Get More has no Update Extensions action"
grep -q 'JOB_OP_UPDATE' "$m" || fail "RepriseOS Get More does not use JOB_OP_UPDATE"
grep -q 'JOB_OP_UPDATE = 40' "$poc/../../repriseOS-extensions/extensions/shared/job.h" ||
    fail "JOB_OP_UPDATE is not 40"
grep -q '{ 40, 2, "--update-all"' "$poc/../runner/s5l8702.c" ||
    fail "runner does not map op 40 to --update-all"

echo "test-get-more-menu: ok"
