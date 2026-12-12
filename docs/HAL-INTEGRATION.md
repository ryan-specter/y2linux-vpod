# HAL integration: the seam ladder and the presentation contract

Status: 2026-12-12. This is the decision record for how a feature enters the
HAL, which layer may own it, and how presentation stays the firmware's. It
covers both machines: PP502x + BCM2722 (iPod Video 5G/5.5G) in `machine.c` and
`dev_*.c`, and S5L8702 (iPod Classic 6G/7G) in `s5l8702.c`.

It does not replace the older pages. `COMPATIBILITY-LAYER.md` states the goal
and the five surfaces; `RUNTIME-HAL.md` holds the measurements; this page
decides the order in which a new feature is attempted.

## 1. Two invariants

1. **The guest owns behaviour and presentation.** The firmware decides what is
   on the panel, what plays and when. The host supplies hardware and time.
2. **A feature works with no guest change.** If it only works with a patch,
   the patch is an accelerator, not the feature.

From these:

- No host-drawn iPod UI, no substitute menu, no invented frame. The front end
  scales and displays; it does not author.
- A firmware update must boot and work unpatched. A patch set that does not
  match its build is refused as a whole (`image_patch.c`).
- Every accelerator names its fallback and the measurement that justifies it.

`COMPATIBILITY-LAYER.md` says the layer must not patch the firmware "to make
the layer's life easier". That rule stands for features and presentation. A
T2 patch below is only for a firmware defect the model cannot satisfy, or an
acceleration whose output is identical where the guest checks it.

## 2. The seam ladder

Take the lowest tier that fully works. A higher tier needs the reason in its
row and the proof it names.

| Tier | What changes | Code in this tree | Allowed when | Proof |
|---|---|---|---|---|
| **T0** Model the chip | Nothing in the guest | `dev_bcm.c`, `s5l8702.c` DISP/LCD/PMU/I2S/ATA, `dev_i2c.c`, `dev_dwc2.c` | Always; the default for every feature | The guest's own UI and state reach their normal result |
| **T1** Replace a service behind the guest's interface | The host does the work; the guest's commands and replies stay the same | host decoder behind `mp_*`, PCM sink behind I2S/DMAC, sectors behind ATA, gadget behind DWC2 | The guest already has a stable interface for the work | The guest reaches the same state with the service on and off |
| **T2** Image patch | Words in the loaded copy, never the installed file | `image_patch.c` (`IMAGE_PATCHES=`) | A guest defect the model cannot legitimately satisfy, or an acceleration identical where the guest checks | Build-keyed words, all-or-nothing, boot with the set removed |
| **T3** Whole-function hook | One guest function body runs natively | `hle.c` (`HLE=`), prologue words | The function is hot, its contract is exact, and T0/T1 cannot remove the work | Opt-in A/B: traps, wall time, same frame or audio |
| **T4** Entry stub | The function entry jumps to a host stub that runs the original instructions on the virtual CPU | `pv.c` (the interrupt-mask helpers) | Only a whole function entry whose prologue identifies it; never one instruction inside a hot function | Measured A/B; on loss, leave it off |

T3 replaces the body with native code. T4 keeps the original code but runs it
through the emulated CPU to avoid a trap per access. A single instruction
substitution loses because entering the host page costs more than the trap it
removes (measured, `RUNTIME-HAL.md` §3).

Rules:

- **Presentation is never T2-T4.** Do not patch a draw call, a frame flush, a
  HUD, a scrubber or a menu. If the pixels are wrong, the model is wrong.
- A T1 service must not change what the guest sees. It changes where the work
  happens, not the results on the guest's interfaces.
- Hooks are off by default. A boot with no `HLE`, no `IMAGE_PATCHES` and
  `PODIUM_NO_PV=1` is the **reference boot**; every feature must pass it. On
  the Video machine `PV=0` only skips the mask redirect; `PODIUM_NO_PV=1` is
  the switch that removes the page itself.

## 3. The presentation contract

The panel is composed in this order:

1. the controller's background colour;
2. a host-decoded video plane, **only** in a plane the guest's controller
   defines;
3. the guest's 2D layers/surfaces, in the controller's order and alpha;
4. the guest's OSD/HUD, if the guest draws it in one of those layers.

The guest's frame is never replaced by a host frame. A host decoder may produce
the base plane; the guest's compositor decides what covers it.

**Classic (S5L8702).** Delivered 2026-12-12. `disp_compose()` reads the guest's
live DISP state and composites the planar-YUV plane at the guest's Z-order
group 2, beneath the guest's UI:

