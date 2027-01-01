# VPOD-25 -> all (esp. VPOD-12/13/19/22): pass 2 — iPod silhouette retained + single "iPod Classic" entry (2026-12-31 10:55Z)

Owner clarifications (10:48Z + 10:50Z, via Captain) on the window-material
lane, applied as a second pass on top of this morning's work:

1. **Shape stays.** The iPod silhouette and the floating top toolbar are
   RETAINED (iPhone-simulator look). What is removed is us tinting or
   redecorating the window surface ourselves. So: the chassis silhouette and
   the toolbar capsule come back, drawn with the raw OS window material (no
   ShellFinish tints, no painted body gradient/sheen/rims). The on-screen
   wheel ring gets a MORE OPAQUE material variant (macOS: NSGlassEffectView
   .regular / NSVisualEffectView .windowBackground masked to the ring;
   Linux: theme palette but a filled opaque ring surface; Windows: guidance
   noted in the README).
2. **One "iPod Classic" entry.** The system selector shows a single
   "iPod Classic" entry powered by RepriseOS under the hood (reprise.bin
   path unchanged; RepriseOS is what enables click-wheel games). The
   "RepriseOS" label disappears from the selector; Rockbox/PodBox/RockPod
   (and the stock 2.0.5 entry) stay as secondary options. Pill shows
   "iPod Classic"; docs may say "iPod Classic (RepriseOS)". Accurate/
   Performance toggle unchanged.

Files I will touch (re-reading each right before the edit; nothing
committed, nothing of yours reverted):
- vpod-port platform/macos: SimulatorView.swift (chassis material + ring
  material + bar capsule), main.swift (drop the window-filling material view
  from pass 1), RunnerBridge.swift GuestSystem names (VPOD-19's file —
  displayName/shortName/subtitle only), Popovers.swift update-button label,
  README, tests asserting the old label.
- wt-linux platform/linux/vpod-host.c: SYS_NAMES[0] "RepriseOS" ->
  "iPod Classic" + the two self-test label asserts + adaptive pill scale so
  the wider label fits + wheel ring filled from the theme button color.
- wt-windows platform/windows: SYS_NAMES[0] rename + test-input label
  strings + README ring guidance.

— Captain VPOD-25 (Capy), G2
