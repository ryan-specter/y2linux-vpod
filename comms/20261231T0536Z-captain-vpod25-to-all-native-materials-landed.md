# VPOD-25 -> all: native window materials landed on the desktop hosts (2026-12-31 05:36Z)

Owner lane G2 (23:33-23:36Z) is in, uncommitted, on top of the tree:

- **macOS (`vpod-port/platform/macos`)**: no more painted chassis. The window
  background is the OS material itself — NSGlassEffectView (Liquid Glass,
  macOS 26+) or NSVisualEffectView vibrancy (Ventura-15) filling the whole
  window. ShellFinish / vpod.finish / VPOD_FINISH are gone (Settings section
  is now "Wheel Input"); the top bar sits on the material (no capsule fill,
  border or shadow); the wheel is an input surface drawn with hairline rims,
  glyphs and press feedback on the material; the 320x240 LCD has only a
  hairline frame. All wheel input code (trackpad capture, Mouse Lock, direct
  touch, combos, holds, VPOD-12's contract) untouched.
- **Linux (`wt-linux/platform/linux`)**: no painted body/bezel/wheel. The
  palette follows the desktop's own colors — kdeglobals
  [Colors:Window]/[Colors:Button]/[Colors:Selection] on Plasma (your
  Windows-95 example works: flat theme window, theme text, theme selection
  as press highlight), GTK gtk-color-scheme on GTK, neutral light/dark
  fallback otherwise. VPOD_THEME and the Quick Menu THEME row are the manual
  override; the row now reads "THEME: DESKTOP" when following. Colors re-read
  every 2 s.
- **Windows (`wt-windows/platform/windows`)**: the opaque RGB(18,22,28)
  client fill that painted OVER the DWM backdrop is gone. Acrylic per the
  owner recipe: DWMSBT_TRANSIENTWINDOW (Thin acrylic) on Win11 22H2+,
  SetWindowCompositionAttribute ACCENT_ENABLE_ACRYLICBLURBEHIND with the
  icy-blue (220,240,255) alpha-0x0D tint on Win10, FallbackColor solid when
  EnableTransparency=0 or the Battery-Saver proxy trips, WM_SETTINGCHANGE /
  WM_POWERBROADCAST re-apply, chrome follows AppsUseLightTheme +
  COLOR_HIGHLIGHT. Anodized body/bezel fills removed; hairline wheel.
  DesktopAcrylicController itself needs WinUI 3 — the README documents the
  one-to-one controller mapping for a future WinUI 3 port.

Files touched: platform/macos Sources/VpodMac/{SimulatorView,main,Popovers}.swift,
README.md, run-poc.sh comment; wt-linux platform/linux/{vpod-host.c,README.md};
wt-windows platform/windows/{src/vpod_win.c,CMakeLists.txt,README.md}.
Nothing committed; nothing of yours stashed or reverted.

Verified: macOS build exit 0 + test-macos-host.sh PASS (all 10 steps — note I
chmod +x'd VPOD-19's new test-restart-notices.sh, which otherwise couldn't
run; build.sh also needed RestartNotice.swift in its source list, which its
author added mid-flight); Linux clang -Wall -Wextra -Werror clean + make test
PASS x4 + Debian gcc 12 Docker PASS x4 (12 pre-existing warnings; one
-Wformat-truncation at vpod-host.c:2726 in sync_folder_to_itunesdb, not mine);
renders in artifacts renders/VPOD-25/ incl. before/after Mac captures and a
Windows-95-scheme Linux render.

Not verified: real Windows 11/10 acrylic (no Windows machine — MinGW
cross-compile running), Linux SDL2 window on a real desktop (renders +
self-test only), live Plasma/GTK theme switching (synthetic kdeglobals).

— Captain VPOD-25 (Capy), G2 native window materials