- a layer descriptor at `0x058 + k*0x18` with format 8, 9 or 10 selects the
  plane when present; the `CONTROL` gate at `+0x008` bits 6/5/4 is honored for
  k=0/1/2. **The descriptor selector is unproven**: no trace yet shows the
  retail guest writing 8..10 into that field. If it is absent, the plane still
  activates when all three plane addresses and a destination are programmed,
  with source size/stride at the 1:1 fallback. Exact selector trace: the
  descriptor write at `0x0812705c..0x0812716c` with fmt 8..10, or the format
  argument of the `0x081276dc` case-5 blit;
- Y/U/V are at `+0x038`/`+0x03C`/`+0x040`; `+0x044` is ignored because no
  measurement yet shows it is a fourth plane;
- destination origin/size come from `+0x050`/`+0x04C`, then the older
  `+0x030/+0x034` rectangle when `+0x04C` is unset, then the descriptor's own
  size. `+0x054` is a **crop** of the scaled destination, not a rescale. Exact
  precedence trace: `0x08127964` for the rectangle and `0x08127e20` for the
  clip;
- source size is derived while the planes are one allocation: `U-Y` is
  `stride*height`, `V-U` is `chroma_stride*chroma_height`, and the 4:2:0 /
  4:2:2 / 4:4:4 candidate whose width fits the Y stride wins. A padded luma
  stride is accepted; the test uses 64 bytes for a 16-wide source. If the
  guest allocates them separately, the frame size is decoder metadata that
  DISP does not carry: the fallback is 1:1 with the destination, and a trace
  of the scaler setup (`0x08127d8c`, `0x08127e20`) or the decoder's buffer
  handoff would make it exact. If the plane spans do not identify the layout
  at all, the format code's order (8 -> 4:2:0, 9 -> 4:2:2, 10 -> 4:4:4) is
  the last fallback;
- alpha is the video stage's global alpha at `0x0D8 + stage*8`; planar YUV has
  no per-pixel alpha;
- conversion is BT.601 limited-range. The DISP gamma/colour-matrix tables
  (`+0x0f0..+0x1c4`) are stored by the model but not applied; a trace that
  shows the firmware using a non-identity matrix would make the conversion
  exact. Rotated (`+0x3AC` bit 0) planes stay on the direct path rather than
  guess a 90-degree mapping.

`s5l8702_video_plane()` exposes the guest-programmed Y/U/V buffers to a host
decoder; nothing is installed in the guest and no hook or PV page is involved.
The host test (`test-s5l8702.c` section 9b) programs the controller exactly as
above, writes its pattern through that API, and checks that it appears at
160x120, that two guest-programmed test layers (a menu bar and a HUD bar) stay
above it with the plane still visible between them, that 50% stage alpha
blends, and that removing V removes the plane. It also covers a padded Y stride
(64 bytes for a 16-wide source), a `+0x054` crop that must not rescale, activation
without a format descriptor, and the `+0x030/+0x034` rectangle. Those two
layers are test fixtures on the same DISP path as the firmware's menu and HUD;
the production boot, not this fixture, proves the retail UI is unchanged. The
frame is `docs/evidence/classic-video-plane/frame.png`. The production boot
passes `tools/test-classic-ui` both with and without `PODIUM_NO_PV=1`; that boot
does not program a video plane, so it is the no-regression gate, not movie
proof. A real movie still needs a host decoder on
this seam and a guest that programs a format-8/9/10 plane.

The guard is causal, not a passing-run claim. Four mutations of
`firmware/runner/s5l8702.c` each failed on its own message: removing the blit
-> "video plane is absent or hidden"; shifting the destination by 8 px ->
"video plane is not at the guest's destination origin"; drawing the plane
after the UI stage -> "guest menu is not above video"; forcing the stage alpha
opaque -> "video plane alpha is ignored". Each was reverted; the restored
suite is green under ASan/UBSan, and the default and bare-gate frames are
byte-identical. The transcript is
`docs/evidence/classic-video-plane/mutations.txt`.

**Video (BCM2722).** The display channel (surface create, bulk write, present)
is the 2D seam; `bcm_scanout()` is the only presenter. Today
`video_active()` suppresses guest presents while the host movie service owns
the panel, so the retail mplayer's OSD is absent. That is a documented
deviation, not a pattern to copy. The OSD there is drawn by the VideoCore
application, so the fix is T1: run or decode that application's plane, or model
the overlay from `mp_region`. A firmware patch that paints a lookalike
scrubber is rejected.

**Both.** If the firmware draws the scrubber/HUD with its ARM 2D code, it must
reach the panel. If a VideoCore program draws it, that program is the service.
The host never invents the UI.

