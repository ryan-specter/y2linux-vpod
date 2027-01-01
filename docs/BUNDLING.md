# Firmware bundling policy

Every vPod and vPod Play build carries the same firmware payloads. A
**self-installed** build boots RepriseOS by default. A **store** build (App
Store, Play Store) is a working Rockbox 4.0 stable digital audio player
emulator out of the box: it boots Rockbox (with its forks selectable), keeps the
Classic payload undisclosed, lists no click-wheel catalog and no preinstalled
games, and reveals the RepriseOS guest only when the user supplies a
`reprise.bin` of their own. vPod Play skips the Classic GUI entirely: it launches
in and out of games, and its store build lists RepriseOS homebrew games only
(install from file).

The policy is written once in [tools/bundle-policy.json](../tools/bundle-policy.json)
and checked by [tools/check-bundle.py](../tools/check-bundle.py). Every build
script runs that check on its finished artifact and fails the build when the
artifact does not match this document.

## Which targets are which

| Target | Variant | Class | Default guest | Bundle |
| --- | --- | --- | --- | --- |
| macOS (download, `.dmg` / `.app`) | `direct` | self-installed | RepriseOS | full firmware set |
| macOS App Store | `appstore` | store | Rockbox | same payload set, Rockbox + forks, store copy |
| Windows (zip) | `direct` | self-installed | RepriseOS | full firmware set |
| Linux (tar / package) | `direct` | self-installed | RepriseOS | full firmware set |
| Alpine ARMv7 (`apk`) | `direct` | self-installed | RepriseOS | full firmware set |
| Android (sideload `.apk`) | `direct` | self-installed | RepriseOS | full firmware set |
| Android Play Store | `play` | store | Rockbox | same payload set, Rockbox + forks, store copy |
| iOS sideload / development | `direct` | self-installed | RepriseOS | full firmware set |
| iOS AltStore / sideload (JIT) | `altstore` | self-installed | RepriseOS | full firmware set |
| iOS jailbreak | `jailbreak` | self-installed | RepriseOS | full firmware set |
| iOS App Store | `appstore` | store | Rockbox | same payload set, Rockbox + forks, store copy |
| Iridium / Y2 (flash package, Reborn app) | `direct` | self-installed | RepriseOS | full firmware set |
| Y2 Reborn SDK | `direct` | self-installed | RepriseOS | full firmware set |
| Y1 (Nugget OS app) | `direct` | self-installed | RepriseOS | full firmware set |
| Web | `direct` | self-installed | RepriseOS | full firmware set |

vPod Play is the same codebase with the games-only shell; it is a flavour, not
a class. A vPod Play build follows the rule of the target it is built for: a
direct macOS or Windows vPod Play bundles the full firmware set and boots
RepriseOS exactly like vPod, and an App Store or Play Store vPod Play bundles
Rockbox and its forks and boots Rockbox. There is no "Play" exception in either
direction.

## What a self-installed build carries

