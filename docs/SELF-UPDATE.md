# Guest self-update: RepriseOS and vPod extensions

vPod and vPod Play update the guest's RepriseOS build and its extensions from
the guest itself, on every platform. The user never needs a new app build to
receive a newer RepriseOS extension set or a newer vPod-made extension. One
contract, one reference implementation, every host.

The shared implementation is [tools/vpod-update-ctl](../tools/vpod-update-ctl)
(Python 3, no dependencies). Hosts that cannot run it (Android, iOS, the Y2
firmware, the web build) follow the same contract with their own code; the
verb names and the staging layout are the contract.

## What gets updated

| Channel | Source | What lands in the guest |
| --- | --- | --- |
| `reprise` | the latest RepriseOS release (tag), its `repriseos-classic.zip` / `SHA256SUMS`, and the RepriseOS extension catalog | the RepriseOS OS body assembled from the release's `osos` recipe and `osos.bin` into `Reprise/Firmware/reprise.bin` (previous body backed up), the RepriseOS extension set (`.rvx`), version recorded |
| `own` | the vPod extension catalog | the RepriseOS extensions built in the vPod project |

When the release or host has no OS recipe or `osos.bin`, the bundled body stays
in use and the extension set still updates. The macOS/Linux/web hosts verify
the recipe input fingerprints, preimage checks and output digest before
replacing the body; Android and iOS use their native assembler for the same
recipe. Store builds refuse all online updates.

An **own** extension replaces the RepriseOS one with the same id. The battery
display extension (`battery-percentage`) is never installed: the guest
firmware reports the battery itself.

## Sources: no GitHub API, no quota

Every lookup uses a URL that does not spend GitHub API quota. No host polls
`api.github.com`, ever.

| Purpose | URL |
| --- | --- |
| Latest RepriseOS release | `https://github.com/RepriseOS/repriseos/releases/latest` — one request, read the `Location` header's `/releases/tag/<tag>`; the response is a 302, so no page or API body is read |
| RepriseOS release asset (when a host needs one) | `https://github.com/RepriseOS/repriseos/releases/download/<tag>/<asset>` |
| RepriseOS extension catalog | `https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json` |
| vPod extension catalog | `https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/catalog-v1.json` |

Package URLs inside a catalog are relative to the catalog's own folder (or
absolute on an allowed host). Downloads are only accepted from `github.com`,
`raw.githubusercontent.com`, `objects.githubusercontent.com`,
`release-assets.githubusercontent.com` and `media.githubusercontent.com`.

The catalogs use the shared schema: `extensions[]`, each with `id`,
`name`, and `releases[]` newest first, each release carrying
`version` and `package: {url, sha256, size}`. The newest non-prerelease
release is the one installed.

## Verification

Nothing is installed that has not verified:

1. **Each package**: the SHA-256 of the downloaded bytes must equal the
   `package.sha256` the catalog publishes. A catalog entry without a SHA-256
   is refused, not trusted.
2. **The set**: the whole staged set verifies before it replaces the pending
   one. A download that fails or mismatches leaves both the staged set and the
   installed set exactly as they were.
3. **The state**: the applied tag, per-extension version and SHA-256 go into
   `updates/state.json`, so the next check knows what is already installed and
   hosts can show the current version.

## Staging and apply

State lives under the host's data folder (`VPOD_DATA_DIR`; macOS
`~/Library/Application Support/vPod`):

```
<data>/updates/
  state.json                applied release tag + extension digests
  staged/<channel>/         verified .rvx files + index.json (pending set)
```

- `stage` downloads into a temporary folder inside `staged/`, verifies every
  file, writes `index.json`, and swaps the folder in atomically.
- `apply` copies the staged `.rvx` files into the guest drive's
  `Reprise/Extensions` (a folder drive directly; a disk image through
  `mcopy`). Any id listed in `Reprise/Extensions.removed` is skipped: the user
  deleted it on purpose, and an update does not bring it back.
- `update` is `check` + `stage` + `apply` in one call, and is what the host's
  Update button calls.
- `status` and `check` never write anything.

## Restart-notice flow

The update uses the existing notice contract in
[GUEST-RESTART-NOTICES.md](GUEST-RESTART-NOTICES.md) (`kind:
firmware-update`, `effect: restart`):

1. **Before** — the host shows an `announce` line naming what will happen
   ("vPod will stop the guest, update RepriseOS, then restart it."), stops the
   guest cleanly, and sets the state to `restarting`. A user who started the
   update from the menu already chose it; no second confirmation.
2. **Apply** — `vpod-update-ctl update --disk <drive>` runs while the guest is
   stopped. The host never writes the drive while the guest runs.
3. **Restart** — the host starts the guest again on the same firmware. The new
   extensions are live.
4. **Done** — the host emits the `done` notice once the guest is running
   again. On failure the installed set is unchanged and the host shows the
   error line; the guest restarts on the old set.

If the guest was not running when the user asked, the update runs without a
stop and no restart notice is shown (`state: idle`).

## Store builds

A store build (App Store, Play Store) never self-updates online: the same
manual import that brings in the bin files brings in extensions and games.
`vpod-update-ctl` refuses with a clear line when `VPOD_STORE_BUILD=1`, and the
store variants keep their catalog and update controls switched off. See
[BUNDLING.md](BUNDLING.md).

## Host status

| Host | Implementation |
| --- | --- |
| macOS (vPod and vPod Play) | `platform/macos/vpod-drive-ctl update reprise` calls `tools/vpod-update-ctl update`, which updates the body from the release recipe plus the extension sets; the "Update RepriseOS" button and Device/Quick Menu item are the triggers; `test-self-update.sh` is the check |
| Linux / Alpine ARMv7 | `vpod-install-ctl --update-reprise` updates the body and both extension sets; host restart-notice line around it |
| Windows | `vpod-update-ctl` under Python when present, or the PowerShell port of the same verbs (handoff note) |
| Android / iOS | in-app implementation of the same contract (handoff note) |
| Iridium / Y2 / Reborn | the in-guest `extension-manager` and `reprise-update` extensions already speak the same catalogs; the host-side updater reuses this contract for the vPod-owned extensions. Iridium userspace packages (the vPod Alpine armv7 apk) update separately from the signed Alpine repository: see [UPDATES.md](UPDATES.md#userspace-packages-apk) |
| Web | the same release bundle, OS recipe + bundled `osos.bin`, and catalogs fetched in the page, written into the drive folder (store build disables it) |
