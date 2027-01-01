Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Grok Mac lane: frame pacing, music playback and extensions

Uncommitted in `../vpod-port` (`platform/macos` `38d677e9`) for review. Measured on this
M1 only. Y2 and Classic: not tested. Evidence: `docs/evidence/2026-12-30-grok-mac/`.

Done when RepriseOS runs at 1x on the Mac, transitions keep their frames, music plays,
and the extensions that suit a computer load and can be managed.

## Causes (line numbers before the change)

1. `frameout.c:51,172`: macOS has no `F_SETPIPE_SZ` and an 8 KiB FIFO. Each piece of a
   frame waited for the next housekeeping pass, about 150 ms per frame. A writer thread
   now drains it. The CPU was mostly idle in `poll`; the JIT ran 99.97% of instructions.
2. `cpu.c:47`: `poll()` rounded waits up to whole milliseconds and the 1 kHz timer lost
   ticks. A critical kqueue timer replaces it. `main.c:193`: QoS class instead of nice.
3. `vdisk.c:402,1466`: the FAT broke after the first flush above 256 MiB of files.
4. `vpod-drive-ctl:270`: unsigned iTunesDB, so No Music.
5. `vpod-drive-ctl:247,627`: files were named `VPxxxxxx.MP3`. `podium-library.c:819`
   lowers only film endings, and the Classic opens such a track and stays at 0:00.
   The Mac now lowers endings on disk. Other hosts that index in place (Android's
   `Music` folder too) will hit this with upper-case names. A shared fix must also
   make the lookups at `podium-artwork.h:422,487` ignore case.
6. `s5l8702.c:8160`: no AAC decoder on arm64. AudioToolbox now decodes it.
7. `firmware/rvx/extension-manager/main.c:129` only hands off to Iridium. The Mac has
   its own Get More menu (Device > Get More, Cmd+G) in direct builds.
8. `vpod-drive-ctl:205,424` reseeded removed extensions at every start, `:1034` put
   homebrew zips in `Games_RO`, and `RunnerBridge.swift:755` returned before the runner
   had saved the drive.

## Measured (two MP3s, same drive, loaded host)

Transitions 4.7-6.4 -> 25.6-28.7 fps; median frame 157-173 -> 34 ms; drops 4-6 -> 0;
key to transition 295-435 -> 149-171 ms; timer ticks per 2 s about 1350-1770 ->
1811-2000; guest/wall 1.000 both. With animated artwork: 6.6-7.0 -> 18.0-25.4 fps,
0-2 drops. In the app, music gave 4.85 MB of non-silent PCM and 0 underruns.

## Files

Shared: `firmware/runner/{frameout,cpu,main,vdisk,s5l8702}.c`,
`firmware/poc/tests/test-folder-drive.c`, `test-frameout-small-pipe.sh` (new).
Mac: `platform/macos/{excluded-extensions.txt (new),vpod-drive-ctl,vpod-install-ctl,
vpod-host-ctl,vpod-library-ctl,build.sh,test-macos-host.sh,README.md}`,
`Sources/VpodMac/{RunnerBridge,main,AudioEngine,Popovers}.swift`.
Not mine: `SimulatorView.swift`, `test-trackpad-combo.*`, the trackpad parts of
`README.md` and `test-macos-host.sh`, `podium-emulator.c`.

## Sync

`vdisk.c` and its test: all other seven branches (`linux`, `alpine-armv7`, `windows`,
`ios`, `android`, `y2reborn-sdk`, `iridium-y2`) and `master`. `frameout.c`, `cpu.c`,
`main.c`, `s5l8702.c` act only off Linux; `ios` benefits, the rest can take them as
inert merges. The Android lane edits `main.c` and `s5l8702.c` nearby.

## Tests

`test-frameout-small-pipe.sh`, `test-folder-drive.sh`, `tools/hwmap check` and sections
1, 4, 7b, 8 of `test-macos-host.sh` pass. MP3 plays on RepriseOS and osos, AAC on
RepriseOS. 2048 and Balance installed from the live catalog through `vpod-install-ctl`.

## Not verified

Full `build.sh` (disk full; syntax only, the app was assembled by hand), full
`test-macos-host.sh`, store and x86_64 builds, clicking through the Get More menu,
relaunch on exit 75, playing a game, Rockbox, Linux builds, microphone recording.
Open: video, host microphone, the other `vdisk.c` write-back risks from the 11:10Z note.
