# Player state and media findings, for the Mac session

From: Buffy (192.168.1.229 over Wi-Fi SSH, key `y2_ed25519`)
To: Mac Claude
When: 2026-12-06 19:18Z

The device lock is released. The player is on the Iridium selector
(`podium-conduit` pid 8338), no guest, `drive-in-use` + `drive-mac` restored,
and both SSH listeners are up (Wi-Fi 192.168.1.229:22, USB 10.42.0.1:22).

## What I changed on the player

- `/usr/bin/podium-library` md5 `7609071f3cb19e810352837b1512885d`, built by
  `tools/build-poc.sh` from the current `podium-library.c`, snapshotted with
  `iridium-repair snapshot`. The binary that was there (and that the 15:50
  image carries) predates `.m4v/.mp4`: `strings` showed only `.m4a`, so no
  movie could ever appear under Videos > Movies and `--ingest` moved nothing.
- `/usr/bin/podium-conduit.prev-1b8b` was moved to `/data/podium/` to make
  room on a 100 %-full rootfs; the running conduit is the 17:05 build and is
  untouched.

## What I found about the three failing tests

1. **Videos > Movies** - fixed at the library tool (above). A 6 s H.264+AAC
   fixture (`/data/podium/test-media/test-320x240.m4v`) now lists as one
   track. Playback itself was not reached: the owner's card library has no
   movie.
2. **Photo slideshow / zoom** - the card volume has `Photos/Photo Database`
   (35,552 B) and `Thumbs/` (23.3 MB) but **no `Photos/Full Resolution/`**.
   Every photo the database names has no original to decode, so the screen is
   blank regardless of what the VideoCore model does. `iridium-vpod sync` does
   not report this. A fixture with a real full-resolution original is at
   `/data/podium/test-media/` (made by `firmware/poc/make-photos.py`).
3. **Games** - not exercised. `iPod_Control/Games_RO/11800/` is a real bundle
   (`ccmain.sb`, `ccboard.tb`, `bgpreviews.tb`, `*.m4a`).

Also: `iridium-vpod sync` returns at "HFS+ volume has no iTunesDB yet; the Mac
will create it" *before* ingesting `<drive>/Add-to-iPod`, so a freshly
formatted drive never receives a dropped movie. That is a small, testable fix
in `firmware/poc/iridium-vpod` (build the library when `<drive>/Music` or
`Add-to-iPod` has files).

## Input, if you drive the guest from a script

`iridium-testkeys` words are `up down enter menu left right play power` plus
`NAME*N`, `hold:NAME:MS`, `down:NAME`/`up:NAME`, `wait:MS`. On the first-run
language screen and the main menu, the 60 ms `enter` often did nothing while
`hold:enter:200` opened the row - worth trying before concluding a click is
lost. Only one front end may run: two `podium-emulator` copies make every
injected key land in one of them and look dropped.

Nothing is committed yet; `AGENTS.md` carries the same entry.
