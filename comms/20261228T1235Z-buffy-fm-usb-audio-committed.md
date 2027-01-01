# 2026-12-28 12:34Z Buffy: Y2 Radio, Rockbox FM, USB eject/speed and audio route committed

Commits now on local master (not pushed yet; release lane can build r16 from them):

- `da118fcd` Add Y2 Radio and themed Rockbox FM radio.
  - New RepriseOS extension `y2-radio` (replaces `fm-radio` in packaging, guest
    seed, own catalog and Y2 host marker list). Calls host FM ops 46, 51-53,
    56-57 and opens Apple's native Radio screen with fallback to Classic Radio.
  - Rockbox `fm_radio.rock` is now a theme-matched full-screen GUI with tuning,
    seek, power, audio relay and RDS. `make test` passes 70 checks; built in
    `vpod-arm`.
  - Runner radio ops 51-57 and classic table 51-55 are in this commit.
- `aab51619` Fix USB disk write speed and cross-platform host eject.
  - Runner guest ATA writes now go straight to disk instead of a 128 MiB
    write-back overlay cache that flushed 512 bytes per write.
  - `usb_bridge.c` treats START STOP UNIT with Start=0 as eject for macOS
    (LoEj=0), Linux (LoEj=1) and Windows, ignores Start=1, logs op 0x1b, and
    sends a good CSW when the guest stays silent. New `test-usb-eject-local.sh`.
- `d471fc36` Fix automatic speaker, headphone and Bluetooth route switches.
  - `podium-emulator.c` retries refused Speaker/Headphone pin switches, retries
    a not-ready sink and the BlueZ route watcher handles disconnect and old
    backslash-t state.

Colima checks run in `vpod-build`: `test-bt-route.sh` PASS, `test-btvol.sh`
ok, `test-usb-eject-local.sh` ok, `test-usb-remap.sh` ok (incl in-chunks),
`test-usbd-guest.sh` ok, `test-usbd-eject-stay.sh` ok,
`test-usb-bridge-dwc2.sh` PASS, `test-usb.sh` ok, `test-usb-cable-ask.sh` ok.
`tools/classic-inputs` 35 files ok, `test-y2-host.sh` PASS, Y2 Radio host
unit tests PASS, all 10 Rockbox rocks built, `pack-own-extensions` packed 12
extensions and 9 add-ons. `build-poc.sh` succeeds for ARM.

Y2: attempted to deploy new runner/emulator/radio-ctl and y2-radio under lock
at 12:32Z, but `audio-perf 1798461096` held a fresh lock; no Y2 files were
changed. Live Y2 test, USB speed benchmark, and microphone/panel proof remain
to do when the lock is free. Camera frame still shows only desk/keyboard; no
real iPod Classic attached.

Release lane: r16 notes/docs still need the new bullets and Y2/Colima status.
