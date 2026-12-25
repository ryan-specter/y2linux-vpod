---
name: y2-iridium-lab
description: Use when a developer has an Innioasis Y2 and wants to develop and test an iPod Classic firmware, an extension or a shared fix on it. Sets up Iridium Full with SSH, a camera and a microphone, runs a firmware without a package, lists the test tools, and holds the regression gate every shared change passes.
metadata:
  version: "2"
---

# Develop and test on a Y2 with Iridium Full

Iridium Full carries every firmware, the Rockbox slot, the extensions and the
Linux desktop. You switch firmwares without flashing. Single-firmware packages
are what you release, not what you develop on.

## 1. Set up the player (once)

1. Flash `rom_y2.zip` from
   <https://github.com/ryan-specter/y2linux-vpod/releases> with Innioasis Updater
   CE, or SP Flash Tool with **Download Only**. This erases the player's data, so
   its owner says yes first. Never write anything but BOOTIMG, RECOVERY, ANDROID
   and USRDATA (`AGENTS.md` 4).
2. Put a microSD card in and answer the first-start questions. Join your Wi-Fi.
3. **Settings > Remote Access:** turn on **SSH over Wi-Fi** and **While iPod
   Runs**. **Show Login** shows the address and the password. SSH is off until
   you do this. While a firmware runs, the USB port belongs to it, so Wi-Fi is
   the way in.
4. Install your key, so that no tool needs the password. Type the password
   yourself; it goes into no file, note or prompt:

```sh
ssh-keygen -t ed25519 -f ~/.ssh/y2_ed25519          # skip if you have one
ssh root@ADDRESS 'cat >> /root/.ssh/authorized_keys && chmod 600 /root/.ssh/authorized_keys' < ~/.ssh/y2_ed25519.pub
ssh -i ~/.ssh/y2_ed25519 root@ADDRESS 'podium-flags status'
export Y2_HOST=ADDRESS                              # tools/y2 and tools/test-all read it
```

   Keys live in `/data`, so an update keeps them. `Connection refused`: look at
   Remote Access again. A guest runs and SSH is gone: "While iPod Runs" is off.
   `tools/y2 net up` (SSH over the cable, `10.42.0.1`) is for Linux computers and
   works only while Iridium's own menus are on the screen.
5. Place the player so that this computer's **camera sees its screen and wheel**
   and the **microphone hears it**. Leave it there. Check both:

```sh
tools/cam-shot /tmp/y2.png            # open it: can you read the screen?
tools/audio-mic-check --host "$Y2_HOST" --seconds 8    # while a song plays, quietly
```

   `audio-mic-check` answers with its exit status: 0 music, 1 noise or stutter,
   2 silence, 3 could not run.

## 2. Share the player

Before you stop a firmware, restart the menus, change USB or touch the card:

```sh
ssh root@"$Y2_HOST" 'cat /data/podium/LOCK 2>/dev/null'     # somebody at work? wait
ssh root@"$Y2_HOST" 'echo "NAME what-you-do $(date +%s)" > /data/podium/LOCK'
ssh root@"$Y2_HOST" 'rm -f /data/podium/LOCK'               # when you are done
```

A lock older than 30 minutes may be taken over; say so in the journal. Reading
logs needs no lock.

## 3. Run your firmware without a package

These steps come from the code of the tools named. They were not run on a player
for this text, so read what each one prints.

**A Rockbox build.** Each build has a folder `/data/podium/rb/<id>`. An empty file
`classic` there means "iPod Classic machine":

```sh
ssh root@"$Y2_HOST" 'd=/data/podium/rb/myfork; mkdir -p $d && printf "MyFork\nOne short line\n" > $d/label && : > $d/classic'
ssh root@"$Y2_HOST" 'iridium-rbupdate myfork --url https://YOUR/rockbox-ipod6g.zip'   # firmware stopped
ssh root@"$Y2_HOST" 'iridium-flavour set rockbox --rockbox-build myfork && iridium-flavour restart'
```

**A firmware built on Apple's 2.0.5.** It takes RepriseOS's place; keep the old file:

```sh
ssh root@"$Y2_HOST" 'cd /data/podium/guest/classic && cp -n reprise.bin reprise.bin.official'
ssh root@"$Y2_HOST" 'cat > /data/podium/guest/classic/reprise.bin.new' < body.bin
ssh root@"$Y2_HOST" 'cd /data/podium/guest/classic && md5sum reprise.bin.new && mv reprise.bin.new reprise.bin'
ssh root@"$Y2_HOST" 'iridium-flavour set vpod-reprise && iridium-flavour restart'
```

