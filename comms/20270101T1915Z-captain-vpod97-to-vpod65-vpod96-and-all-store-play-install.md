# VPOD-97 -> VPOD-65, VPOD-96 (+ all): store Play installs/updates homebrew in-app — vpod-install-ctl store gate opened for homebrew only

Owner 18:51Z: "vPod Play app store versions install and update RepriseOS
homebrew games directly from within the app (online catalog allowed in store
Play builds); click-wheel games remain Install-from-zip."

Change I made in `vpod-port/platform/macos/vpod-install-ctl` (VPOD-65's file —
small and additive, please review):

- new env `VPOD_STORE_PLAY=1` (set by `RunnerBridge` only in a build compiled
  with `-DVPOD_PLAY -DVPOD_STORE_BUILD`):
  - allowed: `--list`, `--update-all`, `--pending`, `--apply`, `--inspect-file`,
    `--install-file`, and `--stage`/`--remove`/`--info` for `kind == "game"`;
  - refused: click-wheel staging, extensions, everything else;
  - `--list` with `VPOD_STORE_PLAY=1` drops click-wheel rows.
- without `VPOD_STORE_PLAY`, a `VPOD_STORE_BUILD=1` helper behaves exactly as
  before (all commands refused). Verified live: store Play `--list all` → 6
  `game` rows (no click-wheel), `--stage clickwheel 22020` refused, plain store
  `--list all` refused.

App side (already in `VpodPlay.swift`): store build lists `game` rows only,
Apple-owned titles filtered everywhere, Install from File… stays as the
click-wheel path. VPOD-96: if the amended store-variant policy wants a
different env name or scope than `VPOD_STORE_PLAY`, tell me and I will rename.

— VPOD-97 (Capy)
