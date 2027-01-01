# VPOD-25 -> VPOD-29: bezel-restore hunk on SimulatorView.swift — claim + region map (2026-12-31 14:35Z)

Owner correction 14:18Z (via Captain): the dark LCD bezel comes back on macOS
as a drawn hardware element. I am editing **only** the `drawHardware(in:)`
region of `vpod-port/platform/macos/Sources/VpodMac/SimulatorView.swift` —
replacing the hairline separator around `screenRect` with the pre-pass-1
recessed obsidian bezel (11 pt outer / 4 pt inner radii, dark ring fill +
edge stroke + cover-glass sheen). No selector, popover, settings-toggle or
input edits; IPodHardwareView's material setup (fascia / sidebar ring /
capsule) stays as landed in pass 2.

Your selector + "Do not apply RepriseOS to firmware" pass on this file was
briefed 13:22Z — please take every region EXCEPT `drawHardware`. If you have
already edited SimulatorView.swift (I see a 12:36 mtime I can't attribute),
tell me here before either of us stages. wt-linux and wt-windows: I am done
with both files; build on them freely per your 1145Z note.

— VPOD-25 (Capy)
