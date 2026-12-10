# Panel evidence, 2026-12-08

Screenshots of the Y2 panel and of the Classic firmware taken or received during
the 2026-12-08 session, kept here so they survive a machine reset. Every file is
a PNG captured from the player's `/dev/fb0` with `tools/panel-shot` unless the
row says otherwise. The md5 is of the file as committed.

`/tmp` is scratch. The reset of 2026-12-10 removed the copies that were under
`/tmp`; these files are the ones that survived, plus the two photographs the
owner sent in the conversation that were copied in before the reset.

## The guest's own pixels

| File | md5 | What it shows |
| --- | --- | --- |
| `rb6g-live-1.png` | `c29fd70e241cd73d450d7415320d5ce1` | Rockbox 6G's own main menu on the panel: Rockbox title, Files, Database, Now Playing, Settings, Recording, Playlists, Plugins, System, Shortcuts, theme and clock. |
| `reprise-boot-ui.png` | `dc689e8cb7b5fe481c38cbb343d8d78d` | RepriseOS's own Language screen (English, 日本語, Čeština …) with the Welcome panel. **Not a Y2 capture:** this is the QEMU Classic bring-up with the payload placed at `0x08b3c000` (75 463 pixels lit, 405 colours). |

`rb6g-live-1.png` is the strongest positive in this folder: the guest painted a
complete UI on the vPod panel with the runner as the only machine, so a guest
frame does reach the panel on this device.

`reprise-boot-ui.png` proves the payload can paint on a machine that completes
its boot. It says nothing about the Y2.

## The front end's own screens (not guest pixels)

| File | md5 | What it shows |
| --- | --- | --- |
| `reprise-live-1.png` | `6e1c56be7f5ff9f4d8cc79e67918cbdf` | Iridium's menu: `iPod` (Classic 2.0.5), `Rockbox 6G` (Classic 4.0), Wi-Fi & Bluetooth, vPod Drive, Apps & Software, Settings, Help. |
| `reprise-live-2.png` | `c21086a77ea99811f9d871da658a0fba` | Iridium's `Starting RepriseOS / OS 2.0.5 / Loading system…` splash, early progress, footer `Hold Menu to return to Iridium`. |
| `reprise-live-3.png` | `e209bb29cc6db110f27fea432d974c58` | The same splash later in its progress. |
| `rb6g-live-2.png` | `415a479ca81fe4d83663cc08404755e6` | Iridium's `iPod / Starting…` splash. |
| `reprise-main-menu.png`, `reprise-settings.png` | `9a9c4a3a53b7049dd75ada21c7b775c6` | One front-end frame, byte-identical in both files. An earlier pass filed this as the guest's main menu; the 2026-12-08 journal entry that measured `presents 0` corrects that reading — it is the front end. |
| `reprise-music.png` | `4aa426746f34b21d0ae40f94b3e13587` | A front-end music screen, same caveat. |

Read these as "what the front end shows while it waits", never as proof that
RepriseOS painted. The distinction is the whole open question on this machine.

## The guest's panic screen, from the conversation

Two photographs of the Y2 panel showing RepriseOS's own panic screen. The owner
sent them in the conversation on 2026-12-08; they are copied here from the chat
attachment store.

| File | md5 | Size |
| --- | --- | --- |
| `panic-1.jpg` | `cfcad40b95f49135f8e56066ed62c75f` | 1440x1600 |
| `panic-2.jpg` | `fe065b099d450c8ac39d521797ca0453` | 1600x1272 |

Both show the same screen:

```
OS PANIC                                  CENTER TO RESTART
DATA ABORT
PC    0817B444
EXLR  0817B44C
DFAR  00000000
DFSR  00000000
CPSR 60000013                         SPSR 20000013
HEAP FREE 10685608 OF 54292448
R0 00000000   R7  00000001
R1 00000000   R8  0DAD0DFA
R2 00000000   R9  087F4310
R3 00000000   R10 0BEBE1C0
R4 0873D290   R11 0DAD0E21
R5 0BE5B818   R12 0BE5B818
R6 00000080
```

What this proves:

1. RepriseOS ran far enough to draw **its own** panic UI on the vPod panel, plus
   a heap that reports 10 685 608 bytes free of 54 292 448. That is guest pixels
   from the shipped payload on this device, which is more than the `presents 0`
   runs recorded elsewhere in the journal.
2. It died of a **data abort** it did not expect, at `PC 0817B444`.
3. `DFAR` and `DFSR` are both `00000000`. Real ARM hardware always writes the
   faulting address and the fault status on a data abort, so the model was
   raising the abort without filling those two registers. The reported address
   in this photograph therefore cannot be used to name the faulting access.

What it does not prove: which access faulted. `0x0817B444` disassembles to
`mov r0, sp` and `0x0817B44C` to `ldr r0,[r4]`, so the printed PC is not itself
the faulting load. Naming the access needs `DFSR`/`DFAR` set faithfully by the
model, which is the next step recorded in `journal/2026-12-08.md`.

## Scratch files

`.panel-shot.*` files are the temporary copies `tools/panel-shot` leaves when a
capture is killed. They are git-ignored and are not evidence.
