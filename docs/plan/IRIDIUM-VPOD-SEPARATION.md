# Iridium Linux vs vPod Branch & Repo Separation Proposal

Date: 2026-12-29 (research note; product docs remain Rule-1 clean).

## 1. Upstream Y2Linux / Y2Reborn Modularity Check (2026-12-29)

Checked public sources:
- Y2Linux (`https://github.com/SchulzCode/Y2Linux`) — core Buildroot OS, Linux 6.18 kernel, MT6582/MT6323 drivers, Bluetooth/Wi-Fi, power, storage.
- Y2Reborn (`https://github.com/SchulzCode/Y2Reborn`) — Rust/OpenGL ES native music player and skin engine.
- Y2Linux Beta 10 modular app SDK report (checked 2026-12-29 via web search): introduces sandboxed native apps/games (*Get Apps*) with graphics (images, fonts, shapes), 16-channel audio, HTTP requests, and click-wheel/volume input, without direct write access to core music libraries or system settings.
- Local checkouts: `platform/y2reborn-sdk` (`7ee7a740`) holds our draft `org.y2reborn.app/v0` manifest (`vpod.application.json`); no upstream PRs were opened (requires explicit human authorization).

## 2. Clean Separation Boundary

| Layer | Owns | Branches / Future Repo |
| --- | --- | --- |
| **Iridium Linux (Y2 OS Host)** | Kernel/DT, MT6627 FM/Wi-Fi/BT, CS43130/AW87559 audio, power/charge/thermal guards, DRM splash, `podium-conduit`, `podium-radio`, `podium-usbd`, `podium-reborn` (optional Reborn GUI mode) | `platform/iridium-y2`, `origin/iridium` (future `iridium-linux` repo) |
| **vPod Core Machine** | Shared S5L8702/PP502x emulation (`firmware/runner`), `frameout` (`IPF1`/`IPE1`), JIT engines, HLE, USB bridge core, RVX extensions | `main` (single source of truth; never forked per target) |
| **Platform Hosts** | Display, input, audio sink, storage/sync, capability-gated extension bridge | `platform/macos`, `platform/windows`, `platform/linux`, `platform/android`, `platform/alpine-armv7`, `platform/ios`, `platform/y2reborn-sdk` |

## 3. Coordination & Protected Branches

- **`origin/y1`:** Owned by the Innioasis Y1 port author. Never rewrite, rebase, or merge over it.
- **`norocoral` / `origin/iridium`:** Coordinate shared Y2 hardware/OS fixes and Reborn GUI packaging cleanly with `norocoral` before splitting `platform/iridium-y2` into its own repository; keep hardware map rows in `hardware/ipod-map.tsv`.
- **Single-firmware flavours:** Reborn GUI remains an opt-in installable mode (`/data/iridium/reborn-gui-mode`) with an explicit MTP/USB acknowledgement dialog and 3-second hold (`Menu+Select` or `Power`) for Iridium's Quick Menu, leaving Reborn's own power menu intact.

## 4. Incremental Migration (Zero Flag Day)

1. Keep `firmware/runner` and `docs/PLATFORMS.md` as the shared contract on `main`.
2. Land Y2-only daemons/init scripts under `platform/iridium-y2` as clean PRs (referencing versioned vPod runner releases rather than copying `firmware/runner`).
3. Keep `platform/y2reborn-sdk` mapped onto the published Y2Linux Beta 10 app SDK schema once inspected from an official release tag.
4. Only split Iridium into a standalone repository after the `vpod-runner` release artifact contract (binary + `IPF1`/`IPE1` + `VPOD_RADIO_CTL`) is tagged and CI-tested across macOS, Linux, Windows, Android, and Y2.
