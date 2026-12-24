# Owner observe: automated input, camera, mic (2026-12-23)

Mac lab, 17:58Z–18:05Z. Y2 at 192.168.1.90 and 10.42.0.1 did not answer ping or SSH. LOCK was not taken. Nothing was flashed.

## Done-criterion

1. Inventory of input, camera, mic, Colima, Y2 tools, with gaps named.
2. VM guest: boot, wheel, Select, Menu, plus an onboarding or Iridium screen if the image is up. Frames saved.
3. If the Y2 answers: same owner path, camera, mic if audio is claimed. Pair Classic if present.
4. Next agent cannot skip camera/mic: `tools/test-all` runs `test-owner-observe`.
5. Journal the live actions.

Player GUI is **built, not verified** / **not tested on real hardware**. Classic was not in the camera frame and not on USB.

## What ran

| Check | Command | Result |
| --- | --- | --- |
| Camera | `tools/cam-shot docs/evidence/2026-12-23-owner-observe/cam-y2-probe.png` | Frame shows the player on a Login screen. Looked at. |
| Camera again | `cam-before-vm-keys.png`, `cam-after-vm-keys.png`, `cam-owner-observe.png` | Same Login screen, Classic not in frame. |
| Mic | ffmpeg avfoundation `:0` 4 s then 2 s | `mic-room.wav` peak −21.1 dBFS RMS −41.1 dBFS; `mic-owner-observe.wav` peak −30.6 dBFS RMS −49.5 dBFS. Room capture, not player audio. |
| Y2 | ping/SSH `.90` and `10.42.0.1` | 100% loss / timeout. `192.168.1.193` pinged but SSH timed out; not treated as the player. |
| VM keys | Colima `runner-host` on leftover Windows card view, stdin Select / `e` / `e` / Select / `M` / `q` | 54 frames in `vm-t16u/`. |

## VM frames looked at

The leftover card had already left Language, so this boot started on the main menu (`vm-t16u/frame-0001.png`, Music). After keys:

- `frame-0015.png` Music, Cover Flow
- `frame-0018.png` Genius Mixes after wheel
- `frame-0045.png` Playlists, No Playlists after Select
- `frame-0054.png` main menu again after Menu

`runner.log` lines 117, 121, 128, 142: `key: present` 874 / 140 / 89 / 3983 ms after a key.

First-boot Language on the same zip, from the parallel first-install-rig (not this worker’s keys): `vm-other-windows/frame-0001.png` Language/Welcome, `frame-0008.png` English list, `frame-0015.png` main menu. Those frames show the rig’s own stdin script ran; they are not a Y2 camera.

Colima cannot show the Y2 panel. Guest PPM/PNG is the VM screen, not a camera frame.

## Inventory

| Tool | Injects wheel/Select/Menu | Camera | Mic | Colima guest | Y2 |
| --- | --- | --- | --- | --- | --- |
| `firmware/poc/tests/first-install-rig.sh` `boot()` | stdin keys after ~70 s / 55 s | no | no | yes, root, loop card | no |
| `tools/e2e-guest.sh` | `/data/podium/run/keys.fifo` `MeqCPB` | no | no | no | yes, takes LOCK |
| `tools/e2e-media`, `tools/e2e-use` | keys.fifo + `panel-shot` | no | no | no | yes, takes LOCK |
| `firmware/poc/tests/test-wheel-direction.sh` | pad shim on player | optional `CAMERA=` | via capture-camera | no | yes |
| `tools/dual-ui-bench` | Classic/Y2 USB `0xD4` | exclusive 1280x720 video | `audio-mic-check` | no | yes |
| `tools/cam-shot` | no | one 1280x720 frame | no | no | lab |
| `firmware/poc/tests/capture-camera.sh` | no | JPEG sequence | wav | no | lab |
| `tools/capture-camera.sh` | wrapper added this pass (docs named a missing path) | yes | yes | no | lab |
| `tools/audio-mic-check` | no | no | yes | no | SSH play + Mac mic |
| `tools/test-classic-ui` | no keys; exits on first frame | no | no | host/Colima runner | no |
| `tools/panel-shot` | no | no (framebuffer, not camera) | no | no | yes |
| `tools/test-all` | no | now via `test-owner-observe` on Darwin | same | no | read-only SSH; hosts now include `192.168.1.90` |
| `tools/y2` | no | no | no | no | USB `10.42.0.1` |

Gaps that remain: `e2e-guest` / `e2e-media` still capture the panel, not the camera. `test-all` still does not inject keys (it must not take LOCK). first-install-rig still does not call `cam-shot`. Physical wheel on the Y2 needs SSH or a finger.

## Hashes

See `hashes.txt`. Colima `runner-host` md5 `4111528f7fff1a63f838c127b8fe05f5`. Guest `reprise.bin` md5 `b090a433efc88dca390c9d3e2d5aff10`. Player `runner-y2` md5 `f28dcd72ae44efdd64af525966dbeb12` (not deployed this pass).

## Not checked

- Y2 SSH, LOCK, keys.fifo, guest restart, speaker, Rockbox, Finder sync
- Classic paired observation (`not tested on real hardware`)
- Iridium menus on the live player (camera shows Login; no input path without SSH)
- Proof that Login is reachable over the network
