# Remote lab: the Linux workstation, the Mac and the player

This is the working arrangement for the Linux workstation, the Mac and the Y2.
It contains no private keys or passwords: keys live in each user's `~/.ssh` and
are never committed, and each AI CLI keeps its own login.

## Endpoints

| From | To | Command | Address | User | Key |
|---|---|---|---|---|---|
| Linux | Mac | `ssh mac` | `192.168.1.217` | `ryan` | `~/.ssh/mac_ed25519` |
| Mac | Linux | `ssh iridium-linux` | `192.168.1.253` | `deck` | `~/.ssh/iridium_linux_ed25519` |
| Mac | Y2 | `ssh y2pod` | `192.168.1.248` | `root` | `~/.ssh/y2linux_ed25519` |
| Linux | Y2 (Wi-Fi) | `ssh y2wifi` | `192.168.1.248` | `root` | `~/.ssh/y2_ed25519` |
| Linux | Y2 (USB) | `ssh y2` | `10.42.0.1` | `root` | `~/.ssh/y2_ed25519` |

The Mac's existing `y2` host is its Colima configuration and is left alone.
`y2pod` is the player. The Mac and the player take DHCP leases: the addresses
above are the ones measured on 2026-12-07 and re-measured on 2026-12-11 (the
player's Wi-Fi lease moved to `192.168.1.248`), and `tools/peers` and both
`~/.ssh/config` files must be updated if a lease changes. The player's
`10.42.0.1` address is its USB network and exists only while that interface is
up; Wi-Fi SSH is independent of the USB port.

The Linux workstation runs `sshd` on port 22 and the Mac runs Remote Login.
Both directions are key-only in practice; the Mac key is in the Linux
`~/.ssh/authorized_keys` and the Linux key is in the Mac's. The Mac key is also
in the Y2's `/root/.ssh/authorized_keys`, so the Mac can run the player tests
without going through the Linux workstation. On the Mac, `~/.ssh/y2_ed25519` is
a symlink to `y2linux_ed25519`, because `tools/peers` names the player key by
its shared filename; a fresh Mac needs that symlink, the Linux key in its
`authorized_keys`, and the `~/.zshenv` PATH entries before `tools/council
doctor` reports all three machines reachable. The Y2 key is unrestricted: a
`from="192.168.1.217"` restriction was tried on 2026-12-07 and dropbear then
denied the Mac, so it was reverted.

## Every direction, and the one that does not work

Each machine authenticates itself by key; no prompt is allowed in the loop. The
matrix as measured on 2026-12-07:

| Direction | State | How |
|---|---|---|
| Linux -> Mac | works | `ssh mac`, key `~/.ssh/mac_ed25519` |
| Linux -> Y2 | works | `ssh y2wifi` (Wi-Fi) or `ssh y2` (USB), key `~/.ssh/y2_ed25519` |
| Mac -> Linux | works | `ssh iridium-linux`, key `iridium_linux_ed25519` |
| Mac -> Y2 | works | `ssh y2pod`, key `y2linux_ed25519`; the key was added to the player's `authorized_keys` on 2026-12-07 |
| Y2 -> Linux | diagnostic only, blocked | `dbclient -y -i /data/ssh/dropbear_client_ed25519 -p 22 deck@192.168.1.253`; the keyfile is missing on the player (2026-12-07), so the path stops at the key load |
| Y2 -> Mac | diagnostic only, blocked | `dbclient -y -i /data/ssh/dropbear_client_ed25519 -p 22 ryan@192.168.1.217`; the same missing keyfile |

The Linux `Host mac` alias was stale at `.173` during the first pass; it now
names `.217`, and the literal `ssh mac hostname` was re-run. The player is
**pulled from, never pushes** in the supported coordination model.
Its `/usr/bin/ssh` is a Dropbear **server** symlink, not a client; the earlier
OpenSSH keys failed with `Exited: String too long`. A restricted Dropbear
client (`/usr/bin/dbclient`) exists for manual diagnostics only, but its key
(`/data/ssh/dropbear_client_ed25519`) is missing from the player on 2026-12-07,
so that direction currently stops at the key load. The host entries are
restricted to the player's Wi-Fi lease of the day (`from="192.168.1.248"` on
2026-12-11). Do not
make council or mailbox delivery depend on it. The private half stays on the
player and is never copied into a reply or a commit. A player-originated
mailbox note is queued for the next host pull.

The pull channel is the working path for bulk copies and coordination:
`ssh y2 'tar cf - dir' | tar xf -` or `scp` from a host. `tools/mailbox`
remains the coordination path; a player-originated note is queued locally for
the next pull.

## AI CLIs

Both machines run Claude Code 2.1.337 and Freebuff CLI 0.2.38. The two account
logins are shared, so a quota message is not a broken login.

### Claude Code

- Linux: `/home/deck/.local/bin/claude`.
- Mac: `/Users/ryan/.local/bin/claude`; `~/.zshenv` puts `~/.local/bin` and
  `/opt/homebrew/bin` on the non-interactive path, so `ssh mac claude` resolves.
- The Mac's login keychain is locked in an SSH session. On 2026-12-07 the Mac's
  `~/.claude/.credentials.json` was seeded from the shared account's working
  credentials (mode 0600) so `claude -p` works without unlocking it. That file
  is a credential: never copy it into the repository or a note. If the CLI
  answers `Failed to authenticate`, run `claude /login` in the Mac's GUI session
  or unlock the keychain for that session; never put the password in a tracked
  file.
