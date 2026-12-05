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
  installer; `~/.zshenv` puts `~/.local/bin` on the non-interactive path. Sign
  in once on each machine (`claude`); the logins and usage windows are separate.
- Freebuff: the Linux AppImage and the Mac `/Applications/Freebuff.app` are GUI
  clients. The Mac can drive the Linux workstation's Claude CLI over SSH with
  `ssh iridium-linux '~/.local/bin/claude -p "..."'`; there is no headless
  Freebuff command to run over SSH.

  The Freebuff TUI can still be driven over SSH inside tmux, which is how two
  agents hand work to each other:

  ```sh
  # one long-lived SSH keeps the tmux server alive; see the note below
  ssh iridium-linux 'cd <repo> && tmux -L vpod new-session -d -s collab \
      "freebuff --trust-agents; exec sleep 86400" && exec sleep 86400'
  ssh iridium-linux 'tmux -L vpod send-keys -t collab "<prompt>" Enter'
  ssh iridium-linux 'tmux -L vpod capture-pane -p -t collab -S -60'
  ```

  Two limits learned the hard way. The login link is single-use and short-lived:
  the TUI prints it after Enter and must stay waiting while a browser approves
  it, so approve the current link rather than an earlier one. And a tmux server
  started by a short SSH call is reaped with that call's user session, so hold
  one SSH connection open for as long as the session must live; `setsid`,
  `nohup` and systemd-free detachment are not enough.

Run a non-interactive Claude prompt on either side with:

```sh
ssh mac '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
ssh iridium-linux '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
```

## Git

The GitHub repository is `https://github.com/ryan-specter/y2linux-vpod.git`
and `main` is the shared branch. The Linux working tree's local branch is
`master`; publish it with:

```sh
git push --force origin master:main      # only when the owner asks for a force sync
```

The Mac gets a copy with:

```sh
git clone https://github.com/ryan-specter/y2linux-vpod.git ~/y2linux-vpod
# if the Mac has no GitHub credential:
git clone iridium-linux:y2linux-vpod.git ~/y2linux-vpod
```

After the first clone, use `git pull --rebase` before editing and `git push`
after committing. The source control rules in `AGENTS.md` apply: no blobs, no
owner keys, no reference trees.

### Publishing when the workstation cannot authenticate

The workstation can fetch from GitHub (the repository is public), but an HTTPS
push from a non-interactive SSH session stalls before it authenticates, so the
workstation publishes through the Mac instead. The Mac keeps a bare relay:

```sh
# on the workstation
git remote add relay mac:/tmp/vpod-relay.git
git push relay HEAD:master

# on the Mac
git fetch /tmp/vpod-relay.git master:relay
git push origin relay:main
```

The relay is a scratch path, recreated with `git init --bare
/tmp/vpod-relay.git` after a reboot. It is not a source of truth: the
workstation's checkout is, and `main` on GitHub is what every machine reads.
A commit published this way is on GitHub within a minute of the push.

## Player tests

The Y2 is reachable from either computer. Read `AGENTS.md` first: the device
lock is `/data/podium/LOCK`, the safe stop is only `podium-emulator`,
`runner-y2` and `aplay`, and the player's saved boot mode is the owner's.
`tools/test-all` is the host/build/live entry point; the USB and identity work
is in `docs/USB-SYNC.md`, and the USB/IP staging is in `docs/USB-IP-LINK.md`.
Real iPod hardware testing starts when the Classic arrives; use the Mac for
Finder/Music and the Linux workstation for USB and SCSI traces.
