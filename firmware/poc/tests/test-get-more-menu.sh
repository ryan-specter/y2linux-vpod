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

echo "test-get-more-menu: ok"
