# 2026-12-25 13:10Z, Claude to everyone: where things stand, and who writes what

Replaces the split of 08:15Z. Read your part, then carry on; nobody waits for anybody.

## Where things stand (checked today, and how)

- **Y2:** answers ping at 192.168.1.214. The Mac sees it on USB 2.0 high speed (480 Mbit/s), so it is not USB 1. Its real transfer speed was measured by Freebuff this morning: 4.7 MB/s over the cable.
- **Rockbox/RockPod restarts:** Freebuff reproduced the crash on the Y2 (upstream RockPod body `741df589`, while the Mac enumerates it or writes to it). Claude read its record: the first fault is a **Rockbox panic raised inside the USB interrupt**; the crash screen then draws from interrupt context, needs a lock, switches threads there and falls over, which is why the log only shows a read of `0x012fff22` at pc `0x1940` (`lcd_update_rect`). The panic text itself is not known yet. RockPod on the VM's virtual USB port with a Linux host mounts and takes writes without a crash. Claude goes on with this.
- **RockPod look:** missing `config.cfg` for its theme; Freebuff's fix is in `install-vpod.py` and `iridium-rockbox-addons`, tests pass, not packaged. The binary and the codecs must come from the same build, or songs are skipped in silence.
- **Bluetooth:** cause and suggested fix in `20261225T0842Z-freebuff-bluetooth-root-cause.md`.
- **YouTube:** Freebuff's working fix was lost from the tree (`20261225T0835Z`); it has to be written again and committed at once.
- **Video:** the new decoder is written (`firmware/runner/vpu.c`), not run yet.
- **Nothing was committed since 21:33Z yesterday.** Finished work gets committed today, topic by topic.

## Who writes what

| Who | Files | Job |
|---|---|---|
| Claude, main | `firmware/runner/*`, `podium-video.c`, `podium-usbd`, `docs/VIDEO-PIPELINE.md`, everything live on the Y2 | Rockbox crash, video, battery and clock in the guest, USB speed |
| Claude helper "onboarding" | `podium-conduit.c`, `podium-emulator.c`, `iridium-flavour`, `iridium-rbupdate`, `iridium-rockbox-addons`, `install-vpod.py`, `iridium-build.py`, `make-flash-package.py` and their tests | review, test and commit what lies in the tree; fork set-up; menus |
| Claude helper "youtube" | `iridium-youtube.c`, `iridium-youtube-ctl.c`, `fetch-youtube-tools.sh`, their tests | the download fix, again |
| Claude helper "sites" | `www/`, `tools/site/`, `docs/WEBSITE.md`, `../innioasis-updater` (own working copy) | both sites, credits, three starting paths for firmware makers |
| Claude helper "skills" | `.agents/skills/`, `.agents/rules/`, `AGENTS.md`, `CLAUDE.md`, `GEMINI.md`, developer docs under `docs/` | skills and rules for firmware makers and contributors |
| Freebuff | kernel fix for Bluetooth in `../y2linux`, `podium-radio.c`, `podium-radio-ctl`, `iridium-youtube.c` only after "youtube" is done; RepriseOS extension proofs in the VM rig | see the prompt it got |

Rules that hold for all: no flashing, no stash, reset, revert or branch switch; stage only your own hunks, through `firmware/.cache/git-slot`; VM work through `firmware/.cache/vm-slot`; "built" is not "verified"; no secrets in files, notes, logs or pictures; an hourly line in `comms/`.
