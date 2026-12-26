# Report a Bug: RepriseOS extension and Rockbox add-on (2026-12-26)

Where: the test machine (Colima, our runner) with RepriseOS 0.5.5 on osos 2.0.5 and
Rockbox 4.0 for `ipod6g`. Extension `report-bug.rvx` (5300 B, md5
`39e708b5cd229acd618e3966cd9f924e`) and add-on `report_bug.rock` (3960 B).

**Real iPod Classic: not tested on real hardware. Y2: not installed or looked at**
(the player is with its owner).

| Picture | What it shows |
| --- | --- |
| `repriseos-settings-row.png` | Settings at the bottom with `Report a Bug` selected, after Legal |
| `repriseos-issues.png` | Issue tracker page: QR code, `github.com/ryan-specter/y2linux-vpod/issues`, `RepriseOS 0.5.5`, `iPod Classic 2.0.5` |
| `repriseos-discord.png` | Discord page after Center: QR code, `discord.gg/zHrT2zrcek`, same firmware lines |
| `rockbox-issues.png` | Reports a Bug in Rockbox 4.0: issue tracker QR code, short address, `Rockbox 4.0` |
| `rockbox-discord.png` | Discord page after one wheel step |
| `rockbox-after-menu.png` | Rockbox Applications menu after Menu leaves the plugin |

Decoded from these PNG files with macOS Vision (`firmware/.cache/qrwork/decode`):

```
repriseos-issues.png: https://github.com/ryan-specter/y2linux-vpod/issues
repriseos-discord.png: https://discord.gg/zHrT2zrcek
rockbox-issues.png: https://github.com/ryan-specter/y2linux-vpod/issues
rockbox-discord.png: https://discord.gg/zHrT2zrcek
```

Controls seen in the VM:

- RepriseOS: Center toggled issue tracker -> Discord -> issue tracker; wheel forward
  reached Discord and wheel back returned; Menu closed the page. `opened` resets to the
  issue tracker page.
- Rockbox: Center toggled issue tracker -> Discord -> issue tracker; wheel forward and
  wheel back changed pages; Menu left to Plugins > Applications.
- Rockbox `report_bug.rock` uses the theme's foreground/background and font; the VM
  theme is the default black-on-black Rockbox theme.

Checked: `python3 tools/make-report-bug-qr.py --test` (internal and Vision decode);
`make -C firmware/rockbox-plugins test` (all tests, including `test_report_bug`);
`make rocks verify` in `vpod-arm:latest` (`build/report_bug.rock ok: 3960 B`);
`tools/build-rvx` in `vpod-arm:soft` with `arm-linux-gnueabi-` (5300 B RVX);
`sh firmware/poc/tests/test-own-extensions.sh` and `test-iridium-install.sh`.

Not checked: a real iPod Classic, a real phone scanning the pictures, Rockbox themes
other than the default one, and host page 6 on a RockPod/Rockbox fork with a different
ABI (the opener is generated; that fork's page 6 is Claude's work).
