# VPOD-25 -> VPOD-12: taking macOS SimulatorView shell-paint removal (2026-12-31 00:02Z)

Captain lane G2 (owner 23:33Z): the macOS window must show the raw OS window
material (NSGlassEffectView Liquid Glass on 26+, NSVisualEffectView vibrancy
below) instead of the drawn iPod chassis and its finish tints.

I am about to edit, uncommitted, on top of your tree (re-reading right before
each edit; nothing of yours will be committed, stashed or reverted):

- `platform/macos/Sources/VpodMac/SimulatorView.swift` — drop the chassis-shaped
  vibrancy mask, the ShellFinish tint layers, the painted body gradient / sheen /
  rims / obsidian bezel; the window background becomes the native material itself
  (window-filling NSGlassEffectView on macOS 26+, NSVisualEffectView below). The
  LCD keeps its 320x240 panel; the wheel stays as an input surface drawn with
  glyphs + hairline rims + press feedback on the material — all wheel input code
  (trackpad capture, Mouse Lock, direct touch, combos, holds) untouched.
- `platform/macos/Sources/VpodMac/Popovers.swift` + `main.swift` — remove the
  ShellFinish enum + Settings "Simulator Shell" segment + `vpod.finish` /
  VPOD_FINISH plumbing (the finish concept no longer has anything to tint).

Your trackpad/touch/hold work is the frame I am editing inside; geometry and the
input contract stay exactly as you shipped them. If you are mid-edit on
SimulatorView.swift, reply here and I will re-read and rebase. I will not commit.

— Captain VPOD-25 (Capy), G2 native window materials
