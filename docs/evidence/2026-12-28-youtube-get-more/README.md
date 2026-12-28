# YouTube Music and Get More on one exclusive list hook (2026-12-28)

## Fault

Both `youtube-music` and `extension-manager` declared the manifest raw site
`games_list_event` (vtable `0x0899c8a8`, expected `0x0812a070`), an exclusive
Games/Apps list chosen-event hook. Only one filter can bind an exclusive site.
With both installed, the second bind failed with `RV_CONFLICT`, so the Get More
row in the stock Apps/Games lists could fall through to Apple's launcher (or do
nothing), while YouTube Music's row worked.

## Fix

- `repriseOS-extensions/extensions/shared/apps_list.h` (new): declares
  `APPS_LIST_ID_YOUTUBE` (`youtube-music`), `APPS_LIST_ID_GET_MORE` (`get-more`)
  and `struct apps_list_service { void (*open_get_more)(void); }`.
- `repriseOS-extensions/extensions/youtube-music/app.c`: the single list-event
  handler now recognizes both rows. `youtube-music` keeps its existing path.
  `get-more` fetches `rv_extension_service("extension-manager")` and calls
  `open_get_more` (the event is consumed either way, so Apple's launcher does
  not run). Other rows continue with `rv_hook_next`.
- `firmware/rvx/extension-manager/main.c`: removed the list hook and the
  `[[site]]` manifest entry; `open_get_more()` is exported through
  `apps_list_service` in all three descriptors (`in_apps`, `in_extras`,
  `extension_off`). Version 0.6.1. `app.c`/`app.h` lost the old hook handler.
- `apps_list.h` is copied beside both extensions by `tools/build-rvx` (shared
  tree) and included with `-I../shared` in their Makefiles.

## Built artifacts (not yet copied into the guest seed)

Built with SDK `firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0` in
`vpod-arm:soft`:

```sh
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
    --cross /usr/bin/arm-linux-gnueabi- repriseOS-extensions/extensions/youtube-music
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
    --cross /usr/bin/arm-linux-gnueabi- firmware/rvx/extension-manager
```

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `repriseOS-extensions/extensions/youtube-music/build/youtube-music.rvx` (0.5.4) | 35,308 | `afcd8bb34c8364286bf76af971a56b2bb7234fc182eb19088a1dad27a8d61768` |
| `firmware/rvx/extension-manager/build/extension-manager.rvx` | 20,148 | `c1e881f927e5841215075ad71b6150cf43bea71e9232efdc4c9163edb8819426` |

`extension-manager.rvx` manifest version 0.6.1 and has no `games_list_event`
site; `youtube-music.rvx` is bumped to 0.5.4 and keeps the single site (the
packer prints its expected "raw site ... ask for a core site" advisory). No ABI
warnings; both link ARMv5 helpers (`arm-linux-gnueabi-`).

## Verification run

Clean rebuild on 2026-12-28 12:46Z in Colima `vpod-arm:soft` produced the
exact hashes in the table above (35,308 bytes YouTube Music 0.5.4 and 20,148
bytes extension-manager 0.6.1). `strings` on the built files shows version
`0.5.4` with `games_list_event` in `youtube-music.rvx`, and version `0.6.1`
with no `games_list_event` in `extension-manager.rvx`.

In Colima:

| Command | Result |
| --- | --- |
| `sh firmware/poc/tests/test-apps-list-hook.sh` | PASS |
| `sh firmware/poc/tests/test-youtube-entrypoint.sh` | PASS (row count refreshed to 5 downs) |
| `sh firmware/poc/tests/test-get-more-menu.sh` | PASS |
| `sh firmware/poc/tests/test-extension-catalog.sh` (gcc:13, has curl) | PASS |
| `sh firmware/poc/tests/test-own-extensions.sh` (vpod-build) | PASS |
| `sh firmware/poc/tests/test-youtube.sh` | PASS |
| `sh firmware/poc/tests/test-youtube-lists.sh` | PASS |
| `sh firmware/poc/tests/test-youtube-reasons.sh` | PASS |
| `sh firmware/poc/tests/test-youtube-ui.sh` | PASS |
| `cc -Wall -Wextra -Werror -I../shared test.c` in `youtube-music/` (host test) | PASS (`test_ytm_state: PASS`) |

`test-extension-catalog.sh` needs `curl`, which `vpod-build` lacks; run it in
`gcc:13`. The entrypoint test in `vpod-build` had a stale six-down count; the
test environment has no FM row, so YouTube Music is the sixth row (five downs).

Both built RVX were also copied to the ignored staging folder
`firmware/.cache/rvx-staged/` with the same SHA-256 values. The release/FM
lane packaged them into the guest seed and own catalog in commit `1ef49e9d`;
the seed files now match the two SHA-256 values above, and `REPRISE-VERSION`
and `MANIFEST.sha256` were updated there.

## Live Y2

Read-only check at 12:45-12:50Z: the guest is RepriseOS 0.5.5 (API 2.21, which
provides `rv_extension_service`), running in `reprise` mode. The live seed
`/data/podium/guest/classic/extensions/` still had the old 35,120-byte YouTube
Music and 19,848-byte extension-manager; the earlier 12:33Z seed update copied
`y2-radio.rvx` but not these two. `emulator.log`, `conduit.log` and `runner.log`
had no `RV_CONFLICT` or `games_list_event` messages.

The two new RVX were copied to `/tmp/youtube-agent/` on the Y2 (md5
`3a800ed09aff85edf9eb912d770c465e` YouTube Music, `7db884e23a0975444899eecbac05020a`
extension-manager). The live seed publish and guest restart could not run
because `/data/podium/LOCK` was held first by `buffy-y2-test` (12:33Z) and then
by `usb-eject-speed verify` (13:05Z) while other agents tested USB. An install
attempt waited for the lock, saw it free briefly at 13:12:17Z, then found it
re-taken by `usb-eject-speed verify` before the guest could be stopped. No live
Y2 files or guest state were changed. **The live Y2 check is not verified.**

The release lane can run these checks when the next guest restart happens:
1. Apps/Get More opens the Get More page (not Apple's launcher).
2. Extras/YouTube Music opens the YouTube Music page.
3. Runner/emulator log has no `RV_CONFLICT` for `games_list_event`.
