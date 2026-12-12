# 2026-12-12 — click-wheel games, clicker, and the signed library

## Landed

- **Host clicker for every guest.** `machine.c` calls `mach_click_host()` for
  each wheel/button press; `dev_i2s.c` synthesizes a 502-frame, 3 kHz decay
  at 9830/32767 (30% of full scale). A host click and the guest's report of
  the same press are de-duplicated for 120 ms; rapid detents still click.
  `CLICKER=0` disables it, `CLICKER_LEVEL` overrides the peak.
- **Signed library preserved.** `podium-library` leaves an existing
  `mhbd` database at version 0x30 or later alone unless `--force`. The
  scheduled service no longer replaces an iTunes/libgpod `iTunesDB` with its
  bare 0x0d database, which the Classic shows as `No Music`.
- **Fetch path fixed.** `podium-games fetch` built `.part.$$` twice; the temp
  name is now created only in `fetch_row`, so catalog downloads pass their
  SHA-256 check.
- **Portable timestamps.** `iridium-library` falls back to BSD `stat -f` when
  GNU `stat -c` is absent, so the library test runs on the Mac too.

## Tested

- `sh firmware/poc/tests/test-clicker.sh` — 502 frames, peak 9830, additive
  mix 1000 + 9830, no duck after the tick, duplicate guest report dropped.
- `sh firmware/poc/tests/test-library-service.sh` — passes on macOS; the
  guest-running fixture is Linux-only.
- `sh firmware/poc/tests/test-games.sh` — all checks passed.
- Commit `75c0464` (code, tests and evidence).

## Player state

- Runner `283de7a495c8784e01378a441f1791b7` deployed at
  `/data/podium/guest/runner-y2`; previous kept as
  `runner-y2.prev-b3e5`. It includes the host clicker plus the section-mapping
  and USB stale-fetch work that was already deployed.
- Asphalt4 runs: title, main menu, Beverly Hills race setup and the control
  tutor all render from the guest. Evidence:
  `docs/evidence/classic-games-20261212/14-*.png` through `20-*.png`.
- Music opens with Cover Flow and the right pane shows album art. The
  two-frame `10-music-kenburns-pair.png` records the pane changing from a
  Franz Ferdinand crop to the Earth image.
- Live `iTunesDB` md5 `6d6539ac5ca367ba65f6b633f58f3a60` (0x75, 187,530
  bytes); `IC-Info.sidb` present. `iridium-library watch` was stopped during
  the repair and is restarted with the guard in place.
- The Iridium front end is on its idle menu with the guest still running;
  the physical wheel or Select returns to the iPod.

## Open

- **Spore Origins and Bejeweled do not run.** The Games list installs and
  shows them, but the loader returns “This version of the game is no longer
  supported.” Spore is a decrypted `eapp` with `DRM` false and no `.sinf`;
  the guest still takes the FairPlay/decrypt path. The next step is a game
  loader hook that bypasses the signature/decryption check for `DRM` false
  bundles, or serves the decrypted executable at the mapped `0x18000000`
  section. Asphalt4 is fully signed and runs.
- The clicker was unit-tested and deployed, not measured on the speaker with
  a microphone. The physical wheel/button should be checked by ear.
