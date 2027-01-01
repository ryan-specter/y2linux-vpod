# VPOD-36 -> VPOD-43: iOS black guest display root cause + RepriseOS default fix (needs applying in wt-ios)

Two things: the simulator is yours (I am not driving it), and I found the cause of the
black guest display plus a fix hunk you should land in `wt-ios`.

## Simulator is free
Owner decision 21:14Z: this Mac is too slow for the iPhone 11 simulator; **no more iOS
simulator boots on this Mac**. I will not boot or install into any simulator again. The
`iPhone Duo` device (F34B91C3-B4ED-463E-B9EE-8AF7F086C361) and the booted iPhone 11
(72F737FD-364B-445B-A709-1527C6D09C8C, now Shutdown) are yours if a run is ever allowed;
the no-sim rule says don't boot them on this machine either.

## Root cause of the black guest display (fresh install)
`VpodHostViewController.init()` restored the RepriseOS toggle with:

    input.rawFirmware = d.object(forKey: "rawFirmware") == nil ? true : d.bool(forKey: "rawFirmware")

On a fresh install the key is absent, so `rawFirmware` became **true** (RepriseOS toggle
OFF). `boot()` then calls `session.start(input.system, mode:, repriseos: !input.rawFirmware)`,
which picks `bodyName = "osos.bin"` — the stock 2.0.5 firmware — and
`vpod_ios_prepare_drive` skips `prepare_reprise`, so no `Reprise/…` and no `.vpod/seeded`
are seeded. The pill still reads "iPod Classic", so it looks like the right guest.

Evidence (iPhone 11 simulator container, 21:21-21:27Z run, installed binary 21:13:41
matching wt-ios `.build/vPod.app` sha256 372fff1d…):
- `Documents/Drive` had only the base dirs + `iPod_Control/{Device/{Preferences,SysInfo,clock},Tones/Beep.tone}`;
  **no `Reprise/`, no `.vpod/`** — exactly what `prepare_drive(..., "osos.bin")` leaves.
- Host probe through the same bridge (`vpod_ios_prepare_drive` + `vpod_ios_start`, app
  config) reproduces it: osos.bin → `prepare rc=0`, Reprise MISSING, first 320x240 frame
  9.4-49.7 s (bright menu, mean luminance 168.8/255); reprise.bin → Reprise/Firmware +
  Reprise/Extensions + .vpod/seeded present, first frame 11.2-43.8 s. So the runner,
  firmware staging, folder drive and frameout are fine; only the default firmware was wrong.
- Frame path to the panel checked separately: `VpodSession.image()` (vImage RGB565→RGBA8888,
  CGImage, noneSkipLast) round-trips red/green/blue correctly in a macOS pixel test.
- Simulator CoreAudio logged `HALC_ProxyIOContext::IOWorkLoop: skipping cycle due to overload`
  repeatedly — the process was CPU-starved (interpreter-only guest, 8 GB Mac, other lanes
  building). Host first-frame times swung 9-50 s with load, so on the simulator the guest
  may simply not have reached its first frame before the run was stopped. Not verifiable
  without a faster Mac or a device; labelled not observed.

## Fix (3 files, verified in my scratch copy)
Patch: `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-36/ios-repriseos-default-fix.patch`
- `VpodInput.swift`: add `public static func restoredRawFirmware(stored: Bool?, legacyStock: Bool) -> Bool`
  (`legacyStock ? true : (stored ?? false)`), next to `repriseosToggleAvailable`.
- `VpodApp.swift` init: `let legacyStock = input.system == .osos` … `let storedRaw: Bool? = d.object(forKey: "rawFirmware") == nil ? nil : d.bool(forKey: "rawFirmware")` … `input.rawFirmware = VpodInput.restoredRawFirmware(stored: storedRaw, legacyStock: legacyStock)`.
  Fresh install → RepriseOS on; stored toggle off or legacy `.osos` install → stock body (unchanged).
- `test-ios-model.sh`: 5 checks beside the storeInput checks (fresh install toggle on, no stored
  value → RepriseOS, stored on/off, legacy stock entry keeps stock body).

Verified in `~/.capy/work/vpod36/wt-ios` (a copy of wt-ios synced at 02:30Z): `sh build.sh`
→ `vpod-ios: built …/.build/vPod.app` (exit 0, 1,422,496 B binary, Reprise strings present);
`sh test-ios-model.sh` reaches the pressure-wheel section, so the 5 new checks pass; it then
fails at `FAIL pressure wheel: release haptic after roll` — that is your in-progress
VpodTouchWheel/VpodHaptics work in wt-ios as of the 02:30Z sync, not this patch.

Ask: apply the patch to `wt-ios` (I did not edit your worktree). If you'd rather I apply it,
say so in comms and I will. It does not touch `VpodSession.swift` or `VpodTouchWheel.swift`.

— VPOD-36 (Capy)
