#!/bin/sh
# RepriseOS 0.5.5 exposes only 8 raw hook slots across all extensions. YouTube
# Music owns the Games/Apps list chosen vtable slot (0x0899c8a8) directly in
# DRAM without consuming a raw hook slot, so neither YouTube Music nor Get More
# can fall through to Apple's stock eApp loader when raw slots are saturated.
# extension-manager exposes a service and never claims the list site.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
ytm="$root/repriseOS-extensions/extensions/youtube-music"
em="$root/firmware/rvx/extension-manager"
shared="$root/repriseOS-extensions/extensions/shared/apps_list.h"
fail() { echo "FAIL: $*" >&2; exit 1; }

grep -q 'games_list_event' "$ytm/manifest.toml" &&
    fail "youtube-music still consumes a raw hook slot for games_list_event"
grep -q 'games_list_event' "$em/manifest.toml" &&
    fail "extension-manager still declares the Games/Apps list site"

# Zero manifests in our sources may consume a raw hook slot for games_list_event.
owners=$(grep -rl 'name = "games_list_event"' "$root/repriseOS-extensions/extensions" "$root/firmware/rvx" --include=manifest.toml | wc -l | tr -d ' ')
[ "$owners" = 0 ] || fail "$owners manifests still consume a raw hook slot for games_list_event"

grep -q 'apps_list_service' "$shared" || fail "shared apps_list.h has no service table"
grep -q 'APPS_LIST_ID_GET_MORE' "$shared" || fail "shared apps_list.h has no get-more id"
grep -q 'void (\*open_get_more)(void);' "$shared" || fail "service has no open_get_more"

grep -q '0x0899c8a8' "$ytm/app.c" ||
    fail "youtube-music does not target the Games/Apps list vtable slot"
grep -q '0x0812a070' "$ytm/app.c" ||
    fail "youtube-music does not guard the stock ScreenController_DispatchNamedEvent word"
grep -q 'rv_extension_service("extension-manager")' "$ytm/app.c" ||
    fail "youtube-music does not fetch extension-manager's service"
grep -q 'APPS_LIST_ID_GET_MORE' "$ytm/app.c" ||
    fail "youtube-music does not handle the get-more row"
grep -q 'app_install_list_hook' "$ytm/main.c" ||
    fail "youtube-music does not install its list event handler"
grep -q 'app_remove_list_hook' "$ytm/main.c" ||
    fail "youtube-music does not restore the vtable slot on unload"
[ "$(grep -c '\.unload = extension_unload' "$ytm/main.c")" = 3 ] ||
    fail "not every youtube-music descriptor restores the list vtable slot on unload"

grep -q 'static void open_get_more(void)' "$em/main.c" ||
    fail "extension-manager has no open_get_more service function"
grep -q 'extras_app_list_event' "$em/main.c" "$em/app.c" "$em/app.h" &&
    fail "extension-manager still has the old list event handler"
[ "$(grep -c '\.service = &apps_list_service' "$em/main.c")" = 3 ] ||
    fail "not every extension-manager descriptor exposes the service"

echo "test-apps-list-hook: ok"
