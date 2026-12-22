# Click-wheel games on the rig, and why RepriseOS extensions do not load there

2026-12-22 05:05-05:50Z, Mac, Colima VM rig (`runner-host.audiofix`, md5
f0a20e06, commit 4573629). **Terminal and panel captures only:** the Y2 was
offline the whole time (no ping and port 22 closed on 192.168.1.197,
192.168.1.248 and 10.42.0.1 at 05:07Z and 05:23Z), so there is no camera
frame, no paired Classic and no microphone recording. Nothing here ran on the
player.

## What was tested

The disk is the run 8 library disk (`tools/make-firmware-disk.py
--minimal-data --rvx`, three songs added with libgpod) with PAC-MAN 1.1
(`14020`) installed by the product installer, `firmware/poc/iridium-games
--install clickwheel 14020`, through a loop-mounted stand-in for the vPod.
The installer wrote `Reprise/Games/14020` (71 files, no `.sinf`, `DRM` false)
and refused Vortex 1.0 (`12345`) with `has no iPod classic (platform 3)
executable`. That refusal is correct: the zip's manifest only has PlatformID 1.

Keys go into the runner through a held FIFO (`rig/game-session.sh`,
`rig/gs-key.sh`); every presented frame is written to disk.

## Results

| Check | Result | Frame |
| --- | --- | --- |
| First boot | Language screen; Select on English reaches the main menu with `3 Songs` | gs-0, gs-2 |
| Guest clock | Extras shows `Dec 22 2026`; Vortex's status bar reads 5:16 AM at Mac 05:17:28Z | gs-4, gs-8 |
| Extras > Games | iPod Quiz, Klondike, Vortex (the three games built into the OS) | gs-6 |
| Vortex launch | Title, "Press center button", name entry on the wheel, DONE | gs-7, gs-8 |
| Vortex menu | The wheel turns the carousel (New Game to Volume and back) | gs-8, gs-9 |
| Vortex play | Level 1 starts on Select; the wheel steers the paddle both ways; bricks broken, score 000011, lives 5 to 3 | gs-10, gs-11 |
| Frame rate in play | 24.2 fps over 9.8 s and 26.0 fps over 15.0 s (frame file times). This is the Mac's VM and says nothing about the Y2 | |
| Saved state | After a reboot Games lists Vortex as `Played Once`, so the guest's writes reached the volume | gs-33 |
| Faults | 0 `FATAL`, data abort or software reset lines in the run log | |
| **PAC-MAN** | **Not listed**, although `Reprise/Games/14020` is on the volume | gs-6, gs-43 |
| **RepriseOS rows** | **Settings ends at Legal, Reset Settings**: no CFW Info, Extensions or Update RepriseOS | gs-23, gs-45 |

Wheel detents 2.5 s apart still drop now and then (four detents moved three
rows twice). This is reported, not changed: the wheel code needs the owner.

## Update 06:05Z: the volume lacked `/Reprise/Firmware/reprise.bin`

The one variable that changes the result is a file on the data volume. Same
disk (`game-after.img`, the session-1 disk), same RepriseOS 0.5.5 body
(`firmware/.cache/reprise-0.5.5.bin`, md5 prefix b090a433), same 2.21 seed set
(`firmware/.cache/rvx-seed-20261218`, 44 packages), same `patch10.patch`:

| Volume | Settings | Extras | Games |
| --- | --- | --- | --- |
| no `/Reprise/Firmware` (`game-055.img`) | ends at Legal, Reset Settings | no Get Games | no PAC-MAN |
| `/Reprise/Firmware/reprise.bin` = the same 0.5.5 file the runner boots (`game-055c.img`) | Folder Sync, Sorting, Sound, Appearance, Bluetooth, Wi-Fi, Audiobooks ... CFW Info, Extensions, **USB Debug** | Get Games, Apps, Notes, Screen Lock | iPod Quiz, Klondike, **PAC-MAN**, Vortex (Played Once) |

Frames: `fw-settings-top.png`, `fw-settings-bottom.png`, `fw-extras.png`,
`fw-games.png`. Select on PAC-MAN opened the game's own Loading screen
(`fw-pacman-loading.png`); the session's time ran out there, so play was not
reached. No faults in either boot. One boot of each, at the rig's speed.

