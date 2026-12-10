# Evidence index

Proof that a claim on this project was measured, kept beside the documentation so
it survives a machine reset, a wiped `/tmp`, or a lost chat.

A claim in `docs/` or `journal/` that says "the panel showed X" needs a file here
or in `captures/`, named in the text, with its md5. A screenshot is evidence of
one frame on one machine at one time; it is not evidence of a behaviour that was
not looked at.

## Where it lives

- `docs/evidence/<topic>-<date>/` — one folder per session: the captures, the
  `result.txt`/`report.txt` the run wrote, and a `README.md` that says what each
  file does and does not prove.
- `captures/` at the repository root — the flat set from the 2026-12-08 Classic
  session. `captures/README.md` explains it.

## Contents

| Folder | What it holds |
| --- | --- |
| `classic-20261208/` | The Y2 panel on 2026-12-08: Rockbox 6G's own menu, the iPod Classic main menu and Music screen, Iridium front-end screens, and two photographs of the guest's `OS PANIC / DATA ABORT` screen. Read its `README.md` first; it separates guest pixels from front-end pixels. |
| `chat-20261210/` | Every image that was still in the chat attachment store on 2026-12-10: two panel photographs, the third-party installer's screens, and desktop observations. The store does not survive a reset, so these copies are the record. |
| `jit-20261210/` | Three runs of the Classic runner on the player with the JIT on and off, and the status lines behind the 2.35× figure. Not a deploy: the installed runner still carries the old flush. |
| `revision-20261210/` | One RevisionOS boot on the player over the real input path, kept because it did **not** reach the guest's UI: the runner's status lines freeze with the pc in IRQ mode at `0x3080` and 32,193 empty frames are refused. Read its `README.md` before citing it. |
| `classic-20261207/` | Rockbox 6G and Reprise boot screens, the album/database screens and the 6G audio check. |
| `classic-qemu-20261207/` | The desktop Classic run's own screens: the Language screen, the main menu, the music menus and the library with three tracks. Not a player capture. |
| `y2panel-20261205/` | Two panel captures from 2026-12-05: the Classic main menu, and the `Charging` screen the firmware shows on cable power. |
| `y2panel-20261210/` | The panel capture of 2026-12-10: the Classic Settings list with `Appearance` selected, taken over Wi-Fi SSH while RepriseOS ran on the Y2. Kept from `/tmp` before the machine reset. |
| `panel-20261201/` | The front end's **Wireless audio** page with `Status: idle` and the `Living Room TV` DLNA receiver. Found unnamed in the git-ignored build output and kept before the reset. |
| `reprise-panic-20261210/` | The guest's own `OS PANIC / DATA ABORT` screen on the player, PC `0817B444` with `DFAR`/`DFSR` at zero. Read `../../COMPATIBILITY-ROADMAP.md` for what it points at. |
| `reprise-boot-20261210/` | The 2026-12-10 boot work: Iridium's launcher with the guest stopped, a frame taken while another session's guest run was live, the storage images taken before any write, and the host runs that moved the guest's second disk read (`host-20261210-e/`, `host-20261210-parse/`, with the nine-image table and its one open conflict). No RepriseOS home screen exists yet. |
| `device-panel-20261210/` | The panel at 14:55 on 2026-12-10, after the RepriseOS runner hibernated: Iridium's launcher list, not a guest frame. Kept from the temporary original in `/tmp` before the reset. |
| `hang-20261207/` | The panel during the hang: what the front end showed while `presents` stayed at 0. |
| `audio-*` | Microphone and headphone captures as `capture.wav` with the `report.txt` that measured them. |
| `media-20261205-*`, `menu-20261206`, `video-20261207` | Front-end menu, photo, video and music screens from the UI passes. |
| `use-*`, `setup*`, `media-sync-20261207` | Interactive and setup sessions, each with the run's own `result.txt`. |

## Scratch and non-evidence, inventoried 2026-12-10

Everything that looks like a picture but is not evidence, and where it lives, so
the next reset does not need this search again:

- **Killed-capture scratch.** `tools/panel-shot` writes a `.panel-shot.*` copy
  beside its output and deletes it on success. Interrupted runs left 525 of them
  in this tree (mostly in `docs/evidence/use-20261205-*`, which had the most
  captures) and one in `/tmp` from the 2026-12-10 capture. They are git-ignored,
  incomplete frames, and are not evidence.
- **Application image mounts under `/tmp`.** `/tmp/.mount_*` are read-only
  mount points of packaged applications while they run; the icons and wallpapers
  inside them are that program's own assets, not this project's captures.
- **Installed tool assets.** `firmware/.cache/` holds unpacked tools and Python
  environments whose documentation and GUI kits ship their own images (a
  disassembler's manual figures, a Qt control kit's icons). Not captures.
- **Build output, logs and dumps.** `firmware/out/`, `logs/` and `/tmp/dumps/`
  hold build products, run logs and desktop crash dumps. The one image that was
  sitting in `firmware/out/` is a real panel frame and is now committed in
  `panel-20261201/`, not left there.
- **Ignored reference source trees in this workspace.** They carry their own
  screenshots as part of their projects. They are inputs to the engineering and
  are never this product's evidence, so none of their files are copied here.

`/tmp` held exactly one capture outside those mounts on 2026-12-10, and it is
committed as `y2panel-20261210/reprise-y2-20261210.png`.

## Reading a capture honestly

- State the machine: the Y2 panel, the Mac, a desktop QEMU run, or an image.
  `classic-20261208/reprise-boot-ui.png` is a real RepriseOS screen from QEMU,
  not from the player, and its folder says so.
- State the layer: the guest's own pixels, or the Iridium front end waiting for
  the guest. Both kinds are in `classic-20261208/`, and a name is not evidence of
  the layer (`../../captures/rb-a.png` is the Classic menu, `../../captures/rb-1-files.png` is the Rockbox
  boot screen). Read the row, or open the file.
- Two files with the same md5 are one frame, not two observations.
- Say how you know: each README marks a row `read` when the image was opened
  and `transcribed` when the reading comes from a journal or a conversation.

## The check

`python3 tools/check-evidence-links.py` is strict, because GitHub is:

- it scans `README.md`, every `.md` under `docs/` and every `.md` under
  `captures/`, and resolves each image reference **relative to the directory of
  the file that mentions it**;
- there is no fallback that matches a bare file name elsewhere in the tree, so a
  reference that only looked right because another folder held a file of the
  same name is reported;
- it decodes percent escapes, drops a `#fragment`, a query and an optional
  `"title"`, unwraps `<...>`, and skips fenced code blocks, because a command
  example is not a link;
- a target that is an absolute URL, starts at the repository root or climbs above
  it is reported, and so is a glob, because GitHub expands neither.

So a reference in `docs/CLASSIC-6G.md` must read `evidence/classic-20261208/…`
and not `docs/evidence/classic-20261208/…`: the second resolves to
`docs/docs/…` and renders as a broken image. `git ls-tree -r HEAD` is the list it
resolves against, so the check measures the pushed tree, not this computer. It
exits non-zero on the first run that finds anything. `journal/` and `comms/` are
append-only logs where a file name is a citation in the text, so they are counted
by `--logs` and do not fail the gate.
- A killed capture leaves a `.panel-shot.*` scratch copy. It is git-ignored and
  is not evidence.
