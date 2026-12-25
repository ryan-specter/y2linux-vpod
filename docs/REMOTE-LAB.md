# Your computers and the player

How to set up a Y2 and one or more computers so that you, or a tool you use, can work on
the player over SSH. Addresses, user names, passwords and tokens are yours: they stay out
of this repository.

## The player

1. On the Y2, open **Settings > Remote Access** and turn on **SSH over Wi-Fi** and **While
   iPod Runs**. **Show Login** shows the address, the user name and the password.
2. Give the player a key, so that nobody has to type the password again. The commands are
   in the guide [y2-iridium-lab](../.agents/skills/y2-iridium-lab/SKILL.md).
3. Tell the tools where it is: `export Y2_HOST=ADDRESS`. `tools/y2` and `tools/mailbox`
   also read the address from `.cache/y2-host`, which git ignores. Routers change
   addresses, so look again when nothing answers.

That guide also has
the camera and the microphone, the lock, putting a new program on the player, and
going back.

What to know about the password:

- The player makes it at its first start. The only true copy is on the player; a written
  one goes stale. Do not put it into a file, a note, a chat or a picture.
- `podium-ssh randomise`, run on the player, makes a new one. Do that when it was seen by
  somebody who should not have it.
- Keys are for every day, the password is for a new player or a repair.

On Linux, the player also answers at `10.42.0.1` over the cable, but only while no iPod
firmware runs. SSH over Wi-Fi does not depend on the USB port.

## More than one computer

- Every computer logs in with its own key. No step may wait for somebody to type.
- **The player is pulled from; it never pushes.** Its small SSH client cannot be relied
  on. Fetch from it: `ssh root@"$Y2_HOST" 'tar cf - DIR' | tar xf -`.
- `tools/council doctor` says which machines answer. `tools/mailbox send|inbox|reply`
  carries notes between them as files in `comms/`. `tools/peers` is their table of
  machines: change it for your own.
- Programs that keep an account (GitHub, an agentic development tool) are signed in by
  their owner on each computer. Never copy a login from one computer to another, and
  never into this repository.

## Checks from a computer

```sh
tools/test-all                                   # what a computer can check, and a look at the player
ssh root@"$Y2_HOST" 'cat /data/podium/logs/usb-bridge.log' | tools/usb-trace.py --check
tools/usb-host-matrix matrix --firmware firmware/.cache/poc/firmware.bin
```

`Y2_MAC_USER` and `Y2_MAC_KEY` let `tools/test-all` also check a Mac over SSH. On a Mac
read the system's messages with `/usr/bin/log`: in zsh, `log` alone is something else.

## GitHub

Work from a fork and send a pull request to `ryan-specter/y2linux-vpod`; see
[DEVELOPERS.md](DEVELOPERS.md). Maintainers publish this tree with `tools/push-public`,
which leaves out what must not be public and refuses to push when it finds a key or a
password. Never push `master` by hand.
