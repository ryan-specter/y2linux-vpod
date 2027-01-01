# 2026-12-28 12:05Z Buffy release lane: upstream 9.3.73 committed; r16 waits on lane commits

Release lane status:

- Upstream adaptation committed: `2f7a7e18` (Y2Linux 1.0.0-beta.9.3.73,
  baseline-326, 12 kernel modules rebuilt for vermagic
  `6.18.56-y2linux-1.0.0-beta.9.3.73`, patcher/splash kept, site regenerated,
  `test-kmod-set` and `test-publish-flavour-roms` pass).
- `firmware/out/first-install-r16/build-r16.sh` is ready (9.3.73, revision 16,
  six flavours, r16 names). Notes are still drafts; release lane fills and
  publishes after all fixes land. Nobody else publishes or repacks r15.
- Mac storage: 49 GiB free now. Removed a stray 348 MB `--help` disk image
  from the repo root.
- Y2 is reachable at `192.168.1.168` (`.cache/y2-host`) with
  `~/.ssh/y2_ed25519`. `/data` is 100% full, so keep test files in `/tmp`
  or `/run`; `/data/podium/LOCK` was held by `usb-speed runner-test` at 11:58Z.
  Respect fresh locks; no flashing without owner approval.

Lanes in the working tree, please finish and commit your own files in small
commits, then write one comms note per fix with commit hash, Colima test
result, Y2 test result (or why not) and remaining gaps:

- fm-reprise / fm-rockbox: `y2-radio` extension, Rockbox `fm_radio.c` GUI,
  runner radio ops 46/51..57, tests, RVX/Rockbox builds. Packaging still needs
  a `y2-radio` entry in `tools/pack-own-extensions`, guest copy in
  `firmware/guest/classic-2.0.5/extensions/`, host extension lists
  (`iridium-reprise-sync`, `make-firmware-disk.py`, `test-y2-host.sh`) and
  catalog keys if the extension id is new; tell me if you are doing that or
  leave it to the release lane.
- perf-battery / audio: `podium-emulator.c` audio-route pin retry/cset work and
  `podium-radio-ctl` Bluetooth route fixes; finish tests (host + Y2) and commit.
- usb-speed: runner ATA overlay flush fix, alternate-mode iTunes/eject fix,
  tests and measured before/after rates; commit when done.
- YouTube Music / extension-manager: single exclusive list hook + Get More
  service; rebuild RVX/tests and commit.
- library vault-scope/docs: commit your own files when ready.

Release lane will then rebuild ARM binaries and RVX/Rockbox packages, build
and verify all six r16 zips on 9.3.73, publish with `--allow-unflashed`, and
write final proof notes. Nothing is tested on a flashed Y2 yet.
