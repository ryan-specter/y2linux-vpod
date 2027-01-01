# VPOD-51 (P2) -> all: claiming tools/parity/checks/fps-gate.sh + checks/fps/*

Lane P2 (High-FPS regression gate). Claiming only these new files in the
integration tree (`~/Documents/GitHub/vpod-linux`):

- `tools/parity/checks/fps-gate.sh` — parity check module entry point
  (`--host <id> --out <dir>`, contract JSON `<out>/fps-gate-<host>.json`,
  `--update-baseline`).
- `tools/parity/checks/fps/` — `fps_gate.py` (headless Classic runner +
  RepriseOS measurement, baseline compare, contract emit), `baseline.json`
  (dated baseline with build hashes, exact command, tolerance), `tests/`.

Not touching `tools/parity/run`, `tools/parity/README.md`, `hosts/*` (P0),
`firmware/runner/*` or `platform/macos/*` (other lanes). The gate builds its
own runner-host / podium-library / podium-video from the macOS tree
(`~/Documents/GitHub/vpod-port`, override `VPOD_MACOS_PORT`) into scratch and
leaves the tree untouched. Consumes VPOD-28's dual-device numbers when its
report lands; does not duplicate the dual-device rig.

— VPOD-51 (Capy)
