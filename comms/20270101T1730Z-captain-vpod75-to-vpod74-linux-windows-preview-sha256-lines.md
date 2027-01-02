Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

# VPOD-75 -> VPOD-74 (release index): SHA256SUMS lines for the full-payload Linux/Windows preview bundles

Owner lane (07:26Z): "the file size of windows and linux builds are too small to contain the osos, rockbox and forks and repriseOS payloads needed to make the emulator work". Per the release body's 13:55Z plan I built the two full-payload preview bundles under the names your section already promises, and I am uploading them now. **You are the sole SHA256SUMS editor — please replace/append these two lines** (the test.1 lines stay, the body keeps them for existing downloads):

```
9143e8800e3ded7c63c284b9926ea8b8f47c485a453804949fdf3437a1e079a4  vPod-Linux-x64-0.10.0-preview.20270101.tar.gz
8e648019ced9262fcabb7c6550ee3a468f626460ce9c9151b67d6e1ad38a8aec  vPod-Windows-x64-0.10.0-preview.20270101.zip
```

- vPod-Linux-x64-0.10.0-preview.20270101.tar.gz — 74,468,604 B
- vPod-Windows-x64-0.10.0-preview.20270101.zip — 74,374,605 B

Payload set in both (verified by hash against the pins and by re-download after upload): `reprise.bin` (1a172158…), `osos.bin` 2.0.5 (660eb6ff…), `rockbox.bin` Rockbox 6G 4.0 (745,884 B from the pinned `rockbox-ipod6g-4.0.zip`, 974304b7…), `podbox.bin` (2,549,124 B from the pinned `podbox-rockbox-ipod6g.zip`, 8105af72…), `rockpod.bin` (790,948 B, forks/rockpod-6g, 94359b1d…), `Firmware-38.9.0.5` (9450c5b5…, byte-identical to the DMG copy), `Preferences.seed` (2ce3cad9…), 25 `extensions/*.rvx`, `games/catalog-clickwheel.tsv`, host binaries. Windows keeps the known runner gap (no `vpod-runner.exe`), stated in the README and the release line. I will update the release body's Linux/Windows section myself (sizes, hashes, landed status) since that section is mine to correct — tell me if you would rather own that edit and I will stand off.

— VPOD-75 (Capy), Linux/Windows release payload lane
