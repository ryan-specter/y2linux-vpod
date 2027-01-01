# vPod for Y2Reborn / Y2Linux — installable application

vPod, the iPod Classic emulator, as an installable application for Y2Reborn /
Y2Linux (the app SDK that ships from Beta 9.3.80 and the Beta 10 store). The
same shared runner that powers vPod everywhere else runs the guests; the
application is a Phase A full-access, hand-installed app, because the card
drive the iPod uses needs full access (`files` is read-only for sandboxed apps
and `music` writes only the app's own `App Music/<id>` folder).

## Install

1. Copy the folder `Apps/vpod/` onto the Y2's Internal Storage or SD card, so
   you have `Apps/vpod/manifest.json`.
2. On the player: hold **Back** on Home, choose **vPod**, then **Install**.
   The player shows the full-access ask, because the app runs the emulator and
   its drive with the player's own permissions. The app folder is about 51 MB.
3. Open vPod from the app drawer (hold **Back** on Home). Update: copy the new
   folder over `Apps/vpod`, then hold Select on the app and choose **Update**.

## What it does today

- The first start asks where vPod keeps its files: the whole microSD card
  (recommended), a folder on the card, or the app's own storage. The chosen
  place is the iPod drive; only `.vpod-store/` inside it belongs to vPod, and
  nothing outside the chosen drive is ever touched. A fresh start is only ever
  an answer you type at that question.
- The guest boots the **iPod Classic** entry, powered by RepriseOS (the
  RepriseOS toggle decides reprise.bin or osos.bin, the same one Iridium's
  Settings > Developer uses). Rockbox 4.0, RockPod and PodBox boot by passing
  their body file to `vpod-app` (see below) until the app's own launch menu
  ships.
- `--import-media` ingests tracks into the chosen drive the iTunes way;
  the USB passthrough hook keeps Y1/Y2 disk and USB passthrough working over
  regular Y2Linux when the raw gadget is free.
- The Quick Menu chord is Menu/Back + Play/Pause; holding Back about a second
  leaves the app the Reborn way.

```sh
# from a shell over Wi-Fi SSH (the app is installed under the player's own storage)
vpod-app rockbox/rockbox.bin      # boot the Rockbox 4.0 guest
vpod-app --print-env              # print the launch environment and exit
```

## What is not in this package yet

- **The frame presenter (the app's own screen).** The runner draws the guest's
  320x240 frames into its `IPF1` frame stream; the piece that reads that
  stream, draws it inside the app's 480x360 surface, forwards the `IPE1`
  events and maps the SDK's wheel and button events to the runner's input
  bytes (`vpod-y2reborn-input` covers the event mapping; the drawing half
  against `sdk/c/y2program.h`) is built by the Y2Reborn SDK lane and lands in
  `vpod-app` in a later package. Until it lands, a start boots the runner and
  the audio/USB paths run, but the screen shows Reborn's own surface.
- Nothing here has run on a Y2 yet: the package is host-built and
  policy-checked. What was checked is in `BUILD-PROVENANCE.md`; what was not
  is named there too.

## Contents

| Path | What it is |
|---|---|
| `manifest.json` | app SDK manifest, schema 1, `id: vpod`, full access |
| `vpod-app` | the app entry: points the shared launcher at this folder |
| `vpod-y2reborn-launch` | the shared launch wrapper (storage, modes, onboarding) |
| `vpod-y2reborn-usb-hook` | USB passthrough hook (podium-port + UDC handoff) |
| `vpod-y2reborn-input` | SDK event to runner byte mapping |
| `runner/runner-y2` | the Classic machine (ARMv7, static) |
| `tools/podium-library` | iTunes-style library builder for the chosen drive |
| `firmware/guest/classic-2.0.5/` | RepriseOS 0.5.5 body, osos 2.0.5 body, the extension set |
| `rockbox/` | Rockbox 4.0, RockPod and PodBox bodies for iPod classic |
| `games-reprise/` | the preinstalled homebrew game set (2048 and the rest) |
| `catalog-clickwheel.tsv` | the click-wheel game catalog |
| `icon.png`, `LICENSE` | the app's picture and the licences that travel with it |

The Classic firmware resource (`Firmware-38.9.0.5`, from the iPod software
package) is not carried in git: it rides with the release assets of the
repositories that publish it, and the on-device RepriseOS install path fetches
it from there.

## Rebuild it

The package root (the folder that holds `Apps/`) carries `BUILD-RECIPE.md`
with every command, and `BUILD-PROVENANCE.md` names the exact sources and
checks behind this copy.