**Audio and timing.** The guest's decode path stays in control. The host may
replace the DAC sink, and the decode only where the machine's DSP is absent;
the guest's clock, scrubber and Now Playing state remain the guest's.

## 4. Seam inventory

| Seam | Classic | Video | Next step |
|---|---|---|---|
| Display composition | DISP layers + LCD/DMAC; planar-YUV plane read from live DISP state (host frame at `docs/evidence/classic-video-plane/frame.png`) | BCM surfaces; 2D UI works | Video OSD plane; Classic real decoder on `s5l8702_video_plane()` |
| Video decode | plane seam ready (`s5l8702_video_plane`); no decoder wired | host decoder plays the guest's own file choice; no movie audio | Classic decoder writes the guest plane; Video movie audio |
| Audio sink | shared `i2s_out()`; unmeasured with music | sink works; stream measured silent because the decode does not fill the buffers | one decode contract per machine |
| Storage / ATA | ATA model boots the real volume | IDE model, block device or image | keep the same error contract on both |
| USB | DWC2 model; retail guest never claims the OTG core (measured) | ARC bridge; gadget owned by Linux | retail USB needs a guest-state lever, not a patch |
| Input | wheel controller model; retail `WHEEL_UNITS=8`, Rockbox 4 | PP502x wheel; Rockbox divides by 4 | one input semantic per firmware family |
| Power / PMU | PCF50635; battery and charging partly measured | PCF50605 | prove the UI reads the change |
| Radio / wireless | accessory channel | accessory channel | inject the guest menu, keep the guest UI |

## 5. Bare-boot gate

Families: Classic 2.0.5 retail and RepriseOS (2.0.5 base); Video retail
1.3/1.2.1; Rockbox 5G/5.5G and 6G/7G.

For each family: with `HLE` unset, `IMAGE_PATCHES` unset and
`PODIUM_NO_PV=1`, the image must reach its own UI frame and a key must move it.
One command and one saved artifact per family. A feature that only passes with
a hook is not done.

Measured today: Classic 2.0.5/Reprise paints through `tools/test-classic-ui`
and reaches its menu on the player, with and without `PODIUM_NO_PV=1`; the
Classic planar-YUV composer is host-tested and saved at
`docs/evidence/classic-video-plane/frame.png`; Video retail paints and plays a
movie through the host decoder; Rockbox renders. Open: Classic real video
decode and audio, Classic retail USB, Classic games; Video movie audio, OSD and
3D; the Rockbox 6G wheel flood fix is in the source but not confirmed on the
player.

## 6. Portability contract

- The guest is a 32-bit little-endian ARM with a fixed physical map. Machines
  use guest addresses only; a host pointer never enters guest memory.
- Host differences live in the CPU backend (`cpu.c`: native on 32-bit ARM,
  interpreter on other hosts) and in the front end. A new host adds a CPU
  backend and a frame sink; it does not fork a machine.
- The app boundary is `frameout` (RGB565 frames plus events), not a device
  register.
- Service interfaces use plain C and byte buffers; no Linux type in a machine
  header.
- Host gates build the production machine files (`tools/test-classic-ui` is
  the model). A 64-bit, ARM64, x86 or big-endian host is tested with the
  interpreter build, and the guest image and frame bytes must match.

## 7. Order of work

1. **Hooks off by default.** Done 2026-12-12: `hle.c` installs nothing unless
   `HLE=` names a hook; `test-hle-default.sh` locks it.
2. Make the bare-boot gate explicit for all four families; add a Video
   counterpart to `tools/test-classic-ui` that captures a frame with no hook.
3. **Classic planar-YUV video plane.** Delivered 2026-12-12 for the composer:
   live DISP format/geometry, planar source, stage alpha, UI/HUD above, and a
   saved host frame. Next: a host decoder on `s5l8702_video_plane()` and a
   movie with the guest's own scrubber visible. The Video OSD plane remains.
4. Audio decode seam per machine, proven with a microphone recording.
5. Retail Classic USB: find the guest-state lever (the role manager waits on
   event `0x3c`; no code signals it). A patch is not the answer.
6. GL FIFO consumer for click-wheel games and 3D.

Known limit: a snapshot resumes DRAM as saved. A snapshot taken with hooks
active must not be resumed without restoring the hook state, which the runner
does not save. Cold boot for a run that uses `HLE`.

## 8. Checklist for a new accelerator

- Which tier, and why is the tier below it insufficient?
- Does the unpatched reference boot still pass its gate?
- What happens when the firmware build changes?
- What was measured, on which machine, and what is the fallback?
- Does it touch presentation? Then reject it.
