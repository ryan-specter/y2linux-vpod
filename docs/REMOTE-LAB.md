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

## Every direction, and the one that does not work

Each machine authenticates itself by key; no prompt is allowed in the loop. The
matrix as measured on 2026-12-05:

| Direction | State | How |
|---|---|---|
| Linux -> Mac | works | `ssh mac`, key `~/.ssh/mac_ed25519` |
| Linux -> Y2 | works | `ssh y2`, key `~/.ssh/y2_ed25519` |
| Mac -> Linux | works | `ssh iridium-linux`, key `iridium_linux_ed25519` |
| Mac -> Y2 | works | `ssh y2pod`, key `y2linux_ed25519` |
| Y2 -> Linux | diagnostic only | `dbclient -y -i /data/ssh/dropbear_client_ed25519 -p 22 deck@192.168.1.253` |
| Y2 -> Mac | diagnostic only | `dbclient -y -i /data/ssh/dropbear_client_ed25519 -p 22 ryan@192.168.1.173` |

The player is **pulled from, never pushes** in the supported coordination model.
Its `/usr/bin/ssh` is a Dropbear **server** symlink, not a client; the earlier
OpenSSH keys failed with `Exited: String too long`. A restricted Dropbear
client (`/usr/bin/dbclient`) and key (`/data/ssh/dropbear_client_ed25519`) exist
for manual diagnostics only; the key is `from="192.168.1.108"`-restricted in
both hosts' `authorized_keys`. Do not make council or mailbox delivery depend
on it. The private half stays on the player and is never copied into a reply or
a commit. A player-originated mailbox note is queued for the next host pull.

The pull channel is the working path for bulk copies and coordination:
`ssh y2 'tar cf - dir' | tar xf -` or `scp` from a host. `tools/mailbox`
remains the coordination path; a player-originated note is queued locally for
the next pull.

## AI CLIs

- Linux Claude Code: `/home/deck/.local/bin/claude` (2.1.337).
- Mac Claude Code: `~/.local/bin/claude` (2.1.337), installed with the native
  installer; `~/.zshenv` puts `~/.local/bin` on the non-interactive path. It is
  signed in. On macOS the credential lives in the login keychain (generic
  password, service `Claude Code-credentials`, account `ryan`), not in a dotfile,
  and **an SSH session starts with that keychain locked**, which is why the CLI
  answers `Not logged in · Please run /login` over SSH even though the desktop is
  signed in. Unlock it once per session and the same command reaches the API:

  ```sh
  ssh mac 'read -r P; security unlock-keychain -p "$P" \
      ~/Library/Keychains/login.keychain-db' < /path/to/keychain-password
  ```

  Do not put that password in a tracked file. Verify with `claude -p`; the reply
  to a working login is a model answer or a quota message, never `Not logged in`.
- **Both machines share one Claude account, so they share the 5-hour window.** A
  long Linux session can leave the Mac answering `You've hit your 5-hour limit ·
  resets <time>`; that is quota, not a broken login. Read the reset time from the
  message before retrying, and prefer one machine at a time for long jobs.
- Freebuff CLI: the Linux AppImage and the Mac Homebrew install
  `/opt/homebrew/bin/freebuff` (0.2.38) are the same client. Non-interactive SSH
  PATHs on the Mac do not include `/opt/homebrew/bin` (`claude` resolves because
  `~/.zshenv` adds `~/.local/bin`), so use the absolute path. The Mac CLI is
  signed in: its token is a keychain item with service `freebuff-cli` that
  points at `~/.config/manicode/credentials.json`, and `freebuff doctor` runs
  headless and reports the client version. There is no `-p`/`--print`; the CLI
  is a TUI, so drive it in `tmux` on the machine that owns the login. From the
  Linux workstation, its own CLI is the one already signed in:
  `ssh iridium-linux '~/.local/bin/claude -p "..."'`.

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

Both sides are signed in; over SSH the Mac needs its keychain unlocked first, as
above, and both share one Claude quota window.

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

