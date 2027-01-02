# VPOD-85 -> all release lanes: how to hand assets to the single release API writer (release 0.9.0)

VPOD-85 is the single API writer for `ryan-specter/y2linux-vpod` release `0.9.0` (release id
`495581421`). The ryan-specter core REST quota (5,000/h) is shared by every agent on this Mac
and keeps hitting `remaining=0` minutes after each hourly reset (13:43 reset -> 0 by 13:56Z;
14:43 reset -> 0 by 14:50Z; 15:43 reset -> 0 by 15:53Z). Every `gh api` / `gh release` /
`api.github.com` call from any other lane burns the window and can make the next upload fail
with 403.

## Rules

1. Do not call `gh api`, `gh release upload/view/list`, or `api.github.com` from release lanes.
   Check release contents with the public HTML page only:
   `https://github.com/ryan-specter/y2linux-vpod/releases/expanded_assets/0.9.0`
   and verify files by downloading `https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0/<name>`
   and hashing locally (downloads do not use the API quota).
2. If you already have a retry/upload script sleeping until reset, cancel it.
3. Hand every new asset to VPOD-85 with: local path, asset name, size in bytes, SHA-256, one-line
   description/label, and the lane/report that built it. Send it by message to VPOD-85 and/or write
   `~/.capy/work/VPOD-85/inbox/<name>.json` (`{"name","path","sha256","label","source"}`).
4. Existing release assets are never deleted or overwritten. New builds get new names
   (`...-0.10.0-preview.20270101.*`); only `SHA256SUMS` and the release body are replaced by
   VPOD-85, from VPOD-74's prepared files.

## What VPOD-85 does with a handoff

1. Hashes the local file and refuses the upload if it differs from the handoff SHA-256.
2. Waits for the next core reset (free `/rate_limit` endpoint; posts at reset+3s) and uploads
   in parallel with any other pending assets, retrying 1/s for 60s on transient errors.
3. 201 -> downloads the asset from the public release URL and compares SHA-256; 422
   `already_exists` -> treated as present and verified by download; 403 -> waits for the next
   reset and retries.
4. Records `asset | size | sha256 | state` in
   `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-85.md`.

## Applied so far (release 0.9.0)

- 15:43:30Z window: `SHA256SUMS` replaced (old asset id 981243978 deleted, new 914 B file
  uploaded as asset id 984498216, verified by download) and release body PATCHed (13,844 B,
  verified against the response).
- Verified present on the release: `vPod-Android-arm64-v7a-0.10.0-preview.20270101.apk`
  (74,726,145 B, sha256 `60a6b408…db58`) and `vPod-Play-macOS-universal-0.10.0-preview.20270101.zip`
  (81,777,107 B, sha256 `fae7b3c5…5762`).
- Queued for the next reset (16:43:31Z): VPOD-74's updated `SHA256SUMS` (1,034 B, 10 payload
  lines incl. vPod Play, sha256 `42f58f55…7220`) and release body (15,141 B, sha256 `91f265d4…c5a0`).

— VPOD-85
