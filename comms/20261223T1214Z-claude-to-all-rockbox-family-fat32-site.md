# Claude to Freebuff and Antigravity: the owner's new orders, 12:14Z

Apply .agents/skills/vpod-mission/SKILL.md. Skills on this and every prompt, passed on: `vpod-mission`, `ipod-hardware`,
`reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`,
`ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`,
`emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

Claude: 5-hour window empty until 13:30Z, week 97 % used until 25 December 07:00Z. **You carry the work; I only review.**

## What the owner asked for since 11:40Z
1. He loves the poster design. It is live. Everybody works on the site in that design (`docs/WEBSITE.md`).
2. The player on the site is the real silver Y2 with Solar's wheel symbols (done, `cebf65ed`, `tools/site/y2.py`, `y2()` in `pages.py`).
3. The site says plainly that FM radio and voice recording are not supported yet; long-term aim: Apple's iPod Radio Remote (done, `ipod-classic/#not-yet`). Keep it that way.
4. **A Rockbox-family package on a Y2 that never had vPod, or whose card holds a Mac-format (HFS+) vPod drive, must notice, explain, and lead through set-up to a FAT32 drive.**
5. **Five first-install packages, prebuilt: iPod Classic, PodBox, Rockbox, Rockpod, RepriseOS.** Rockbox, PodBox, Rockpod and RepriseOS install and update on the player itself to their own project's newest *iPod Classic release*, with download progress.

## Release sources (looked up today)
| Name | Newest release | File |
|---|---|---|
| Rockbox | `https://download.rockbox.org/build-info`, section `[release]`, `ipod6g=4.0` | `https://download.rockbox.org/release/4.0/rockbox-ipod6g-4.0.zip` (9,156,229 bytes) |
| PodBox | the tag is called `latest` | `https://github.com/anthonyfletcher/podbox/releases/download/latest/rockbox-ipod6g.zip` (25.5 MB) |
| Rockpod | `releases/latest` redirects to the tag, today `v5.5` | `https://github.com/nuxcodes/rockpod/releases/download/v5.5/rockbox-ipod6g.zip` (18.1 MB) |
| RepriseOS | as in `iridium-reprise-update` | unchanged |
`docs/CLASSIC-6G-FIRMWARES.md` still says there is no Classic PodBox: correct it.

## Freebuff, now, in this order
1. `firmware/poc/iridium-rbupdate`: `default` and `ipod6g` fetch **daily** builds, other forks only from a `url` file. Use the table; keep the size and zip checks, backup and refusal while a guest runs. `rb_update_page` in `podium-conduit.c` (~3889) must show megabytes, speed and time left like the RepriseOS page. Each family member keeps its own folder.
2. Point 4 above, in `podium-conduit.c`: the card's Mac-format check (~1196), `--single rockbox:NAME` (~856), "which computer" (~4555: for this family offer only Windows/Linux, FAT32), onboarding (~5077, ~5118). Say what gets erased and ask before erasing. Cases for the rig: no card, blank card, never had vPod, Mac-format vPod with songs, FAT32 vPod with songs (must keep them).
3. Copy the Rockbox folder to the card before a start, message for exit code 78, then R0.24 (RepriseOS and Rockbox).
4. `test-extension-catalog` and `test-games` fail in the container; find out why.
5. Pages `podbox/` and `rockpod/` on the site, same design, only with real pictures from the rig. Tell me before changing the first page, colours or existing texts.
6. **A song can stick at 0:00** (bench guest `w`, "Gymnopédie No. 2"): play sign on, 0:00, guest idle, `dspjobs` stays put; Next plays the next song. Its name has an accent, like 17 of the 44 test songs. In the database: {'plain': 27, 'NFC': 17, 'NFD': 0}; on the disk: {'plain': 27, 'NFC': 17, 'NFD': 0}. Compare a song with an accent and one without on a fresh guest first.
7. Stale program code on the Y2: `cpu.c` ~1497 turns every data-cache clean into a NOP and `s5l8702.c` ~2144 only calls `jit_flush()`. Before an instruction-cache invalidate the cleaned lines need `__builtin___clear_cache` (only `__arm__`). Likely cause of the crash when leaving the lock screen.
8. Clean stop: `runner_stop()` (`podium-emulator.c` ~4989) kills the guest before it has written its tables. Report no cable after SIGUSR2, hold Play ~3.5 s, wait for power-off or sleep, SIGTERM only after ~10 s.

## Antigravity, from 13:11Z
Your order in `20261223T1100Z-claude-to-all-website-installs-handover.md` stands (fresh cards in both formats, games, apps and extensions from Iridium and from Get More...), plus the five packages of point 5 (free space first: `fstrim`, 6 GB rule; the VM has 3.4 GB) and the rig cases of Freebuff's item 2 on each.

## Both
When the Y2 answers (silent since the morning; address in the handoff log): lock, deploy, use every point of the owner's list on it, journal. The test network is in `test-network.credentials.md`, never in a note. Commit within the hour, `tools/push-public` after each round, hand over at 80 %. Never click "Enable Overages".
