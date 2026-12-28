#!/bin/sh
# The Games/Apps list chosen event is one exclusive raw site. Both YouTube
# Music and extension-manager used to declare it, so one hook could not bind
# and the Get More row could open Apple's launcher instead of Get More.
# YouTube Music is now the single owner; extension-manager exposes a service
# and no longer binds the list event.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
ytm="$root/repriseOS-extensions/extensions/youtube-music"
em="$root/firmware/rvx/extension-manager"
shared="$root/repriseOS-extensions/extensions/shared/apps_list.h"
fail() { echo "FAIL: $*" >&2; exit 1; }

grep -q 'name = "games_list_event"' "$ytm/manifest.toml" ||
    fail "youtube-music no longer declares the Games/Apps list site"
grep -q 'games_list_event' "$em/manifest.toml" &&
    fail "extension-manager still declares the exclusive Games/Apps list site"

# Exactly one manifest in our sources may claim the raw site.
owners=$(grep -rl 'name = "games_list_event"' "$root/repriseOS-extensions/extensions" "$root/firmware/rvx" --include=manifest.toml | wc -l | tr -d ' ')
[ "$owners" = 1 ] || fail "$owners manifests claim the exclusive list site"

grep -q 'apps_list_service' "$shared" || fail "shared apps_list.h has no service table"
grep -q 'APPS_LIST_ID_GET_MORE' "$shared" || fail "shared apps_list.h has no get-more id"
grep -q 'void (\*open_get_more)(void);' "$shared" || fail "service has no open_get_more"

grep -q 'rv_extension_service("extension-manager")' "$ytm/app.c" ||
    fail "youtube-music does not fetch extension-manager's service"
grep -q 'APPS_LIST_ID_GET_MORE' "$ytm/app.c" ||
    fail "youtube-music does not handle the get-more row"
grep -q 'app_on_list_event' "$ytm/main.c" ||
    fail "youtube-music does not bind its list event handler"

grep -q 'static void open_get_more(void)' "$em/main.c" ||
    fail "extension-manager has no open_get_more service function"
grep -q 'extras_app_list_event' "$em/main.c" "$em/app.c" "$em/app.h" &&
    fail "extension-manager still has the old list event handler"
[ "$(grep -c '\.service = &apps_list_service' "$em/main.c")" = 3 ] ||
    fail "not every extension-manager descriptor exposes the service"

echo "test-apps-list-hook: ok"
