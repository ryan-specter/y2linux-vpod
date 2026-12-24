# Desktop launcher payloads

`usr/bin/rofi` and the libraries under `usr/lib` are runtime payloads for the
Applications launcher. They are copied into the desktop image because some
working-player tars have the APK package records but not the files. The
versioned files are stored under their SONAMEs so the dynamic loader finds
them directly; there are no symlinks to recreate in the image tar.

| File | Package | MD5 |
| --- | --- | --- |
| `usr/bin/rofi` | `rofi-x11-wayland` 2.0.0-r0 | `aac1083e11084f537b8163279e42228f` |
| `usr/lib/libxcb-cursor.so.0` | `xcb-util-cursor` 0.1.5-r0 | `53ba2690ec435be2847c8ee5f762c521` |
| `usr/lib/libxcb-ewmh.so.2` | `xcb-util-wm` 0.4.2-r0 | `4f0fff26a5829073ac247fc015b8d349` |
| `usr/lib/libxcb-icccm.so.4` | `xcb-util-wm` 0.4.2-r0 | `356a50444efa396601a39fb111f16211` |
| `usr/lib/libxcb-image.so.0` | `xcb-util-image` 0.4.1-r0 | `44ecf90d67f57f6ab58c7a002bd5b19c` |
| `usr/lib/libxcb-render-util.so.0` | `xcb-util-renderutil` 0.3.10-r0 | `9e71bb249637f1044094ec57bfe959bb` |
| `usr/lib/libxkbcommon-x11.so.0` | `libxkbcommon-x11` 1.13.1-r0 | `f85b96c6710bc636a333939a15bd3fca` |

The Rofi binary is GPL-2.0-or-later. The XCB utility libraries are MIT; the
xkbcommon libraries are MIT. `usr/bin/iridium-appmenu`,
`etc/xdg/rofi/iridium.rasi` and `usr/share/applications/iridium-apps.desktop`
are Iridium project files, not third-party payloads.