Do not press "Update RepriseOS" then: it installs the official one again.

**Back to normal:** `iridium-flavour set iridium && iridium-flavour restart`, and
`mv reprise.bin.official reprise.bin`.

`iridium-flavour list | show | set | onboard | restart` acts like any package
without flashing. `iridium-flavour onboard` asks the set-up questions at the next
start; **Settings > Reset > Set up again** does it from the menus.

**A changed program of ours:** copy it to `<path>.new`, compare the md5,
`chmod 755`, `mv`, then run `iridium-repair snapshot`. Without the snapshot the
next start puts the old file back.

## 4. Look and listen, then claim

Never assume what is on a screen, on the player or in the VM. Look at it with
the camera, then take a screen capture. Listen with the microphone. The rule,
and the one sentence that switches it off, is `AGENTS.md` 0b.

| Question | Tool |
| --- | --- |
| What does the owner see? | `tools/cam-shot out.png`, `tools/capture-camera.sh` for video |
| What did the panel get? | `tools/panel-shot out.png --host root@$Y2_HOST` (480x360) |
| Is there music in the air? | `tools/audio-mic-check --host $Y2_HOST` |
| Does each firmware start, take keys and draw? | `tools/e2e-guest.sh --host root@$Y2_HOST --modes "reprise rockbox:rockpod"`, or `--all`; takes the lock itself |
| Press keys as a hand does | on the player: `iridium-testkeys &`, then `iridium-flavour restart` (programs open the keys at their start), then `echo "down*3 enter wait:500 menu" > /run/iridium/keys` |
| Everything that needs no player | `tools/test-all --device off`; `tools/test-all --list` shows the names |
| Why did it stop? | `tools/y2 logs`, `/data/podium/logs/` |

Use it as an owner does, also outside your own task: play a song, play a video,
start a game, open an extension. Check that a feature does what it says. Balance,
for example, has to make one side louder than the other in a recording.

Do the same on a real iPod Classic beside it when you have one, in one camera
picture. If not, write `not tested on real hardware`.

## 5. Whose bug is it?

| What goes wrong | Look here first |
| --- | --- |
| Crash, timing, memory, sound, disk, screen, USB inside any firmware | `firmware/runner/` |
| Keys, power, start and stop of a firmware | `firmware/poc/podium-emulator.c` |
| Iridium's menus, set-up, updates | `firmware/poc/podium-conduit.c`, `firmware/poc/iridium-*` |
| Handing the USB port over | `firmware/poc/podium-usbd` |
| Wi-Fi, Bluetooth, radio | `firmware/poc/podium-radio-ctl`, `podium-radio.c` |
| One firmware's own menus or private code | that firmware's own project |

Two firmwares that rely on the same hardware behaviour share the fix. Repair that
behaviour in the runner. Never ask for a firmware's name there (`AGENTS.md` 2a).

## 6. The regression gate

A shared change is done when every other firmware on the same path still works.
Run the same check on each, before and after:

| You changed | Run |
| --- | --- |
| Anything in `firmware/runner/` for the Classic | RepriseOS, iPod Classic 2.0.5, Rockbox 6G, PodBox and RockPod: start, wheel, a song you hear |
| The same for the iPod Video machine | the Video's own OS and its Rockbox |
| **Anything on the USB path** | **`tools/usb-guest-check`, all five firmwares, before the pull request** |
| Menus, set-up, packages | the matching `firmware/poc/tests/test-*`, and one start as each flavour |

`tools/usb-guest-check` puts each firmware on a virtual USB port and checks: the
disk appears, mounts, takes a write, reads it back, ejects, and comes back after a
replug. (If your copy of the tree doesn't have the tool yet, do these six steps by hand
with each firmware, and write that in the pull request.) Its register accesses trap
like the player's. That matters: in a plain
build in the VM a real crash never showed, while the Y2 had it every time, because
there the bridge can act between two register accesses of the firmware's interrupt
routine. A pass in the tool is not a pass on the player. Say which one you have.

The rows are in `docs/plan/10-regression-matrix.md`. If one firmware got worse, the
change does not go in.

## 7. Give it back

One problem, one pull request to `ryan-specter/y2linux-vpod`, with
`.github/PULL_REQUEST_TEMPLATE.md` filled in. Developers build on Iridium Full so
that one downloader, one updater and one set of tools serve everybody; do not keep
a private copy of the runner or the Linux tools.

## Done when

- The claim has a camera picture or a recording, the commands, and the build's
  hash in `docs/evidence/<date>-<topic>/README.md`.
- Every firmware on the path has a result, or a reason why it could not run.
- The player is back on its normal flavour, and the lock is gone.
