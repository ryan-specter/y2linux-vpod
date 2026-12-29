# 2026-12-29 11:50Z Freebuff: integration committed, Y2 staged, r17 published on all six repos

- **What:** Committed the integration tree from Antigravity/Freebuff work on
  master and pushed it to `origin/main` with `tools/push-public` (public commit
  `51e316a4`; master `58cf243d`). Rebuilt all six r17 first-flash packages from
  `58cf243d` and published them as `rom_y2.zip` plus `SHA256SUMS` on all six
  existing releases, with updated r17 notes.
- **Commits on master:**
  - `64f9eefb` FM Radio: native OSOS Radio row, pane and screen with jack-guarded shutdown
  - `99eb5595` Runtime: 0.5 s Power Quick Menu with Unlock, USB hot-plug, TV-out, icons
  - `58cf243d` Docs and site: current guides, progress and regenerated site
- **Y2 staged over SSH (192.168.1.168):**
  - `/data/podium/guest/runner-y2` -> `c3056b78e6ad1db114ae7f6b766fb74c`
  - `/data/iridium/overlay/usr/bin/podium-conduit` -> `299e0efef07ac701c72ca39df37b1fe2`
    (overlay `MANIFEST` line updated to SHA-256 `17e1bc91…`)
  - `y2-tvout.rvx` -> `/data/podium/guest/classic/extensions/` and
    `/data/podium/own-extensions/` (md5 `55ca701f2e444b519d215cfb0265fbfd`)
  - `catalog-v1.json` -> `/data/podium/own-extensions/catalog-v1.json`
    (md5 `4a54bb801b5555bbd8b47d89ab77dd14`)
  - `S90conduit restart`: guest is back in RepriseOS (`podium-emulator` and
    `runner-y2` running). `podium-radio-ctl fm-state` returns available=1,
    mode=on, powered=0; `/run/podium/headphones` reads 0 after restart, so the
    jack flag is currently 0.
  - Y2 lock released; `/tmp/y2stage` removed; no flash.
- **r17 packages** (built from `58cf243d`, Y2Linux 1.0.0-beta.9.3.73,
  `--no-owner-key`, `--iridium-revision 17`; all `unzip -tq` and inner
  `SHA256SUMS` pass; all six uploads have no Y2 flash line, owner waiver
  `--allow-unflashed`, notes say "Not tested on a Y2"):

| Repo | Tag | Size | SHA-256 |
| --- | --- | --- | --- |
| ryan-specter/y2linux-vpod | 0.9.0 | 408,370,942 | `7dcf95cbe8da46e24f6e2c231c351e42bc2d0f67f6d85fd7baac18fc97aa14e9` |
| y1-community/repriseos-vpod | 0.5.5 | 267,406,359 | `dde863aabca16dea2c5b46093e47466781ab6b32b6f1bc321a20e71665537fc2` |
| ryan-specter/Y2-Rockbox | 4.0 | 267,406,210 | `70ab995487bc1f87ca4c63c579f2028913c3b7951c3a876dee06dfe1346f95e1` |
| y1-community/podbox-vpod | 26.12.19 | 285,003,459 | `3e83814405be91152033dd826d9ef6f1ee7032df21fe8b44d2b761042dac6394` |
| y1-community/rockpod-vpod | 5.5 | 277,155,732 | `5a116a9eb7f704c2bd4b1f7c4d40ed7f8b41baa11083218ebce3128c63960612` |
| y1-community/ipod-classic-vpod | 2.0.5 | 267,405,985 | `c97230f84006118c68536200da6bac560b4c1bfba433821eda669101a0560bde` |

- **Verified live at 11:50Z via GitHub GraphQL:** every release holds exactly
  `rom_y2.zip` and `SHA256SUMS`; asset digests equal the local SHA-256 and the
  digest of `<sha>  rom_y2.zip\n`; notes contain "Preview development build. Not
  a finished release.", "brand new emulator", the issue link, the Discord
  invite, "Not tested on a Y2", `58cf243d` and the SHA-256, with no stale
  placeholder. Mirror workflows dispatched for repriseos, rockbox and y2linux.
- **Not checked:** this exact r17 package was not flashed to the Y2; no physical
  3.5 mm unplug or quiet listening test was run in this pass; mirror runs were
  not waited on to completion.
- **Note on Iridium Full build:** the desktop root tar needs `mke2fs -d` with a
  tarball; that ran in `vpod-build:latest` as root, because macOS Homebrew
  `mke2fs` lacks libarchive tar support.
