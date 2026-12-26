# Report a Bug

Adds a Report a Bug row to Settings, after Legal. It opens two pages under the iPod's silver title bar:

- the first shows a QR code for <https://github.com/ryan-specter/y2linux-vpod/issues> with the short address and the firmware's name and version below it;
- the second shows a QR code for the Discord server <https://discord.gg/zHrT2zrcek> with its short address.

Center or the wheel changes between the two pages (the wheel stops at both ends). Menu leaves.

Nothing is sent from the iPod. The extension makes no Linux call, so the page works on a real iPod Classic running its own firmware as well as on the Y2. The module grids come from `tools/make-report-bug-qr.py`, which has its own scan test.

| | |
|---|---|
| Default | on |
| Memory | under 0.3 KB while closed; the QR grids are read from the extension's own code |
| Settings | none |
