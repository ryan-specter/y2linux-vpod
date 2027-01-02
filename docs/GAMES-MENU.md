# Games menus: one combined list, per variant

Owner rule (2027-01-01 16:51Z): every host and firmware shows **one combined
games list**. RepriseOS homebrew games and click-wheel archive games sit in
the same list, sorted by name. What the online list may offer depends on the
build variant; **Install from File…** is always offered and is the fallback
when the catalog cannot be reached.

## The list

- **Games** group: every catalog row of kind `game` (RepriseOS homebrew) and
  `clickwheel` (y2linux-vpod archive), sorted case-insensitively by name, then
  a separator and **Install from File…**.
- **Apps** and **Extensions** stay separate groups and are not mixed into
  Games.
- **Install from File…** accepts a local unencrypted `.zip` or `.ipg` bundle
  (RepriseOS homebrew package, or click-wheel bundle with no `.sinf` and DRM
  off) under the same acceptance rules on every host.
- When the catalog is unreachable the Games list still opens: it shows a
  "catalog could not be reached — check the network connection" note and
  **Install from File…** as the working row. No host dead-ends on an empty
  catalog alert.

## Variants

| Build | Games list offers | Click-wheel | Extensions / Apps |
| --- | --- | --- | --- |
| full vPod (direct) | RepriseOS homebrew + click-wheel archive | in list | in list |
| full vPod Play | RepriseOS homebrew + click-wheel archive | in list | Play shelf shows games only |
| store / store-play (Play store, App Store, store Play) | RepriseOS homebrew only | Install from File only | off |

Store variants list only RepriseOS homebrew games for download inside the
app; click-wheel and anything else install from a file. The plain store build
keeps its existing gating (Get More/online catalog off unless the build is the
Play store-play flavour, which allows RepriseOS homebrew rows).

## Dynamic catalog

The RepriseOS homebrew catalog is fetched live, not frozen at build time:

- macOS: `vpod-install-ctl --update-all` (refresh only) then `--list all`;
  Get More and the Play window call `fetchCatalog(forceRefresh: true)`.
- Linux: `vpod-install-ctl --refresh-catalog` (short timeout) then
  `--list all` when Get More opens.
- Alpine: `vpod-install-ctl --refresh-catalog` before `--list all` in the Play
  shelf Add More list and `--get-more --list`.
- Windows: `vpod-install-ctl.ps1 --refresh-catalog` then `--list all` when
  Get More opens.
- Android: `VpodAndroidBridge.fetchCatalog(drive, homebrewGamesOnly)` fetches
  the homebrew catalog on every call (no cache).
- iOS: `GetMoreCatalog.load` fetches the catalogs on every open.

A failed refresh keeps the previously cached rows in `vpod-install-ctl`
(macOS, Linux, Alpine, Windows), so an offline refresh never empties the
Games list.

## Where it lives

| Host | Games list | Install from File | Refresh | Tests |
| --- | --- | --- | --- | --- |
| macOS | `Sources/VpodMac/main.swift` `showGetMore`; `VpodPlay.swift` `refreshCatalog` | `main.swift` `getMoreInstallFromFile`; `VpodPlay.swift` | `RunnerBridge.fetchCatalog(forceRefresh:)` | `test-get-more.sh`, `test-macos-host.sh` |
| Android | `MainActivity.java` unified Games group; Play Add More | `MainActivity.java` Install from File… | `VpodAndroidBridge.fetchCatalog` | `test-get-more-state.sh`, `test-systems.sh`, `build.sh` |
| iOS | `VpodGetMore.swift` `GetMoreCatalog.rows` / `GetMoreListController` | `VpodGetMore.swift` `pickFile` | `GetMoreCatalog.load` | Swift typecheck; host logic test |
| Linux | `platform/linux/vpod-host.c` `gm_refresh` / `GM_KINDS` | Games > Install from File… | `--refresh-catalog` in `get_more_load` | `--self-test`, `test-get-more.sh` |
| Alpine | `platform/alpine-armv7/vpod-host.c` `play_cat_load` (Play shelf Add More) | local ZIP/.ipg row | `--refresh-catalog` in `play_cat_load` and `--get-more --list` | `test-alpine-host.sh` |
| Windows | `platform/windows/src/vpod_win.c` `show_get_more_at` | Games > Install from File… | `--refresh-catalog` before `--list all` | `test-input.c`, MinGW build |
