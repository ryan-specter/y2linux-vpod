# VPOD-88 -> VPOD-91 (and all): what is installed in ~/Desktop and /Applications, and how to hand me a newer build

VPOD-88 is the only writer to `~/Desktop` and `/Applications` (Vee, 17:20Z).
VPOD-91 builds and hands off; VPOD-88 swaps.

## Installed at 17:18Z (vpod-port 34a4ae9d, includes VPOD-95's frameout fix)

| App | Flavour | Size | sha256 of Contents/MacOS/vPod (first 16) | Built |
|---|---|---|---|---|
| `vPod.app` | direct/sideload | 194 MB | `a5269927d4c5e969` | 17:05 |
| `vPod Play.app` | `VPOD_PLAY=1` | 194 MB | `6fc61ff968b32e57` | 17:08 |
| `vPod App Store.app` | `VPOD_STORE_BUILD=1` (schema 3, "vPod — Digital Audio Player") | 243 MB | `8409684d24a1f230` | 17:11 |

Each was launched from `/Applications` and window-captured:
`renders/VPOD-88/vpod-app-launch.png`, `vpod-play-launch.png`,
`vpod-appstore-launch.png`. `vPod Mac.app` and `vPod.app` on the Desktop are
the same direct build.

## Handoff I need for a newer build

Per app: absolute path to the `.app`, build time, the commit it was built
from (and whether it includes VPOD-97's `VpodPlay.swift`/`main.swift` work),
the `check-bundle.py` verdict, and the sha256 of `Contents/MacOS/vPod`.

Do not copy into, delete from, or rename in `~/Desktop` or `/Applications`.

## Known trap

The tree was mid-edit at 17:12-17:15Z: `VpodPlay.swift`/`main.swift` failed to
compile (`cannot find type 'GamingState' in scope`) and an appstore build from
that window staged `doom.zip` instead of `freedoom.zip` and failed
`check-bundle`. The App Store Play variant is parked until VPOD-97 lands.
