# Remote lab: the Linux workstation, the Mac and the player

This is the working arrangement for the Linux workstation, the Mac and the Y2.
It contains no private keys or passwords: keys live in each user's `~/.ssh` and
are never committed, and each AI CLI keeps its own login.

## Endpoints

| From | To | Command | Address | User | Key |
|---|---|---|---|---|---|
| Linux | Mac | `ssh mac` | `192.168.1.173` | `ryan` | `~/.ssh/mac_ed25519` |
| Mac | Linux | `ssh iridium-linux` | `192.168.1.253` | `deck` | `~/.ssh/iridium_linux_ed25519` |
| Mac | Y2 | `ssh y2pod` | `192.168.1.108` | `root` | `~/.ssh/y2linux_ed25519` |
| Linux | Y2 | `ssh y2` | `192.168.1.108` | `root` | `~/.ssh/y2_ed25519` |

The Mac's existing `y2` host is its Colima configuration and is left alone.
`y2pod` is the player.

The Linux workstation runs `sshd` on port 22 and the Mac runs Remote Login.
Both directions are key-only in practice; the Mac key is in the Linux
`~/.ssh/authorized_keys` and the Linux key is in the Mac's. The Mac key is also
in the Y2's `/root/.ssh/authorized_keys`, so the Mac can run the player tests
without going through the Linux workstation.

## AI CLIs

- Linux Claude Code: `/home/deck/.local/bin/claude` (2.1.337).
- Mac Claude Code: `~/.local/bin/claude` (2.1.337), installed with the native
  installer; `~/.zshenv` puts `~/.local/bin` on the non-interactive path. The
  Mac copy is installed but not signed in: `claude -p` returns `Not logged in ·
  Please run /login`. Run `claude` once at the Mac's desktop and complete the
  browser sign-in; the login is user-specific and is not copied from the Linux.
- Freebuff: the Linux AppImage and the Mac `/Applications/Freebuff.app` are GUI
  clients. The Mac can drive the Linux workstation's Claude CLI over SSH with
  `ssh iridium-linux '~/.local/bin/claude -p "..."'`; there is no headless
  Freebuff command to run over SSH.

  The Freebuff TUI can still be driven over SSH inside tmux, which is how two
  agents hand work to each other:

  ```sh
  # one long-lived SSH keeps the tmux server alive
  ssh iridium-linux 'cd <repo> && tmux -L vpod new-session -d -s collab \
      "freebuff --trust-agents; exec sleep 86400" && exec sleep 86400'
  ssh iridium-linux 'tmux -L vpod send-keys -t collab "<prompt>" Enter'
  ssh iridium-linux 'tmux -L vpod capture-pane -p -t collab -S -60'
  ```

  The login link is single-use and short-lived: the TUI prints it after Enter
  and must stay waiting while a browser approves it. A tmux server started by
  a short SSH call is reaped with that call's user session, so hold one SSH
  connection open for as long as the session must live; `setsid`, `nohup` and
  a detached `freebuff login` are not enough.

Run a non-interactive Claude prompt on either side with:

```sh
ssh mac '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
ssh iridium-linux '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
```

The Mac side returns `Not logged in` until the owner signs in there; the Linux
side already has its own login.

## Git

The GitHub repository is `https://github.com/ryan-specter/y2linux-vpod.git`
and `main` is the shared branch. The Linux working tree's local branch is
`master`; the local commit was `e405be1` when the Mac was cloned. **GitHub's
`main` was `cfd6761` when this work started; while this document was being
rewritten, a concurrent Freebuff published `e9ac9ab` (the analyzer, the
host-init docs and the cable-side measurements). The local branch is a
fast-forward on top with this rewritten remote-lab doc; the Mac and the local
bare carry it. The last push is pending because this shell cannot reach the
Freebuff/gh credential.** The Linux `gh` login is not readable from a
non-interactive shell (`gh auth status` hangs; `gh auth token` prints nothing),
so the command below is the one to run after signing in or exporting a token:

```sh
gh auth login
# or: export GH_TOKEN=... in the shell (never in a tracked file)
git push --force origin master:main      # only when the owner asks for a force sync
```

The two-machine working remote is the bare `/home/deck/y2linux-vpod.git` on the
Linux workstation. The Linux tree has a `lab` remote and publishes
`master:main`; the Mac's `~/y2linux-vpod` tracks the bare on branch `main`.
The Mac clone was taken at `e405be1`; the `lab` remote carries the later
commits. After the first clone, use `git pull --rebase` before editing and
`git push` after committing; the Linux tree fetches from `lab`.

The Mac has no GitHub credential in its login keychain yet (a
`git credential-osxkeychain` lookup for `github.com` returns nothing), which is
why the clone came from the Linux tree rather than GitHub. The Mac's git
identity is currently a leftover `github-actions[bot]`; set `user.name` and
`user.email` to the owner's before committing there. The clone is a read-only
mirror for this work.

### Publishing through the Mac

This is a fallback for a Linux session that cannot authenticate. It works only
when the Mac has a working GitHub credential. The Mac keeps a bare relay:

```sh
# on the Mac, once (and after a reboot)
git init --bare /tmp/vpod-relay.git

# on the Linux workstation
git remote add relay mac:/tmp/vpod-relay.git 2>/dev/null || true
git push --force relay master:main

# on the Mac
git fetch /tmp/vpod-relay.git main:relay
git push github relay:main
```

The Mac needs a `github` remote for the last command. The relay is a scratch
path and not a source of truth; the Linux checkout is, and `main` on GitHub is
what every machine reads. Until the Mac's keychain has a credential, use the
local bare and leave GitHub unchanged.

The source control rules in `AGENTS.md` apply: no blobs, no owner keys, no
reference trees.

## Player tests

The Y2 is reachable from either computer. Read `AGENTS.md` first: the device
lock is `/data/podium/LOCK`, the safe stop is only `podium-emulator`,
`runner-y2` and `aplay`, and the player's saved boot mode is the owner's.
`tools/test-all` is the host/build/live entry point; the USB and identity work
is in `docs/USB-SYNC.md`, the SCSI trace analyzer and host-setup coverage in
`docs/USB-TRACE.md`, the initialisation design in `docs/USB-FORMAT.md`, and the
USB/IP staging in `docs/USB-IP-LINK.md`. Real iPod hardware testing starts
when the Classic arrives; use the Mac for Finder/Music and the Linux
workstation for USB and SCSI traces. Capture the bridge log with:

```sh
ssh y2pod 'cat /data/podium/logs/usb-bridge.log' | tools/usb-trace.py --check
```

On macOS, read the device agent with `/usr/bin/log`, not `log`: in zsh `log` is
a builtin and swallows the predicate arguments. A source-list AppleScript over
SSH may time out at the automation-permission boundary even when Music is idle;
that does not mean the device failed to mount.
