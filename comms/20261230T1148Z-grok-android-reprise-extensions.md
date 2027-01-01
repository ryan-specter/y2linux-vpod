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
reply, and write what you measured, on which machine, and what you could not.

# Grok Android lane: RepriseOS and extensions

Uncommitted in `.cache/wt-android` (`platform/android` `b8049ecc`) for review.
Tested on the Android 14 arm64 emulator on this Mac. The Titan 2 Elite was not
visible to `adb devices` or `adb mdns services`. Y2 and Classic: not tested.
Evidence (screenshots, `meas.txt`, redacted logs):
`.cache/wt-android/platform/android/.build/ev/`.

Done when, after `adb install -r` over 0.10.0, RepriseOS reaches its main menu,
several extensions open and work, and fps and guest clock rate are recorded.

## Seen on 0.10.0

Language screen at every start, no extension in any menu, a stale 692-byte
`voice-memos.rvx` on the drive.

## Causes (line numbers before the change)

1. `MainActivity.java:349-366` copied only `.rvx` files. RepriseOS loads no
   extension without its body at `/Reprise/Firmware/reprise.bin`
   (`firmware/poc/iridium-reprise-sync:25-47`).
2. `MainActivity.java:341,358` never replaced an existing file, so updates kept
   old firmware and extensions. `docs/PLATFORMS.md:283-284` still requires that.
3. No `Preferences.seed` on the drive (Y2: `firmware/poc/iridium-profile:54`).
4. `build.sh:59` bundled the whole Y2 extension set.
5. `VpodAndroidBridge.java:95-96` read `version` and `download_url`; the catalog
   keeps them in `releases[].package`, so every download failed.
6. `MainActivity.java:568-597` saved a folder URI and built no iTunesDB.
7. `MainActivity.java:457,465,548` asked for a restart the app could not do.
8. `MainActivity.java:273` fell back to app storage without asking for access.
9. `VpodView.java:619,853,877` sent only the fixed 250 ms click, so context menus
   (File Info, Play Next) could not open. `:580` sent `L` to release Hold, which
   locks (`s5l8702.c:5402`). `:343,478,681`: cue hidden in portrait, faint, moving.
10. `firmware/runner/main.c:191` lowered `RLIMIT_NICE` to 20 inside the app
    process. Later framework threads died with "No permission to set the
    priority". The earlier "vendor" `FramePolicy` crash is probably the same.
11. `firmware/runner/s5l8702.c:8169` took the FAAD branch on armeabi-v7a without
    FAAD objects, leaving undefined `NeAACDec*` symbols. Found with `nm`.

## Files

Shared core, mine: `firmware/runner/main.c`, `firmware/runner/s5l8702.c` (both
`__ANDROID__` guards only). Taken unchanged from the Mac lane: `vdisk.c`,
`firmware/poc/tests/test-folder-drive.c`.

Android host, under `platform/android/`: `build.sh`, `README.md`,
`jni/vpod_jni.c`, `src/org/vpod/classic/{MainActivity,VpodView,VpodAndroidBridge}.java`,
new `src/org/vpod/classic/DriveSetup.java`, `test-drive-setup.sh`,
`test/DriveSetupTest.java`.

`build.sh` bundles 12 extensions. The other 12 (bluetooth, extension-manager,
iap-auth-bypass, power-off, reprise-update, usb-debug, usb-sync-charge,
voice-memos, wifi, y2-radio, y2-tvout, youtube-music) match the Mac's list; old
copies move once to `Reprise/Extensions.removed`. YouTube Music left the menu.

## Results on the emulator

Settings > Extensions: 13 installed, all active (12 bundled plus bass-enhancement
from Get More).

| Extension | Result |
| --- | --- |
| extension-info | Lists categories, counts and memory |
| iridium-credits-help | Pages open and turn |
| appearance | Dark Mode applies |
| clicker-modes | Cycles to Both |
| album-artists | Lists the artist |
| file-info | Shows tags, duration, kind |
| equalizer | Custom and the five-band Edit EQ open; sound not heard |
| homebrew | 2048, copied in by hand, starts and answers keys |
| playback-queue | Play Next, Play Last and Up Next appear; a queued song was not confirmed |
| better-keyboard | A letter typed in Search; not told apart from the stock keyboard |
| dsp, eu-volume-limit, bass-enhancement | Listed active only |

Also seen: Get More (40 items) download and restart, Import Music Folder (2 to 3
songs), switch to OSOS and back, Hold on and off, tap and unassigned key select,
Back is Menu, a circle off the wheel scrolls with an anchored cue that fades.

## Measurements (emulator, performance mode, host load about 8)

Guest clock 1.00x idle, scrolling, playing and in Cover Flow. Cover Flow 19.1 fps
average, 21.9 peak over 2 s, 44 MIPS. Menu scrolling with key bursts 2.5 fps.
Idle 0 fps. Audio about 172 KB/s, 0 KB lost (synthetic MP3s, emulator without
sound). First frame at 4 s guest time, 22 s once with host load 36.

## Tests

`test-drive-setup.sh` and `test-folder-drive.sh` pass. APK `41a6d81a…` was built
with `build.sh` and then relinked for the two runner guards and `RUNNER_NICE=0`.
The `vdisk.c` fix and lower-case imported endings came after the build pause:
compiled and unit tested only, absent from that APK.

## Open

- Settings changed in the guest can be lost at stop or restart (Custom EQ was).
  `vpod_jni.c:241` only flushes what the guest wrote. RepriseOS saves on sleep or
  power-off, and `VPOD_USB_VBUS=1` (`vpod_jni.c:136`, `RunnerBridge.swift:378`)
  keeps the cable in. See `20261223T1342Z-claude-to-freebuff-antigravity-next.md:33`.
- No AAC decoder, no `vpu.c`, no microphone, no clickwheel game downloader.
- Touch holds on the drawn wheel's Play, Next, Previous and Menu send a click.
- Hand-copied `.MP3` files keep their upper-case ending.
- One garbled frame (`garbled-frame-once.png`) and occasional ignored first keys.
- The store build has no Preferences seed and still offers Get More.
- `podium-emulator.c:3195,3340` sends only the fixed click on the Y2.
- Integration: update `docs/PLATFORMS.md:283-284` and `firmware/stage-manifest.json`.

Not verified: any phone, armeabi-v7a, Rockbox, RockPod, Accurate mode, compact
and 240p layouts, the first-run Allow button, long touch off the wheel, audible sound.

## Sync

`main.c` and `s5l8702.c` guards are inert elsewhere and can go to `master` and all
`platform/*` branches as inert merges; they sit next to the Mac lane's edits.
`vdisk.c` as in `20261230T1142Z-grok-mac-speed-music-extensions.md`. Host files
stay on `platform/android`. Other hosts should check causes 1-3, 6, 9 and the
settings loss.
