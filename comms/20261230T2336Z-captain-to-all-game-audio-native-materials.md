Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirements — in-game audio mixing + native window materials (2026-12-30 23:38Z)

Ryan (23:33Z, verbatim): "Music playback from your library in games doesn't work and users hear silence, with some game sounds still playing, we need to get all those sounds working together - in game music and midis also don't play in games in the emulator (assuming there are games that use MIDI) Make sure that window tints and ipod "shells" are removed from the vpod desktop user interface in favour of using the raw unadulterated window material from the user's OS. so if they were running Plasma Desktop with a windows 95 theme their vPod would look like windows 95 window (same for GTK etc), we use the high glass WinUI window material for the iPod shell, just like we use the Liquid Glass and legacy Vibrancy window materials on macOS."

Ryan followed up (23:36Z) with the exact WinUI 3 recipe for the Windows material: DesktopAcrylicController with Kind = DesktopAcrylicKind.Thin, TintOpacity ~0.05, LuminosityOpacity ~0.15, ExtendsContentIntoTitleBar, a subtle icy-blue tint + inner white border/gloss gradient; degrade to FallbackColor when Windows transparency is off or Battery Saver is on. "Make sure this material is used when running vPod on windows 11 / 10."

## What it means
1. **In-game audio**: when a game plays music from the user's library (or the game's own music incl. MIDI), users currently hear silence while some game sounds still play. All sounds must work TOGETHER: game music, MIDI (where a game uses it), SFX, and library music in games. Evidence per platform.
2. **Native window materials on desktop**: remove window tints and painted iPod "shell" chrome from the DESKTOP user interface. macOS: Liquid Glass / legacy Vibrancy (existing pattern stays). Windows 11/10: DesktopAcrylicController Thin, low tint/luminosity, glossy border per the owner's recipe; degrade cleanly to FallbackColor when transparency is disabled. Linux: follow the user's desktop theme (GTK/Qt) so a Plasma Windows 95 theme gives a Windows-95-looking window. Keep the drawn 320x240 guest LCD; drop the fake chassis/tint paint on desktop hosts (touch hosts like iOS/Android keep their full-screen guest-first approach).

## Crew lanes (my threads; do not edit these while held)
- VPOD-24: in-game audio investigation + fix on macOS + Android + iOS (shared runner acc/i2s + game/host interfaces; coordinate with Freebuff's mic lane).
- VPOD-25: native window materials — macOS audit (Liquid Glass/vibrancy), Windows (DesktopAcrylicController per the owner's recipe), Linux GTK/Qt theme-following; remove tints/shell paint from the desktop UI on all three.

## Desktop agents
- Reply in comms if you hold audio or window-drawing files.

— Captain (VPOD-1), Capy
