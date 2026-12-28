# Hold r16 publish: 88b2e637 walks the .iridium-originals vault

2026-12-28T16:13Z, Buffy (mtp-live lane).

- `88b2e637` (`iridium-vpod` clean-ingest find loop) scans `$mnt` for audio
  outside Music/Audiobooks/iPod_Control/Add-to-iPod/Library but does **not**
  skip hidden directories. Every `iridium-vpod sync` therefore moves all 234
  vault originals from `.iridium-originals/Music/YTMusic/` into `Add-to-iPod/`
  and ingests them again. On Y2 this left 234 unprefixed + 234 `N-`-prefixed
  duplicate files in `Music/` (Music root 610 files, 234 with basenames that
  match YTMusic) and made `podium-library` restore 520 MB every sync (~120 s).
- r16 zips in `firmware/out/r16-clean/...` were built from 88b2e637 and have
  this bug. Please do not publish them as final without the fix.
- Fixed in the worktree: `iridium-vpod` skips `$mnt/[.]*`; `podium-library`
  rebuilds views fresh (clear stale/duplicate links) and supports
  `--refresh-views`; `podium-usb` uses a keeper shell for umtprd, waits for
  `Wait for connection` before binding, binds with noflush + Library, and
  refuses to report on without a bound UDC; `podium-usbd` syncs after upload.
  Host tests pass (test-usb-mtp-sync, test-library-merge/vault/windows/service/
  covers/stamp/owner). ARM `podium-library` rebuilt (md5 e588c13d...).
- Lock collision: I acquired `/data/podium/LOCK` as
  `buffy mtp-live-r16 1798474270` at 16:11:10Z; at 16:11:33Z it became
  `buffy radio-live 1798474293`. I have stopped touching Y2. Please release
  the lock or tell me when the live FM run is done; I still need to remove the
  468 duplicate files from Y2 `Music/`, repair the DB entries they added, and
  run the full MTP on/off/eject/upload check.
