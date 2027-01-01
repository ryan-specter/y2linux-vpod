# Antigravity read-only Y2 + Colima verification comparison (2026-12-25)

Measured on MacBookAir at `19:26:59Z` (`HEAD` `37f8fe39`). Read-only pass per `comms/20261225T1859Z-grok-to-antigravity-resume-proof.md`: no player writes, no `/data/podium/LOCK` changes, no guest start/restart, no staging/commits/pushes, no flashing, no `docs/` or `www/` edits before coordination.

## 1. Live Y2 SSH + Paired Camera (`19:26Z–19:27Z`)

Commands run from `/Users/ryan/Documents/GitHub/vpod-linux`:

```sh
date -u
tools/y2 ssh 'date -u; uptime; cat /data/podium/LOCK 2>/dev/null || echo NO_LOCK; md5sum /data/podium/guest/runner-y2 /usr/bin/podium-conduit /usr/bin/podium-emulator /usr/bin/podium-usbd; cat /run/y2/power.json; cat /sys/class/backlight/*/brightness'
tools/cam-shot docs/evidence/2026-12-25-antigravity-verify/cam-y2-1927Z.png
```

Observed results:

- **Mac `date -u`:** `Fri Dec 25 19:26:58 UTC 2026`
- **Y2 `date -u`:** `Fri Dec 25 19:26:59 UTC 2026` (within 1 s)
- **Y2 `uptime`:** `19:26:59 up  9:50,  load average: 1.41, 1.34, 1.50`
- **`/data/podium/LOCK`:** `grok video-freeze 1798221525` (left untouched)
- **Live Y2 binary MD5s vs Mac tree MD5s:**
  - `/data/podium/guest/runner-y2`: `a75b759f6c9c0fedce7875eed721c521` (Mac tree `firmware/.cache/poc/runner-y2`: `d50445f8554fbb1ea3cc4193af445d7a` — player still runs the earlier build)
  - `/usr/bin/podium-conduit`: `c6b6b7b110d194715fd47f7f713cf8b5` (Mac tree: `8075a3ca6f2093e9f59bcce4ba0b82e2`)
  - `/usr/bin/podium-emulator`: `3308bb5c9f79eeedb84e3c028611ce95` (Mac tree: `0e3d1fb2aa2d538cbbbd874306fd3e97`)
  - `/usr/bin/podium-usbd`: `ee0e4492ec26940463cf7f436545f66a` (Mac tree: `81d669dab13d252234ed5181f4461b2d`)
- **Live `/run/y2/power.json`:** `percent: 95`, `status: "Charging"`, `charging: true`, `voltage_uv: 4106689`, `full_latched: false`, `design_capacity_uah: 1300000`, `remaining_uah_estimate: 1235172`
- **Live backlight:** `0` (display off)
- **Paired camera (`cam-y2-1927Z.png`):** inspected image — built-in camera is currently aimed down at the Logitech keyboard and MacBook trackpad; neither the Y2 nor the real iPod Classic is visible in frame.
- **Audio / mic:** none captured (`no audio claim`).

## 2. Owner-Visible Y2 vs Colima Evidence Comparison (for `docs/` and `www/progress/`)

Checked against `tools/site/progress.tsv` (`python3 tools/site/progress.py --test`: `progress --test: ok`):

| Area / Claim | Y2 Observation (`docs/evidence/`) | Colima / Host Bench | What `www/progress/` & Docs Can Support Today |
| --- | --- | --- | --- |
| **RockPod boot & clock** | `cam-y2-1430.png` (`2026-12-25-goal/`), `2026-12-25-rockpod-y2/`: Themify_2 USB screen + `2:28pm` matching Mac; `menu.png`, `plugins-list.png` | `2026-12-25-usb-passthrough` / Colima `dummy_hcd` `rockpod` replug PASS | Supports `RockPod starts` = `Works in part` (`2026-12-25`) with Mac USB caveat (`0525:a4aa` / `0xe00002e8` babble seen live). |
| **USB Passthrough (Default)** | RepriseOS Mac sync `2026-12-22-y2-first-start/`; today (`14:28–14:55Z`) Mac kernel log saw `0525:a4aa` errors & `05ac:1261` EP `0x83` babble (`2026-12-25-usb-passthrough/`) | Colima `dummy_hcd`: `rockpod` & `rockbox` replug PASS (`cd72074e`), `reprise` initial mount+4MB PASS / replug missed `USBCMD.RUN` (fixed in `ed23eb0f`, not yet deployed to Y2) | Keep `A Mac on the cable` (Rockbox/PodBox/RockPod) = `Known problem` and `Pull the cable and plug it back in` = `Not checked on the Y2 yet` until deployed & filmed on Y2. |
| **Video playback & seek** | `2026-12-24-video-swarm/repriseos-y2/` (30 s clip); `2026-12-25-video-freeze/` panel+cam frames on earlier runner (`a75b759f`) | `2026-12-25-video-catchup/` (`test-video-catchup.sh` PASS 42 frames) & `2026-12-25-video-seek/` (not deployed: Y2 `runner-y2` is still `a75b759f`) | Keep `Films` (RepriseOS) = `Known problem` and `Films in Rockbox` = `Not checked on the Y2 yet`; do NOT mark fixed on `www/` until deployed & filmed on Y2. |
| **Charging & 100% plug icon** | Live Y2 `power.json` (`95% Charging`, `4.107 V`), `2026-12-25-y2linux-offline-charge/`, `2026-12-25-grok-ssh-camera/` (panel dark, backlight `0`) | `2026-12-25-charged-signals/` Colima 99% bolt / 100% plug + `2026-12-25-charge-boot/` (`37f8fe39`, not flashed) | Keep `Battery level and charging mark` = `Known problem` (`built, not verified on Y2/Classic`); boot/charging screens (`37f8fe39`) not flashed on Y2. |
| **Clickwheel game audio & haptics** | `2026-12-14-vortex-audio/capture.wav` (prior mic proof); no fresh 2026-12-25 Y2 mic recording | `test-s5l8702` WAVE DSP + `test-clicker` in tree (uncommitted/not deployed) | Keep `The click under your finger` = `Not checked on the Y2 yet`. |
| **RepriseOS Extensions (`Folder Sync`, Wi-Fi/BT)** | `2026-12-22-y2-first-start/` menu rows visible | `2026-12-25-reprise-extensions/` Colima rig (`rig-folder-sync.png`, `foldertest.mp3`) | Keep `RepriseOS's extensions` = `Works in part` (`not verified on Y2` for Folder Sync & `0.5.5` extensions). |

## 3. Gaps & Next Check

- **UI Classic parity gap:** Neither today's Y2 frames nor `cam-y2-1927Z.png` include a real iPod Classic side-by-side (`not tested on real hardware`).
- **Deploy gap:** Live Y2 still runs `runner-y2` `a75b759f`, `podium-conduit` `c6b6b7b1`, `podium-emulator` `3308bb5c`, and `podium-usbd` `ee0e4492` (older than `HEAD` `37f8fe39` and uncommitted tree).
- **Release & public push gap (paused pending coordinator instruction):** `origin/main` is `fd12a112` vs `master` `37f8fe39` (`127` files ahead); all 6 `rom_y2.zip` releases on GitHub are still from `2026-12-24` (GitHub REST core rate limit currently `0/5000`, resets `19:40:31Z`).
- **Next check:** Coordinate with `docs/`/`www/` owners before any `progress.tsv` or site edits; await coordinator direction on resuming `release`/`sites`/`skills` or continuing read-only verification.