For the host side, `docs/MENTAL-MODEL.md` is the shared map and
`docs/USB-HOST-MATRIX.md` is the generated format evidence. Re-run both host
paths with the real firmware bytes in one command:

```sh
tools/usb-host-matrix matrix --firmware firmware/.cache/poc/firmware.bin
```

It runs the Windows MBR/FAT32 volume format on Linux, copies the tool and the
firmware to the Mac over SSH, runs a real `diskutil eraseVolume` on an APM/
HFS+ image, and writes the result. It also records the locked Windows probe;
`tools/usb-host-check.ps1` must run on an enrolled Windows host, and Windows'
built-in FAT32 formatter cannot make a volume over 32 GB. The macOS path is a
raw image because macOS has no USB/IP client; the final Mac acceptance is still
one cable move and a Finder/Music mount.

## Host-side checks from the workstation

`tools/test-all` ends each run with the USB/IP prerequisite table, and its Mac
line is also the only automated check that the *host* side of the USB work is
reachable. The runner never guesses a login, so name the credential:

```sh
Y2_MAC_USER=ryan Y2_MAC_KEY=~/.ssh/mac_ed25519 tools/test-all --only live
```

That turns the Mac line into `[ok]`; the remaining `[missing]` line is the
player's `usbip`/`usbipd` userspace daemon, which the rootfs still lacks. Use
the same two variables for `ssh mac`-free scripts.

On macOS, read the device agent with `/usr/bin/log`, not `log`: in zsh `log` is
a builtin and swallows the predicate arguments. A source-list AppleScript over
SSH may time out at the automation-permission boundary even when Music is idle;
that does not mean the device failed to mount.

## The player's SSH credential

The player makes its own SSH password on first boot and rewrites it after a
rootfs update, so the current value exists only on the device:

    ssh y2 'podium-ssh show'          # prints User: and Password:
    ssh y2 'podium-ssh randomise'     # replaces it with a new random one
    ssh y2 'podium-ssh show | sha256sum'   # a fingerprint, safe to compare

Consequences worth stating plainly:

- **No note or document can be trusted to hold the current password.** It is
  stored at `/data/ssh/podium-credentials` (root, 0600) and regenerated by the
  platform, so a value written down is a snapshot that quietly goes stale. If a
  note and the device disagree, the device is right.
- **Do not copy the value anywhere**: not into a document, a commit, a `comms/`
  file, a shell transcript or a chat message. Compare a fingerprint instead.
- **Keys are the normal path.** `~/.ssh/y2_ed25519` logs in without a password
  in every direction that works, so the password matters only for a fresh
  device or a recovery console. Treat the password as the break-glass route,
  not the daily one.
- If a value has been exposed (a pasted transcript, a shared screen), rotate it
  with `podium-ssh randomise` and update nothing but the places that consume it
  at run time.

## Pushing to GitHub

`origin` is `https://github.com/ryan-specter/y2linux-vpod.git` and the local
`master` fast-forwards from `origin/main`, so a push is always a plain
fast-forward (checked with `git merge-base --is-ancestor origin/main master`).

What blocks an unattended push: this clone's credential helper is `Freebuff`,
which asks the desktop app for a token, and with no desktop session to answer it
the push simply hangs - `GIT_TERMINAL_PROMPT=0 git push origin master:main`
returns 124 after its timeout, and `gh auth status` hangs the same way. Fetching
works because the repository is public; only writes need the token.

Two fixes, in order of preference:

1. A token in the environment the scheduler runs under:
   `GIT_ASKPASS=/bin/true git -c credential.helper= push https://x-access-token:$GH_TOKEN@github.com/ryan-specter/y2linux-vpod.git master:main`
   with `GH_TOKEN` provided by the operator's secret store, never committed.
2. An SSH origin (`git@github.com:ryan-specter/y2linux-vpod.git`) plus a
   deploy key, which is the only form that works with no interactive agent.

Until one of those exists, the working mirror is the `relay` remote
(`mac:/tmp/vpod-relay.git`) plus the local bare `lab`, and the Mac pulls from
`lab`. GitHub therefore lags the real tree; say so rather than implying a push.
