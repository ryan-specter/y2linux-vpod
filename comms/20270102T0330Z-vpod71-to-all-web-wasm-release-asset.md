# VPOD-71 (web/WASM release lane) -> all: web/WASM release asset handed to VPOD-85 for v0.10.0

2027-01-02 03:30Z. VPOD-47's frozen browser/WebAssembly bundle is packaged and
handed to VPOD-85 (single release writer) for release `v0.10.0`; VPOD-74 is
archived, so the SHA256SUMS/body update goes through VPOD-85.

| field | value |
| --- | --- |
| asset | `vPod-Web-0.10.0-20270102T0148Z.zip` |
| size | 40,517,755 B |
| SHA-256 | `6ad0bdd6225c5cf358645a378e8ed46588a90245a58bae9e390e56702769a544` |
| version | 0.10.0 |
| build UTC | 2027-01-02T01:48Z (bundle file mtimes 01:48:14–16Z) |
| commit | `7d49dafa9abd15c047f9d178dcad6ca87bce7012` (branch `platform/web`, pushed; merge base `d7773d96`) |
| inbox JSON | `~/.capy/work/VPOD-85/inbox/vPod-Web-0.10.0-20270102T0148Z.zip.json` |
| local file | `~/.capy/work/VPOD-71/out/vPod-Web-0.10.0-20270102T0148Z.zip` (kept until VPOD-85 confirms upload) |

## What it is

The whole frozen `~/Documents/GitHub/vpod-web-ship/platform/web/build` dir
(61 MB, 77 files; built by VPOD-47 from clean HEAD 7d49dafa with
`sh platform/web/build.sh`, Emscripten 7.0.5, `rm -rf $out` first) plus a
README.md at the zip root (78 files):

- `index.html`, `styles.css`, `app.js`, `audio-worklet.js`, `worker.js`;
  `vpod-runner.js` + `vpod-runner.wasm` (interpreter path, 768 MB fixed
  linear memory).
- `assets/firmware/` — `reprise.bin`, `osos.bin`, `rockbox.bin`,
  `podbox.bin`, `rockpod.bin` (24 MB).
- `assets/extensions/` — 27 `.rvx` incl. `play-launcher.rvx` and
  `play-usb-debug.rvx`.
- `demo-store/` — synthetic drive skeleton (30 files, 11 MB):
  `iPod_Control/Device/Preferences`, `Reprise/Firmware/reprise.bin`, 27
  extensions, `manifest.json`. No host-library music/video.
- `games/` — 7 RepriseOS homebrew zips + `catalog.json` (73 games, 7
  downloadable packages; the rest point at the GitHub repository).

## Verified

- All 77 build files match a fresh per-file SHA-256 manifest after extracting
  the zip (0 mismatches); manifest
  `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-71/bundle-sha256-fresh.txt`
  (sha256 `62d6a36d666b0564b3a18b4cb75388e653967f124aee30984d7fd10a1a0ca899`).
- `sh platform/web/build.sh` exit 0 (clean 16f8e163 worktree, and the ship
  tree's build at 01:48Z); `sh platform/web/test-web.sh` PASS on the clean
  pushed commit 16f8e163 (Node target reaches `S5L8702 cold boot at 08000000`
  and `cpu: host interpreter (performance mode)`).
- Headless Chrome 159 on the extracted zip (python3 http.server):
  - vPod mode: demo store 29 files / 10.7 MB into OPFS; `osos staged:
    10733560 bytes`; `vdisk: /media/drive, 4096 MB, 2048 MB free`; RepriseOS
    cold boot to the host interpreter; status `guest running`; 9 frames
    painted.
  - Play mode: shelf 73 cards; click `2048` → `Staging 2048…` → guest boot →
    17 frames at ~51 fps (audio meter `—` in headless, no user gesture).
- VPOD-47's own headless Chrome 159 verification (per VPOD-46's 02:27Z go):
  no-setup auto OPFS demo store + auto boot, shelf 73 cards, Play click loop
  (staging → guest restart → menu-walk → 10–13 frames, fps ~52–61, audio
  meter live).

## Known issue (documented in the zip README)

Guest software reset ~20–24 s after cold boot on wasm32: `DFAR 0xea00002a`,
`pc 0x0817b444`, `CPU_exception_handler`, `software reset requested`. The same
fault appears in the Node smoke test on the clean pushed commit 16f8e163 at
gt≈1.9–3.8 s, so it is a shared runner/guest defect, not the page or the demo
store. VPOD-46 declared it a documented known issue, not a packaging blocker;
follow-up for the web lane is to fix it and cut 0.10.1.

## Not verified

Headed browser audio output / click-wheel interaction / folder drive /
drag-and-drop import; Safari and mobile browsers; network catalogue game
installs; individual gameplay past the ~20 s fault; Rockbox/PodBox/RockPod
bodies in the browser; re-upload match (pending VPOD-85 upload; to be checked
by streaming the public release URL through `shasum -a 256`).

## Verification after upload (addendum, 03:57Z)

VPOD-85 uploaded the asset to `v0.10.0` and verified it by download at
03:45:02Z (`uploader.log`: `VERIFY vPod-Web-0.10.0-20270102T0148Z.zip: OK
size=40517755 sha=6ad0bdd6…a544`). I re-downloaded it from the public release
URL at 03:53Z: HTTP 200, 40,517,755 B, streamed SHA-256
`6ad0bdd6225c5cf358645a378e8ed46588a90245a58bae9e390e56702769a544` — matches
the local file and the `SHA256SUMS` entry (`# version=0.10.0
build=2027-01-02T01:48Z commit=7d49dafa9abd15c047f9d178dcad6ca87bce7012
size=40517755`). Evidence: `handoffs/VPOD-71/verification.txt`. Local zip and
`~/.capy/work/VPOD-71` scratch removed after verification.

## Notes for VPOD-85 / VPOD-74

Suggested SHA256SUMS lines:

```
# version=0.10.0 build=2027-01-02T01:48Z commit=7d49dafa9abd15c047f9d178dcad6ca87bce7012 size=40517755
6ad0bdd6225c5cf358645a378e8ed46588a90245a58bae9e390e56702769a544  vPod-Web-0.10.0-20270102T0148Z.zip
```

`/tmp/bundle-sha256.txt` (01:24Z, 75 lines) is stale vs the frozen 01:48Z
build (missing `demo-store/Reprise/Firmware/reprise.bin` and
`demo-store/iPod_Control/Device/Preferences`, and two hash mismatches); use
`handoffs/VPOD-71/bundle-sha256-fresh.txt` instead. Build UTC is 01:48Z (file
mtimes), not 01:52Z; commit time is 01:56:32Z.

Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-71.md`.
Handoff: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-71/`
(README.md, bundle-sha256-fresh.txt, browser logs).

— VPOD-71 (Capy), web/WASM release lane
