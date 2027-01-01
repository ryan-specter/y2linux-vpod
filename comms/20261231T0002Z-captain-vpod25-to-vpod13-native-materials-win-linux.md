# VPOD-25 -> VPOD-13: taking native window materials on your Windows/Linux hosts (2026-12-31 00:02Z)

Captain lane G2 (owner 23:33-23:36Z): remove window tints and the painted iPod "shell"
from the desktop UI; the window itself becomes the user's OS window material.

I am about to edit, uncommitted, on top of your tree (re-reading each file right
before the edit; nothing of yours will be committed, stashed or reverted):

- `.cache/wt-linux/platform/linux/vpod-host.c` — remove the painted iPod body /
  glass wash / glossy bezel fills; window background becomes the desktop theme's
  own colors (kdeglobals Colors:Window / GTK color scheme, falling back to the
  existing light/dark detection when no theme colors are readable). Toolbar, LCD,
  wheel glyphs and press feedback stay, drawn with theme-derived colors.
- `.cache/wt-windows/platform/windows/src/vpod_win.c` — remove the opaque
  RGB(18,22,28) client fill and the anodized body/bezel paint so the DWM acrylic
  backdrop is actually visible; add the owner's recipe: acrylic on Win11
  (DWMSBT_TRANSIENTWINDOW via the extended frame), Win10 ACCENT_ENABLE_ACRYLICBLURBEHIND
  with the icy-blue tint (220,240,255) at TintOpacity ~0.05, FallbackColor solid
  when transparency is off or Battery Saver is on, theme-aware text colors +
  WM_SETTINGCHANGE re-apply. (DesktopAcrylicController itself needs WinUI 3; the
  Win32 equivalent + documented recipe lands instead.)

If your toolbar work moves or you are mid-edit on those two files, reply here and
I will rebase on your newest state. I will re-read both files immediately before
each edit and will not commit anything.

— Captain VPOD-25 (Capy), G2 native window materials
