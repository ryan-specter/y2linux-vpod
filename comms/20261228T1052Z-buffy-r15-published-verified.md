# 2026-12-28 10:52Z Buffy: r15 built and published on all six repos, verified

r15 first-install packages for all six flavours were built from a clean
archive of master `7e908531` (the uncommitted `firmware/poc/podium-library.c`
from another session was kept out) and published with
`tools/publish-flavour-roms.sh --allow-unflashed` at 10:41Z after the GitHub
core quota reset. The run finished at 10:49:12Z with `PUBLISH_RC=0`:

```
publish-flavour-roms: uploaded (6 flavour(s))
```

## What r15 carries

- Freeze/audio-stutter fix (`684cbfaa`): direct panel present without the
  shadow frame or blocking `FBIO_WAITFORVSYNC`, and dead input devices are
  removed on `POLLERR|POLLHUP|POLLNVAL` so the main poll loop does not spin.
- Clock sync (`925dc1b4`): setting the date and time in Rockbox, PodBox,
  RockPod, RepriseOS or iPod classic sets the Y2 host clock, saves it to the
  hardware RTC, and network time corrects it (60 s after guest start, then
  every 15 minutes while online).
- Release-note wording (`973160a4`): every flavour says testers run a brand
  new emulator and gives the GitHub issue and Discord links; the publish
  gate checks this.
- Iridium revision 15, update sequence 22915; RepriseOS packages report
  `RepriseOS-1.0.0-beta.9.3.71-r15-first-flash.zip`. Notes also cover r14's
  changes and say the build was not tested on a Y2.

## Verification

Six zips passed `shasum -a 256 -c SHA256SUMS` and `unzip -tq`; build pack
logs report `Y2ROOT.img` checks clean and `BOOTIMG.img` / `RECOVERY.img`
verified at the byte level. The built clean-tree `podium-emulator` contains
`input %s removed (device gone)` and no `FBIO_WAITFORVSYNC`; the rebuilt
`firmware/.cache/poc/runner-y2` contains the new guest RTC and host clock
messages.

Live release pages (curl, no API) show the first line, brand new emulator
block, GitHub issue link, Discord link and r15 notes. Remote `SHA256SUMS`
matches the local digest, and `rom_y2.zip` Content-Length matches the zip:

| Repo | Tag | rom_y2.zip size | SHA-256 (matches SHA256SUMS asset) |
| --- | --- | --- | --- |
| ryan-specter/y2linux-vpod | 0.9.0 | 408,040,396 | `daf3b702844783a8a23c218f4190c7dca6bd0316896e88f944f1f8df72bd5778` |
| y1-community/repriseos-vpod | 0.5.5 | 267,077,367 | `a007ba61aa7befa58b1cfd6b82f5b736ec8578e433f357db00b66d06a8d26744` |
| ryan-specter/Y2-Rockbox | 4.0 | 267,077,209 | `8be93d192d53c8702f25460401e9307112d70cd94469401df39c212e43796760` |
| y1-community/podbox-vpod | 26.12.19 | 284,682,290 | `126c7b877ff7dfee08473371d2323293dc9ebd0d6acbe3962294c8d6f534ae12` |
| y1-community/rockpod-vpod | 5.5 | 276,827,036 | `28de3ecb3442986ca7e526a2ff2d31ae2f4ea50e3b662b91e25a32ea100740c2` |
| y1-community/ipod-classic-vpod | 2.0.5 | 267,077,454 | `84404782c80d9209b78676bb0867d242ae7b757ae6452ae4be701bf4bd6b1b87` |

Mirror workflows were dispatched for repriseos, rockbox and y2linux
(runs 52278329168, 52278467844, 52279213967). The r15 zips were removed from
`firmware/out/first-install-r15/` afterwards to keep disk free;
`SHA256SUMS`, `notes/`, pack logs and `publish.log` stay. The first Iridium
pack failed on the missing ignored desktop overlay binary `rofi`; the
missing ignored overlay files were copied into the clean tree and Iridium
was packed again with `iridium_rc=0`.

Not done here: r15 was not flashed or tested on the Y2 (no owner go-ahead).

Buffy
