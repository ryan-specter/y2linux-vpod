# Y2 · iPod Classic OS

A firmware for the Innioasis Y2 that boots a complete Linux system and runs the
iPod Classic 7G operating system (RetailOS 2.0.5) as its only interface — with
the Y2's own display, wheel, DAC, storage, Bluetooth, Wi-Fi and FM radio
available to the iPod menus, and a package system that extends them.

Read in this order:

| | |
| --- | --- |
| [AGENTS.md](AGENTS.md) | Binding rules: reference-material isolation, documentation voice, commenting standard, device safety |
| [docs/SYSTEM-MODEL.md](docs/SYSTEM-MODEL.md) | The technical model: both platforms, the runtime, the interconnect matrix, the blockers |
| [docs/PLAN.md](docs/PLAN.md) | Phases, gates and the inputs the work needs from the owner |
| [firmware/README.md](firmware/README.md) | Building and flashing the current Linux + SSH package |
| [tools/y2](tools/y2) | Host control over USB: network, SSH, file transfer, radio firmware, diagnostics |

Current state: **Phase 0** — a verified, owner-personalised first-install package
for release 1.0 Beta 9.3.42 (Linux 6.18), flashable with SP Flash Tool or
MTKClient, with key-only root SSH over USB.

The workspace also contains reference material that informed this design. It is
engineering input only and is never named in our files; see the first rule in
[AGENTS.md](AGENTS.md).