A self-installed package must not be a stub the user has to finish. It
contains, from the canonical inputs in `firmware/`, and it boots **RepriseOS**
(the stock `osos.bin` stays available as the RepriseOS toggle's off body):

| Item | Required | Why |
| --- | --- | --- |
| `reprise.bin` | ≥ 1,000,000 B | RepriseOS guest body, the default boot |
| `osos.bin` | ≥ 1,000,000 B | unencrypted iPod Classic 2.0.5 OS, the RepriseOS toggle's off body |
| RepriseOS extension set (`.rvx`, 12 or more) | each ≥ 1 KB | the guest boots with its extensions |
| Rockbox build (`rockbox.bin` / `rockbox.ipod`) | ≥ 500,000 B | Rockbox guest |
| Rockbox forks (RockPod and PodBox) | both, ≥ 500,000 B each | every fork the fork picker offers |
| Click-wheel game catalog (`catalog-clickwheel.tsv`) | ≥ 1 KB | Get More / Add More works offline |
| Preinstalled RepriseOS homebrew games (`games-reprise/*.zip`) | the set (2048 and the rest) | the player is ready to play on first launch |
| Classic firmware resource | ≥ 10 MB | push-button boot; macOS `Firmware-38.9.0.5`, Android `classic-rsrc.img` |

### Preinstalled games

Every vPod and vPod Play build preinstalls the free RepriseOS homebrew set from
`games/reprise` — 2048, Bounce, Dice, Doom, Gravity Defied, Invadrox and
Spacerocks — on the guest drive under `/Reprise/Games` (apps such as Dice go to
`/Reprise/Apps`). `tools/games-preinstall` is the one staging step: a build runs
it into `games-reprise/` in the artifact, and the host's drive helper installs
those packages the first time a guest drive is prepared (a game already on the
drive is left alone, so a newer copy the owner installed stays).

The Classic's own default games (iPod Quiz, Klondike, Vortex) are built into the
firmware and appear on every self-installed build; a store build never exposes
or preinstalls an Apple-owned title.

The canonical sources are `firmware/stage-manifest.json` and
`firmware/latest-inputs.json`. A missing required file fails the build with the
item named; a build script never downgrades it to a warning, and a package that
comes out smaller than this is a regression.

Optional items that travel with the firmware when present: `Preferences.seed`,
`make-photos.py`, `latest-inputs.json`, `MANIFEST.sha256`.

## What a store build carries

An App Store or Play Store variant is the working player first: free and
open-source **Rockbox 4.0 stable** runs as soon as the app opens, with themes.

A store build carries **the same firmware payloads as every other build** —
`reprise.bin`, `osos.bin`, the `.rvx` extension set and the Classic resource —
undisclosed, plus:

| Item | Required | Why |
| --- | --- | --- |
| Rockbox build (`rockbox.bin` / `rockbox.ipod`) | ≥ 500,000 B | the default guest: audio, themes, plugins, games |
| Rockbox forks (RockPod and PodBox) | both, ≥ 500,000 B each | every fork the fork picker offers |
| Preinstalled RepriseOS homebrew games (`games-reprise/*.zip`) | the set (2048 and the rest), with `freedoom.zip` in place of Doom | the player is ready to play on first launch |
| `store-copy.json` | the mandatory listing copy | names the app and its guests for the store |

A store build ships the same homebrew set with the Doom package **renamed to
Freedoom**: it contains Freedoom, never the commercial WAD, so the store listing
calls it Freedoom. `tools/games-preinstall
--variant store` writes `freedoom.zip` with the manifest `Name` rewritten to
Freedoom, and a store build's homebrew catalogue (`games-homebrew.json`) carries
the same title. On the drive, a store build also removes any Apple-owned
click-wheel title (Vortex, iPod Quiz, Klondike, iQuiz, Reversi, Chinese
Checkers, Texas Hold'em) and renames an older Doom manifest to Freedoom.

It carries none of:

- the click-wheel game catalog: `catalog-clickwheel.tsv`, `catalog-v1.json`,
  `catalog-v2.json` (a store build lists no click-wheel archive mirror);
- click-wheel game packages or `.ipg` archives: `games/clickwheel-games/*`,
  `*.ipg` (Apple-owned click-wheel games such as Vortex, iPod Quiz and Klondike
  are never exposed, and a click-wheel game installs from a local file).

The bundled Classic payload is not shown anywhere in the store UI; the guest
option is called **RepriseOS** and appears only after the user imports their
own `reprise.bin` — the file they supply — which unlocks it for boot. Non-store
builds bundle `osos.bin` and RepriseOS as before and boot RepriseOS by default.

### Store naming and the RepriseOS unlock

Store builds are user-facing products under the store-safe names; the guest
option is called **RepriseOS**, never "iPod Classic", and the store copy never
mentions "iPod", "iPod classic", "osos" or "2.0.5". The canonical copy lives in
[tools/store-copy.json](../tools/store-copy.json) and is shipped inside the
build as `store-copy.json`:

- **Description:** "Digital audio player emulator with support for Click Wheel Games"
- **Default guest:** Rockbox (PodBox and RockPod are the selectable forks)
- **Unlocked guest:** RepriseOS, after importing a `reprise.bin`

`tools/check-bundle.py` enforces it on every store artifact: the
`store-copy.json` inside must carry that exact description and
`default_guest: "Rockbox"`, and the app metadata (`store-copy.json`,
`Info.plist`, `AndroidManifest.xml`, `strings.xml`) is scanned for the policy's
`forbid_terms` (`ipod`, `apple`, `osos`, `2.0.5`).

### vPod Play store variants are RepriseOS-first

vPod Play is the games product, so its store variants use the `store-play`
class (check with `--flavour vpod-play`):

- **Default guest: RepriseOS** — the Play build boots RepriseOS internally
  because it plays RepriseOS homebrew games and click-wheel games installed
  from a zip. Rockbox is not offered in vPod Play (Rockbox stays selectable in
  the regular vPod builds alongside RepriseOS).
- The homebrew catalog is on in store Play: titles install and update in-app.
  Click-wheel titles come only from a user-provided file (no click-wheel
  archive mirror, no preinstalled Apple-owned games).
- The same payload set is bundled undisclosed, and the same store-copy naming
  and Apple-free rules apply (App Store strict; Play naming allowed but kept
  clean).

### RepriseOS is the iPod Classic firmware

In every build the Classic guest is RepriseOS (with the bundled `osos.bin`
body as the stock option in non-store builds). In a regular App Store build
the guest is hidden until the user imports a firmware file — a bare
`reprise.bin` or an unencrypted `osos.bin` zip both unlock it — and it is then
listed under the store-safe name (RepriseOS in App Store builds, iPod Classic
in sideload/AltStore builds). Store listing identity is a Rockbox digital
audio player emulator; Rockbox fork selection stays available in regular vPod.

### App Store is Apple-free; Play Store is allowed to name them

- **App Store variants (`ios/appstore`, `macos/appstore`) are strict**: a hit
  on any `forbid_terms` word in app metadata fails the build. Apple and iPod
  are never named anywhere a user can see.
- **Play Store (`android/play`) is allowed to name Apple and iPod** in store
  listing material; the checker reports the same term scan as a `WARN` for the
  Play variant rather than a failure. The in-app copy is kept clean anyway
  (`VpodSystems` labels the Classic guest "RepriseOS" in store builds).
- The Play shelf never filters by Apple-owned titles: store builds ship no
  click-wheel titles at all (Apple-owned games such as Vortex, iPod Quiz and
  Klondike are never bundled), and the store Play shelf lists only the
  RepriseOS homebrew games it installs from a local file.

The import flow is the same on every store host:

1. **RepriseOS firmware** — Settings & Developer offers *Import RepriseOS
   Firmware…*, which accepts a `reprise.bin` the user already has (no download
   in the app). It is stored in the app's own folder and added to the guest
   drive; the RepriseOS row then appears in the guest picker. The stock
   `osos.bin` is not a store concept and has no store import path.
2. **Rockbox forks** — a Rockbox or fork zip still installs through the same
   Developer Menu import.
3. **Game zips** — the import control accepts a click-wheel `.zip` or a
   RepriseOS `.ipg` homebrew package and installs it into the guest drive.

The same import shape is described for store builds in
[docs/GUEST-RESTART-NOTICES.md](GUEST-RESTART-NOTICES.md) (the
`firmware-update` / `game-install` rows): an announced restart, never a silent
one. Store builds keep online catalog and online update code switched off
(`VPOD_STORE_BUILD=1`), so an unrestricted copy of the same binary never leaks
a download path into the store variant.

## Enforcing it in a build

```sh
tools/check-bundle.py --target macos  --variant direct   --path "vPod.app"
tools/check-bundle.py --target macos  --variant appstore --path "vPod.app"
tools/check-bundle.py --target android --variant play   --path vPod.apk
tools/check-bundle.py --target ios    --variant altstore --path vPod.app
tools/check-bundle.py --target macos  --variant direct  --path vPod.zip --json
```

The checker reads a directory, a zip/apk, or a tar archive. It exits 0 when the
artifact conforms, 1 when it does not (each unmet requirement or forbidden file
is printed), and 2 when the policy has no such target or variant — so a typo
in a build script cannot pass a build.

Each host build script calls it as the last step before the artifact is named:

- macOS: `platform/macos/build.sh` — after assembling the `.app`, before the DMG.
- Android: `platform/android/build.sh` — `--target android --variant
  direct|play` on the finished apk.
- iOS: `platform/ios/build.sh` — `--target ios --variant
  direct|altstore|jailbreak|appstore` on `.build/vPod.app`.
- Windows / Linux / Alpine / Y2 / Reborn / Y1 / web: the same call with the
  matching `--target` and `--path` (handoff notes carry the exact line).

`tools/test-check-bundle.sh` is the offline test: a complete bundle passes, a
bundle missing `osos.bin` or a fork build is refused, a store bundle passes
with the payload set, Rockbox and its forks and is refused without Rockbox or
without the bundled payload, a store bundle shipping the click-wheel catalog
is refused, a store copy naming the iPod or carrying another description is
refused, a Play apk with the payload set passes and one carrying the catalog
is refused, and the iOS `altstore` variant follows the self-installed rule.