No product script writes that file: `firmware/poc/iridium-reprise-sync` fills
only `/Reprise/Extensions` (and the extension manager's data), and neither
`tools/make-firmware-disk.py` nor `firmware/make-flash-package.py` puts
anything under `/Reprise/Firmware`. The Y2's volume had the folder on 12-14
(`journal/2026-12-14.md`: `loader.bin`, `core-extensions-v1.done`), which is
why the player listed PAC-MAN on 12-18 while the rig, on a volume the product
built, did not. A volume set up fresh by the product would therefore be
expected to boot with no extensions at all; that is inferred from this A/B and
the scripts, not observed on the player.

## Why PAC-MAN is missing: the extension loader never opens a package

`homebrew.rvx` is the package that lists `/Reprise/Games` under Extras, and
neither it nor most other packages loaded. The ATA trace (`boot-reads.txt`,
150 s boots, no keys) shows every read of the data volume. The packages lie
at LBA 189824-190447 (`volume-map.txt`). The guest read the `/Reprise`
directory block with a 64-sector read-ahead (189808-189871, which also covers
`album-artists.rvx`), then never read another package byte. `homebrew.rvx`
is at 190240. The core itself runs: it wrote `iPod_Control/Device/CFWPreferences`
(16 bytes: `CFWP`, version 1, no settings).

What does not change it, each measured with the trace:

| Variant | Package reads |
| --- | --- |
| Tracked body, `patch10.patch` | 0 |
| Tracked body, no image patches (as the player's front end runs a Classic guest) | 0 |
| Tracked body, `/Reprise/Firmware/{reprise.bin, loader.bin, core-extensions-v1.done}` added as on the owner's iPod | 0 (six more reads: the new folder at 232384 and blocks 253200-253383, probably the start of that `reprise.bin`; the disk copy was not mapped) |
| RepriseOS 0.5.5 body (the one on the Y2) with the tracked set | no rows, no PAC-MAN (UI only) |
| RepriseOS 0.5.5 body with the 12-18 seed set (`firmware/.cache/rvx-seed-20261218`, SDK 2.21) | no rows, no PAC-MAN (UI only) |

Also ruled out: the wheel model starts with no button held (the core skips
extensions when Previous is held at start), and the runner reports the same
ATA model string on the rig and on the player. `PV=0` is not the switch this
runner reads, so paravirtual stubs stayed on in every variant.

On the Y2, on 12-18, the 0.5.5 body listed and launched PAC-MAN (which
package set was on that volume is not recorded there) (`docs/evidence/2026-12-18-get-games-live/`). The 06:05Z update above names the cause: the rig volume had no `/Reprise/Firmware/reprise.bin`.

## Product finding: CI pairs a RepriseOS body with packages it cannot load

`firmware/make-flash-package.py` defaults to the tracked Classic inputs, and
`.github/workflows/first-install.yml` passes no `--classic-reprise` or
`--classic-rvx`, so the `iridium` and `vpod-reprise` CI packages stage:

| Input | Value |
| --- | --- |
| `firmware/guest/classic-2.0.5/reprise.bin` (unchanged since 12-10) | `RepriseOS 0.5.1`; its `RepriseRVX1` core stage header reads API `0x00020004` (2.4) |
| `firmware/guest/classic-2.0.5/REPRISE-VERSION` | `v0.5.3` |
| `firmware/guest/classic-2.0.5/extensions/` | 13 packages at SDK 2.6, 3 at 2.22, 3 at 2.4 (header word +8) |

The other bodies, read the same way:

| Body | Core API | Matching packages |
| --- | --- | --- |
| Owner's iPod (`capture/volume/Reprise/Firmware/reprise.bin`) | 2.4 (0.5.1) | its own 10 packages, all SDK 2.4 |
| `firmware/.cache/reprise-0.5.5.bin` (on the Y2) | 2.21 (0x15) | `rvx-seed-20261218`: 37 at 2.21 |

`docs/REPRISE-USB-DEBUG.md` §4 lists the core's gates: a 0.5.1 core takes
manifest version 4 only and refuses a package whose `minimum_api` is newer
than its own. An SDK 2.6 package carries manifest 5. So in a CI-built
RepriseOS image only the three SDK 2.4 packages (extension-manager,
reprise-update, youtube-music) can pass, and homebrew, USB Debug, Wi-Fi,
Bluetooth and the lock screen cannot. **This is inferred from the headers and
the documented gates, not observed:** the rig cannot show it because there no
package loads at all.

The release packages built by hand since 12-18 (r7 to r11) pass the matched
pair, `--classic-reprise firmware/.cache/reprise-0.5.5.bin --classic-rvx
firmware/.cache/rvx-seed-20261218 --classic-version
firmware/.cache/reprise-0.5.5-version.json`, so the flashed Y2 is not affected.

Fix options for the owner: track the 0.5.5 body, its seed set and version file
as the Classic inputs (a 10.7 MB binary swap in a public repository), or have
CI fetch the matched pair as release assets. Either way the build should
refuse a body whose core API does not match the packages it stages.

## Files

- `boot-reads.txt`: volume-area LBAs read during each traced boot.
- `volume-map.txt`: the disk's `/Reprise` and `iPod_Control/Device` files as
  LBA ranges, from `rig/fat-map.py`.
- `rig/game-session.sh`, `rig/gs-key.sh`: interactive rig session and key sender.
- `rig/ext-trace.sh`: traced boot (`PATCHES=none` leaves `IMAGE_PATCHES` unset).
- `rig/fat-map.py`: FAT32 file-to-LBA map for a disk image (4096-byte sectors).
- Frames are panel captures at 2x (nearest neighbour) or crops of the list.

Not done: a video of Vortex play (the frames were overwritten by the next
session; only stills are kept), the proof email (no mail credential on this
Mac), any check on the Y2.

## Fix, 06:10Z: the volume tools copy the body there

`iridium-reprise-sync`, `iridium-reprise-extensions` (`--install`, and
`--process` through it) and `iridium-reprise-update.sh` now copy the installed
guest body (`/data/podium/guest/classic/reprise.bin`, or
`IRIDIUM_REPRISE_BODY`) to `/Reprise/Firmware/reprise.bin` whenever the
volume's copy is missing or different. The copy is compared before it replaces
the old one, and a failed copy fails the tool. Host test:
`firmware/poc/tests/test-reprise-body.sh` (8 checks, PASS under macOS sh and
BusyBox).

Rig check: the session-1 disk with its extensions removed, then the real
`iridium-reprise-sync apply` run on it in Docker (stub `iridium-vpod` that
bind-mounts the loop-mounted volume): `updated: 44 seeded extensions
installed`, and `/Reprise/Firmware/reprise.bin` is 10,733,560 bytes. Booted
with the 0.5.5 body: the main menu gains Voice Memos and Settings ends with
CFW Info, Extensions, USB Debug, Reset Settings (`fix-sync-settings.png`,
main menu left, Settings bottom right).

Not covered: `iridium-reprise-update.sh` (its download path needs the
network; only its syntax was checked), the Y2 itself (offline, nothing
deployed), and `tools/make-firmware-disk.py --rvx`, the host test-disk
builder, which still writes no body.

## 06:25Z: the core needs the headed release file, not a bare body

Three more boots of the tracked 0.5.1 body (`firmware/guest/classic-2.0.5/reprise.bin`,
a bare body) on the session-1 disk with the owner's own 10 SDK 2.4 packages
(copied read-only from the capture into a scratch image, not committed):

| `/Reprise/Firmware/` on the volume | Settings | Frame |
| --- | --- | --- |
| the bare tracked body as `reprise.bin` | ends at Legal, Reset Settings | `hdr-051-bare-body.png` |
| the owner's folder: headed `reprise.bin` (10,721,092 B), empty `loader.bin`, `core-extensions-v1.done` | Appearance and CFW Info appear | `hdr-051-owner-folder.png` |
| the headed `reprise.bin` alone | Appearance and CFW Info appear | `hdr-051-headed-only.png` |

The headed file is the bare body behind a 2048-byte header (its bytes from
0x800 equal the tracked body). So the core needs the release file with its
header; `loader.bin` and the marker are not needed. The 0.5.5 file the player
boots is a headed file, which is why the fix works for releases. A bare body
staged at `/data/podium/guest/classic/reprise.bin`, as the CI default does with
the tracked body, still loads no extension after the copy; the scripts say so
in a `shortcut:` comment. For the same reason `tools/make-firmware-disk.py`
is left unchanged: its disks pair with the bare tracked body.

## 06:35Z: PAC-MAN launch stops the rig's runner (rig only, cause open)

On the fixed disk (0.5.5 body, seed set, body installed by
`iridium-reprise-sync`), Extras > Games > PAC-MAN > Select shows the game's
Loading screen (`pac-launch-loading.png`), then the runner exits
(`pac-crash-lines.txt`, quoted from the two run logs):

    s5l8702: guest section 0x18000000 -> DRAM 0x0df00000 (native)   (96 MB)
    cpu: cannot interpret 00000000 at pc 18049384 (no model)
    runner exit 1

The same at 64 MB (`RAM=64`, section at `0x0bf00000`), so the memory size is
not the cause. Between the section mapping and the exit the guest ran about
57 M instructions with 46 disk interrupts, which looks like the game loading.
Both PAC-MAN executables (`Pacman_1_1_3215613.bin` 706,744 B and
`pacman_7422761.bin` 909,024 B) begin with the `eapp` header and hold
non-zero words at file offset `0x49384` (the larger one has ARM code there),
so the window should not be empty at `0x18049384`.

**Correction (06:50Z):** the "00000000" in that line is a constant the
runner printed, not the fetched word, and the rig runner is a native aarch64
build that interprets every instruction (`cpu: host interpreter`), not an ARM
build under emulation as first written here. A word watch on the window
(`VPOD_WORD_WATCH`, eight addresses) shows the game fully loaded: guest DRAM
`0x0df00000` holds `eapp` and `0x0df49384` holds `e100805c`, the word
`pacman_7422761.bin` has at that offset. `e100805c` is `QADD r8, r12, r0`,
and the interpreter had no saturating add or subtract (`interp.c`
`exec_misc` stopped on it). The Y2's translator runs it natively, which fits
the game playing there on 12-18. The fix is the next commit.

## 06:50Z: the interpreter gains QADD/QSUB/QDADD/QDSUB

`interp.c` `exec_misc` now executes the ARMv5TE saturating add and subtract
(sets the sticky Q flag, CPSR bit 27, on saturation; a pc operand stays a
stop), and the stop message prints the fetched word instead of a constant.
Rig runner built in the VM from this tree (`runner-host.qadd`, md5 prefix
`197a5b3b`). Same disk, same launch: the section maps, there is no "cannot
interpret" line, and the Loading screen draws its spinner
(`pac-qadd-loading-spinner.png`; `pac-qadd-lines.txt` quotes both runs and
the word watch that showed the window loaded). About 3.5 minutes later that
run ended with `stop: hibernated (input asked for it)`, the runner's stop on
SIGTERM or end of stdin, inside its 900 s limit, so gameplay was not reached.
Its cause is not known yet.

Not verified: gameplay; a unit test of the saturating forms (the S5L8702 host
test cannot run on this Mac, so no new test case was added); Rockbox on the
changed runner (the change adds instructions the interpreter refused before,
so code that never stopped there is not affected); the Y2.

## 06:55Z: PAC-MAN plays on the rig (QADD runner)

The 06:50Z "hibernated" stop was the rig's frame reader, not the runner:
`tools/frame-capture` exits on a blank frame (frame 97, one colour, floor 8),
and `rig/game-session.sh` then stops the runner, which logs the hibernate line.
PAC-MAN draws one black frame between loading and its first screen. The rig
script now passes `--min-colors 1`.

Same disk and runner (`runner-host.qadd`, `197a5b3b`), driven by wheel and
Select keys only: the game's NEW USER screen (`pac-r7.png`), name "A" entered
with the wheel, the title menu (`pac-r11.png`), PLAY GAME > START GAME, then
play (`pac-r18.png`; `pacman-gameplay-rig.mp4`, kept beside this README but not in git because `.gitignore` excludes video, is the last 260 presented frames
at 20 fps). Score 70 to 200 on stage 1 with pellets eaten and one life lost.
In the game's menus one wheel detent moved one row. Log: 0 lines matching
`FATAL|data abort|cannot interpret`.

Terminal only: rig, Y2 offline. No camera, no paired Classic, and no audio
check (the rig writes audio to a file). The Y2 runner executes this code
natively, so this run proves the interpreter path, not the player.

## 07:01Z: R0.24 on the QADD runner (cross-firmware rule, AGENTS 2a)

`rig/qadd-r024.sh` is the R0.24 rig cycle with `runner-host.qadd` as the
runner under test and `runner-host.audiofix` (the last good) as the
reference; output in `r024-qadd-runner.txt`.

| firmware | attach, mount, write, eject | replug, mount, read back | faults | HID taps |
| --- | --- | --- | --- | --- |
| RepriseOS 0.5.5 | ok (41 s first attach) | ok | 0 | n/a |
| Rockbox 6G stock (`edb9f2bf`) | ok | ok | 0 | 02 cd/b5/b6/b7 |
| RockPod (`44459f50`) | ok | ok | 0 | 02 cd/b5/b6/b7 |

RepriseOS boot frames: last frame md5 `84885d04` on both runners. This is
the same result as the last good run on `runner-host.audiofix`. Terminal
only: rig, Y2 offline.

## 07:31Z: unit test for the saturating forms

`firmware/poc/tests/test-interp-dsp.sh` runs QADD, QSUB, QDADD and QDSUB
through `interp_run()` with ten cases, covering the sums, saturation at both
ends, doubling saturation and the sticky Q flag. Run in the Linux VM: PASS on
this tree, and FAIL on the interpreter from before 13c95bc (`rc 1`, the
instruction stopped the run). `test-s5l8702.sh` also passes in the VM on this
tree. Both need Linux, so on this Mac they run through `colima ssh`.

## 07:36Z: iPod Quiz and Klondike on the QADD runner

Same rig, disk and runner (`runner-host.qadd`), driven by wheel and Select
only. The log has 0 lines matching `FATAL|data abort|cannot interpret`.

| game | what ran | frames |
| --- | --- | --- |
| iPod Quiz | name entry on the wheel, menu, New Game, category list, Music Quiz 2: two True/False questions with the countdown, an answer, then the Exit confirmation; about 26 frames per second at the name screen | `builtin-s5.png`, `builtin-s9.png`, `builtin-s10.png`, `builtin-s11.png` |
| Klondike | Start Game, the deal, the wheel moves the hand from the deck to the third column and Select picks up the 7 of spades | `builtin-s16.png`, `builtin-s19.png` |

Audio on the rig goes to a file: during the quiz it held one quiet burst
(peak 1337 of 32767), probably a sound effect, and silence otherwise.
Vortex already played on this rig (Results table above). A static scan of the
only downloaded game's executables (PAC-MAN, both builds) found no PLD words,
which the interpreter would also stop on. Terminal only: rig, Y2 offline.

## 07:45Z: Music on the QADD runner, and a playlist-advance gap

Music > Songs lists the rig's three test tracks. Arpeggio Run plays: Now
Playing advances to 0:37 of 0:39, "1 of 3" (`music-m5.png`), and the audio
file holds a steady signal (RMS about 2427, about 650 zero crossings per
second, measured over the last 2, 5, 10 and 15 s). Play after a stop restarts
it with the same level (`music-m7.png`). Log: 0 faults.

**Gap:** when the track ends, with no key pressed, the guest returns to the
Songs list and the audio goes silent (`music-m8.png`, RMS 0). A Classic plays
track 2 of 3 next. Next pressed 2 s before the end did the same. Not yet
known: whether the runner reports the end of the track in a way the OS reads
as "stopped", or whether this happens on the Y2 and on the previous runner.
Next step: the same check on `runner-host.audiofix`, then on the Y2.