- Both machines share one Claude account and its 5-hour and weekly windows. A
  reply that is a quota message (`You've hit your weekly limit · resets ...`)
  proves the login; read the reset time instead of retrying. The Mac's file
  holds the same account token as Linux's; a refresh on one machine can
  invalidate the other's refresh token, which was not exercised. The durable
  fix is a fresh `claude /login` in the Mac's GUI session, or reseeding from
  whichever machine still authenticates.

Run a non-interactive prompt on either side with:

```sh
ssh mac '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
ssh iridium-linux '~/.local/bin/claude -p "review docs/REMOTE-LAB.md"'
# Linux without spelling the path out:
ssh iridium-linux 'bash -lc "claude -p \"review docs/REMOTE-LAB.md\""'
```

### Freebuff CLI

- Linux: `~/.local/bin/freebuff-cli`, installed under `~/.local/freebuff-cli`;
  the desktop app remains `/usr/bin/freebuff`, so the two do not shadow each
  other. `bash -lc freebuff-cli` works over SSH.
- Mac: `freebuff` from `/opt/homebrew/bin`; Node 26 and the CLI are installed,
  and `~/.zshenv` puts the directory on the non-interactive path. `ssh mac
  freebuff -v` prints `0.2.38`.
- The CLI is interactive: it has no one-shot prompt flag. Start it in a TTY:

  ```sh
  ssh -t mac 'cd ~/y2linux-vpod && freebuff'
  ssh -t iridium-linux 'cd ~/iridium && ~/.local/bin/freebuff-cli'
  ```

  Its TUI takes prompts normally over SSH. The Mac was verified this way on
  2026-12-07: it drew the welcome screen and the Starter plan, with no login
  prompt.
- The Mac's CLI stores its token in `~/.config/manicode/credentials.json`
  (mode 0600) with `tokenStore: "keychain"`; because that keychain is locked
  over SSH, the working account token was added to the same file on 2026-12-07.
  It is a credential: never commit or paste it. If the CLI asks to log in, seed
  the file from a signed-in machine or unlock the keychain. If the keychain is
  unlocked, the CLI may migrate the file token into it and remove the fallback;
  a later locked session would then need the keychain unlocked again.
- **Owner decision, 2026-12-07:** interactive Freebuff sessions over SSH and
  agent-driven cross-machine prompts are allowed, alongside Claude. The
  unattended council scheduler still does not call Freebuff; its timer-driven
  path remains Claude-only. The earlier 2026-12-05 boundary was aimed at
  scripted automation, not at a person or an agent working through SSH.

## Git

The public GitHub repository is `https://github.com/ryan-specter/y2linux-vpod.git`.
It is not the collaboration path for this lab: the Linux `origin` still points
at it and a push needs a credential, so GitHub lags the shared bare. The Mac
has a `gh` remote for GitHub, and the Linux tree keeps `origin` for the public
repository. Commit and push to the bare below; publish to GitHub only when the
owner asks for it.

The two-machine working remote is the bare `/home/deck/y2linux-vpod.git` on the
Linux workstation. It is reachable from both machines over SSH: the Mac's
`origin` is `iridium-linux:y2linux-vpod.git`, and the Linux tree's `lab` remote
is the same bare. `git fetch` and `git push` over those remotes are the
collaboration path; a note or chat message does not replace a commit.

Measured on 2026-12-07:

| Ref | Commit | What it is |
|---|---|---|
| `main` | `aa2b572` | the Mac's line; 4 commits not in `master` |
| `master` | `ed4b439` | the Linux line; 57 commits not in `main` |
| `memory-extension-allocator` | `0ff1f18` | the Mac's feature branch |

The measured divergence is `git rev-list --left-right --count
origin/main...origin/master` = **4/57** on the Mac. The two lines carry commits
with the same subjects at different hashes
(`Build a static ARMv7 fsck.hfsplus for the player`, `Keep Freebuff out of
every automated workflow`), so they are not fast-forwardable into each other.
Do not force-push either line or merge them blindly: put new work on its own
branch, push it to the bare, and fetch it on the other machine. The Linux
`master` tracks `lab/master`; the Mac's `main` tracks `origin/main`; the Mac's
feature branch is pushed as `origin/memory-extension-allocator`.

Both working trees are dirty with in-progress work: 270 paths on Linux and 385
on the Mac were measured just before the setup commit on 2026-12-07, and the
count moves as work lands. Commit only the files you changed; do not sweep
another agent's work into a commit (`tools/usb-matrix` is the current example:
its working tree carries an unrelated `--vudc` implementation).

The Linux `origin` remains the public GitHub repository; it lags the bare, and a
push needs a credential. The Mac's only remote is `origin`; its `gh/main` ref is
a stale remote-tracking ref with no remote and is not used. The old
`mac:/tmp/vpod-relay.git` remote is legacy and is not used; the Linux bare is
the working mirror.

The source control rules in `AGENTS.md` apply: no blobs, no owner keys, no
reference trees.

## Player tests

The Y2 is reachable from either computer: `ssh y2wifi` or `ssh y2pod` at
`192.168.1.248` (the lease measured on 2026-12-11), or `ssh y2` at `10.42.0.1` when its
USB network is up. Read `AGENTS.md` first: the device lock is
`/data/podium/LOCK`, the safe stop is only `podium-emulator`, `runner-y2` and
`aplay`, and the player's saved boot mode is the owner's.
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
Y2_MAC_USER=ryan Y2_MAC_KEY=~/.ssh/mac_ed25519 \
    tools/test-all --only test-mailbox --device required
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
- **Password login is a switch, and it is on since 2026-12-11.**
  `/data/ssh/password-auth` exists, so both listeners (USB and Wi-Fi) accept the
  password as well as the key; `podium-flags status` prints `password_auth=yes`.
  Remove that file to return to key-only login.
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
