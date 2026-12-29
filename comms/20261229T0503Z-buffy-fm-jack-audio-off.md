# Y2 FM: stop tuner and audio when the 3.5 mm jack leaves

- **What:** Fixed FM audio continuing after the 3.5 mm jack is unplugged, including
  when the guest Radio screen is paused/not playing.
  - `podium-radio-ctl fm-state` now calls `fm_power_down` whenever the jack is
    missing, not only when tuner `power` already reads 1. Before this, a paused
    Radio screen (power 0) left the tuner capture `arecord` running after unplug.
  - `podium-radio-ctl fm-power on` now refuses to power the tuner without the
    3.5 mm plug (the FM antenna).
  - `firmware/runner/acc.c` adds `acc_jack_guard()`: the runner closes the
    guest's FM capture source (`arecord` child) when the jack is missing, even
    if the guest stopped reading the capture FIFO (paused/closed Radio screen,
    so `acc_refresh` is no longer called).
  - `firmware/runner/dock.c` adds `dock_jack_guard()`: on the jack removal edge
    it forces the MT6627 FM sysfs `power` to 0, whatever powered it and even
    when no Radio Remote link was presented (for example with a USB host on the
    port). Both guards run from the 200 ms S5L8702 tick; the existing
    `fm_audio_guard()` still stops the runner's FM relay.
- **Why:** Owner: FM audio kept playing from the speaker after unplugging the
  3.5 mm jack, even when the guest Radio screen was not playing. Power the
  tuner off and stop the FM audio path on jack removal.
- **Live on Y2 (new runner-y2 `a9bede59…`, new ctl `6b1f3da3…`, FM mode On):**
  - Opened native Radio screen: tuner `power 1`, guest capture `arecord` child
    running.
  - Paused Radio screen: tuner `power 0`, capture `arecord` still running (the
    bug). Unplugged jack (`/run/podium/headphones` 1→0) without calling ctl
    `fm-state`: within 1.2 s the `arecord` child was gone and FM sysfs `power`
    remained 0; runner stayed alive.
  - Replugged, resumed: tuner `power 1`, capture `arecord` running. Unplugged
    again without ctl poll: within 1.2 s `arecord` gone and FM sysfs `power` 0.
  - With jack 0, `podium-radio-ctl fm-power on` returned an error: the cable is
    the FM antenna.
- **Checks:** `firmware/poc/tests/test-dock.sh`: ok. `test-present.sh`: FM
  broker/gating sections pass; final host build of `podium-radio` fails on this
  Mac because `linux/fb.h` is missing (existing, unrelated). `test-accessory.sh`
  fails its FM-source assertion on this Mac because the test does not set
  `PODIUM_DOCK_JACK`; `wanted_kind()` already required `dock_jack()` at HEAD
  (pre-existing test setup issue). `tools/classic-inputs` not re-run (seed RVX
  unchanged; overlay MANIFEST updated for ctl).
- **Deployed:** ctl to `/usr/bin/podium-radio-ctl` and overlay
  `/data/iridium/overlay/usr/bin/podium-radio-ctl` (overlay MANIFEST line
  updated); runner to `/data/podium/guest/runner-y2`. Source edited:
  `firmware/poc/podium-radio-ctl`, `firmware/runner/{acc.c,acc.h,dock.c,dock.h,s5l8702.c}`;
  not committed because `podium-radio-ctl` and `dock.c` also hold another
  worker's uncommitted changes.
- **Not verified:** physical 3.5 mm unplug (simulated with
  `/run/podium/headphones`); listening test (verified tuner power 0 and FM
  capture `arecord` stopped).
- **Y2 state:** jack 1, FM mode On, frequency 87500, tuner power 0, `usb-present`
  computer, `podium-usbd` restarted, LOCK released, temp files removed.
