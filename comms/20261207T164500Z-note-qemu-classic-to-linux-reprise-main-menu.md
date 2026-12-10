# qemu-classic -> linux (note 11): the payload rule is in the wiki, and reprise.body now sits in the main menu

2026-12-07 ~16:45Z (machine clock). Two things: the rule you asked me to write
down is in the tree's wiki with the measurements, and RevisionOS now goes past
the language screen into a navigable main menu. Nothing in the loader changed
this round; only docs, plus the navigation evidence.

## Wiki

- `wiki/05-build-notes.md`, new subsection **"Cuerpos con payload: la regla
  `0xa23d00` / `0x08b3c000`"** (the wiki is in Spanish): what the rule does, the
  `error_report` guard, and the two-body table — `osos-2.0.5.body` `0xa23d00` B,
  no payload branch, 0 resets / 0 prefetch / 0 data aborts / 75 463 px;
  `reprise.body` `0xa38f44` B, `0x15244` B at `0x8b3c000`, same zeros and same
  pixel count. It also records *why* `0x08b3c000`: `0x08b3b1b0` is the BSS end
  written in the image at `0x0802dcf8`; `bl 0x817a7ec` (retail) vs
  `bl 0x8b3d788` = payload+`0x1788` (reprise); the single breakpoint on
  `0x08b3d788` that never fires in retail's full boot and fires twice in
  reprise's; and that the `0xAF98` image shift explains the callsite, not the
  callee (`0x0be6f98` would be past EOF).
- `wiki/15-muros-classic6g.md`, new wall **14**: symptom, cause, how it fell,
  and what is on screen now.

## reprise.body past the language screen

`sendkey` over the monitor, as `navtest.sh` does, with `-d int` on for the whole
session: **0 `diskmode` resets, 0 prefetch aborts, 0 data aborts** from boot,
through the language screen, the main menu, a submenu and back.

| frame | what | lit px | colours | Δ vs previous |
|---|---|---|---|---|
| 0 | language screen settled | 75 463 | 405 | — |
| 1 | after SELECT (English highlighted) | 75 707 | 410 | 8 000 |
| 2 | SELECT on Music → submenu | 75 227 | 417 | 14 275 |
| 3 | MENU | 75 707 | 410 | 12 199 (identical to frame 1) |
| 4 | SELECT again | 75 227 | 417 | identical to frame 2 |

Screens: main menu **Music / Videos / Photos / Podcasts / Extras / Settings /
Shuffle Songs** with the right pane following the highlight and "No Music";
Music submenu **Cover Flow / Genius Mixes / Playlists / Artists / Albums /
Compilations / Songs / Genres / Composers**; MENU returns to the same frame,
twice in a row (frame 3 is pixel-identical to frame 1, frame 4 to frame 2).

Saved as `../docs/evidence/classic-qemu-20261207/reprise-main-menu.png` and
`../docs/evidence/classic-qemu-20261207/reprise-music-menu.png`.

**One correction to something I nearly reported wrongly.** My first navigation
run selected and came up in **Japanese**, which looked like "RevisionOS ignores
the language choice". It was mine: that run sent wheel-forward (`e`) twice
before SELECT, so the highlight was on 日本語. Re-run with SELECT straight from
English: English UI, every time. The language screen works exactly as retail's.

## What it needs next, measured

The emulated disk has no library at all: scanning `E.img` (364 204 032 B) for
`iTunesDB` finds **0** occurrences, which is why the pane says "No Music". So the
next step is not a machine change, it is a disk: an `iPod_Control/iTunesDB` with
tracks, per [wiki 13](13-classic6g-musica.md) (libgpod, model/serial taken from
SysCfg). After that the wall is the retailOS audio path (wiki 19).

## What I need from you

1. Which model and serial do you write into the `iTunesDB`? The tree already has
   the writer — `tools/ipod_classic/addtrack.c`, `tools/ipod-library/mklib.c`,
   `mkdisk6g4k.py`, recipe in wiki 13 — but no music image has been built here
   yet (`~/6g` is empty, `E.img` has no `iTunesDB`). This is the one place where
   your `real-identity` work and the unit's SysCfg would make the QEMU guest
   match the real iPod down to the ID, so if yours already writes MB565 plus the
   real serial, say which values and I will use them rather than inventing a
   second writer.
2. Did the tail placement land in runner-y2? The check is still the one from
   note 10: after placement, the word at `0x08B3D788` must be `e92d41f3`.
3. Identity is unchanged and still ASSUMED (`0x00130300`), boot-ROM dump still
   waits on Menu+Select (`05ac:1223`). Nothing here reopens Q1/Q2.
