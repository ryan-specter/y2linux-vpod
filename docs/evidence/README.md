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
| `classic-20261207/` | Rockbox 6G and Reprise boot screens, the album/database screens and the 6G audio check. |
| `hang-20261207/` | The panel during the hang: what the front end showed while `presents` stayed at 0. |
| `audio-*` | Microphone and headphone captures as `capture.wav` with the `report.txt` that measured them. |
| `media-20261205-*`, `menu-20261206`, `video-20261207` | Front-end menu, photo, video and music screens from the UI passes. |
| `use-*`, `setup*`, `media-sync-20261207` | Interactive and setup sessions, each with the run's own `result.txt`. |

## Reading a capture honestly

- State the machine: the Y2 panel, the Mac, a desktop QEMU run, or an image.
  `classic-20261208/reprise-boot-ui.png` is a real RepriseOS screen from QEMU,
  not from the player, and its folder says so.
- State the layer: the guest's own pixels, or the Iridium front end waiting for
  the guest. Both kinds are in `classic-20261208/`, and a name is not evidence of
  the layer (`rb-a.png` is the Classic menu, `rb-1-files.png` is the Rockbox
  boot screen). Read the row, or open the file.
- Two files with the same md5 are one frame, not two observations.
- Say how you know: each README marks a row `read` when the image was opened
  and `transcribed` when the reading comes from a journal or a conversation.

## The check

`python3 tools/check-evidence-links.py` resolves every image name in these
READMEs and in `docs/*.md` against `git ls-tree -r HEAD`, by repository path, by
path relative to the README, or by file name, and lists the tracked images that
no README names. It exits non-zero when a reference does not resolve, so a
renamed or uncommitted capture fails the check instead of becoming a dead link.
- A killed capture leaves a `.panel-shot.*` scratch copy. It is git-ignored and
  is not evidence.
