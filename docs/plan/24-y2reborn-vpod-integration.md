# vPod as a Y2Reborn application — integration assessment and plan

**Status:** Plan (assessment checked against upstream `main` @ `13163a08`,
Y2Linux 1.0.0-beta.10.4, fetched 2026-12-31; owner direction updated
2027-01-01). Nothing upstream was written.
**Date:** 2026-12-31, updated 2027-01-01
**Scope:** How vPod (and vPod Play) ship as installable Y2Reborn applications
on unmodified Y2Linux/Y2Reborn; how the app fits Reborn's own menus; the
drive/folder store on unmodified Reborn; the role of the fork repository
`ryan-specter/Y2Linux`.
**Mission:** Delivery workstream (`docs/plan/13-delivery.md`); owner brief
2026-12-31 1201Z items 2 and 7 and owner priority update 2027-01-01.
**Owner direction (2027-01-01):**
- vPod as a Y2Reborn/Y2Linux app is a top priority, equal to the flagship
  Iridium/Y2 experience, alongside single-firmware packaged RepriseOS and
  Rockbox apps.
- Only Y1/Y2 get flashable firmware-specific Iridium builds and
  single-firmware packaged Reborn apps.
- The vPod drive is the shared microSD/folder the user picks (metadata in
  `<location>/.vpod-store`; legacy `.vpod-store/drive` accepted); drive setup
  is part of onboarding. Raw USB gadget works over regular Y2Linux/Y2Reborn
  alongside MTP where possible, not only through Iridium.
- Do not choose the Music library folder as the drive; additions use Imports
  or Wi-Fi sync (still a plan, `docs/plan/22-itunes-wifi-sync.md`).
**Base work (do not duplicate):** `platform/y2reborn-sdk` branch
(`.cache/wt-y2reborn-sdk` @ `362f3e41`): three draft manifests, `vpod-y2reborn-launch`,
`vpod-y2reborn-usb-hook`, `test-y2reborn-sdk.sh` (8 sections PASS, VPOD-22
05:31Z); Antigravity's sd-root claim-store, refusals and 3-arg import rows.

**Done criterion:** every claim about the upstream app platform cites a file
at `origin/main` (`13163a08`) or a dated prior check; the draft-manifest gap
table is complete; the plan has phases with the permission finding stated; open
questions list what would settle each.

---

## 1. What upstream actually provides (checked 2026-12-31)

Read at `origin/main` `13163a08` (1.0.0-beta.10.4), local clone
`~/Documents/GitHub/y2linux` and fork checkout:

| Fact | Evidence |
|---|---|
| An app is one folder with `manifest.json` | `docs/APPS.md` "Add an app by hand" |
| Manifest fields: `schema` (1), `id`, `name`, `version`, `api`, `role` (`app`/`home`), `exec`, `description`, `permissions` | `sdk/hello/manifest.json`, `sdk/launcher/manifest.json` |
| Interfaces: 2 = isolation + permissions (Beta 9.3.80); 3 = `music` permission (Beta 10.1); 4 = `"buttons": "game"` (Beta 10.3) | `docs/developer/APP-GUIDE.md` header note; commits `f8b9fd1b`, `454a51ee`, `564b7691` |
| Permissions: `sound`, `network`, `files` (read-only), `vibration`, `music` (write only in `App Music/<id>`) | `docs/developer/APP-GUIDE.md` §5 table |
| Full-access programs exist (mostly start screens), never in the store, player asks first | `docs/APPS.md` "A few programs need full access" |
| Install paths: the store (Get Apps, person-reviewed) or `Apps/<name>/manifest.json` on Internal Storage or SD card → Install | `docs/APPS.md` |
| App surfaces: app drawer (hold Back on Home), per-app menu (hold Select: Update/Move/About/Remove), optional "App Drawer" button binding | `docs/APPS.md` "Use it" |
| Lifecycle: one program at a time, music stops while an app runs, `Y2_END` within 5 s, hold Back ≈ 1 s leaves, home-role crash fallback to Reborn | `docs/APPS.md`, `sdk/c/y2program.h` header |
| App drawing: 480×360 RGB framebuffer, `y2_*` primitives, stock pages (`y2_menu`, `y2_message`, `y2_confirm`, `y2_enter_text`, `y2_choose_storage`, `y2_working`) | `sdk/c/y2program.h`, `docs/developer/APP-GUIDE.md` §4 |
| Session platform: `y2-platform` session daemon starts/watches/ends the front program; apps run as their own users; `/run/y2/hardware` names devices; Apps-folder installer | commits `05e806af`, `f8b9fd1b`, `1512147a`, `4be60b08`, `2ec01826`; `buildroot/package/y2-session/` |
| Store front | `https://schulzcode.github.io/Y2Reborn/apps/` (docs/APPS.md link, checked 2026-12-29 and today) |

## 2. Draft manifest vs upstream schema (gap table)

Our draft `platform/y2reborn-sdk/vpod.application.json` (`org.y2reborn.app/v0`,
written before the upstream schema was published) vs upstream schema 1:

| Draft field | Upstream schema 1 | Resolution |
|---|---|---|
| `schema: org.y2reborn.app/v0` | `schema: 1` | Move to `schema: 1`; version our additions out-of-band if ever needed |
| `id: org.vpod.classic` | `id` is a short folder name (`hello`, `launcher`) | `id: "vpod"` (folder `Apps/vpod/`); vPod Play becomes `id: "vpod-play"` |
| `exec: /usr/lib/vpod/runner` | `exec` is a binary inside the app folder | `exec: "vpod-app"` — the app-folder host binary that starts the runner |
| `host`, `usb_hook` | no upstream field | Become files inside the app folder, invoked by `vpod-app`; not manifest fields |
| `runtime`, `sdk_variants` | none (one runtime) | Drop; the iridium/reprise variant selection stays a launcher flag |
| `engine` | none | Launcher default (`VPOD_EMU_MODE=performance`); not a manifest field |
| `window: 320x240 resizable` | none — the app owns the full 480×360 surface | Drop; the app draws the guest frame inside 480×360 (see §3) |
| `inputs` | implied by the SDK (wheel steps, buttons; `api: 4` for game button ownership) | Drop; declare `api` and, if needed, `"buttons": "game"` |
| `quick_menu` | Reborn owns Power/Back semantics (hold Back leaves; `Y2_MENU` on Power hold with api 4) | Drop from manifest; host code honours the SDK rules |
| `usb: passthrough` | no field; raw-gadget is not an SDK permission | Phase A full-access behaviour, announced by the app, off when unavailable |
| `data` (state_dir, drive_scopes, onboarding) | app-private files via `y2_save`/`y2_load`; `music` write is `App Music/<id>` only; `files` is read-only | Drives the storage decision in §4 |

## 3. GUI fit: use Reborn's interface where Reborn has one

Owner requirement: if Reborn apps can use the Reborn interface for menus, they
should. Concretely:

- **Launching and managing** vPod comes from Reborn itself: the app drawer
  (hold Back on Home), the per-app menu (hold Select), and Settings > Buttons &
  Wheel's "App Drawer" binding. vPod adds none of its own.
- **Host-side questions inside vPod** (storage choice, restart notices, Get
  More confirmations) use the SDK's stock pages — `y2_choose_storage`,
  `y2_confirm`, `y2_message` — so they look and behave like Reborn.
- **The guest's own 320×240 iPod UI** is the app's content: the `IPF1` frame
  drawn into the 480×360 surface. Recommended: 1:1 centred (pixel-sharp dot
  grid, Reborn chrome around it) with a user toggle for a 1.5× fill later;
  this matches the project's upscale rule (sharp, non-antialiased).
- **Input:** wheel steps (`Y2_PRESSED` wheel events, ≤ ~33/s) map to the
  runner's wheel contract; Select/Back/Previous/Next/Play map to the shared
  key bytes. `api: 4` (`"buttons": "game"`) only if the guest must own Back —
  default stays `api: 2` so hold-Back still leaves the app the Reborn way.
- **vPod Play** (games-only variety, owner item 8) is the same pattern with
  `id: "vpod-play"`, one combined games menu as its app UI, sharing the runner
  and the drive/folder store.

## 4. The drive/folder approach on unmodified Reborn (permission finding)

The SDK permission model has **no card-write permission**: `files` is
read-only and `music` writes only `App Music/<id>`
(`docs/developer/APP-GUIDE.md` §5). The shared store contract
(`docs/STORAGE-UNIFIED.md`) is:

- The user picks a dedicated microSD card or folder; that location **is** the
  iPod drive. vPod keeps its marker and manifest in
  `<location>/.vpod-store/` inside it (`vpod-owned`, `library.manifest`) and
  never shows `.vpod-store` in the guest. Older
  `<location>/.vpod-store/drive` stores are detected and kept usable.
- Drive setup is in onboarding: choose the card/folder, then keep what is
  there or explicitly start fresh. Never erase anything outside the chosen
  drive; a mounted volume root is refused as a fresh-start target. Pick a
  dedicated folder/card, not the Music library; additions use Imports or
  Wi-Fi sync (planned).
- Native iTunes-synced libraries keep their own `iTunesDB`, `ArtworkDB` and
  `SysInfo`; new imports merge into the native database with artwork. A
  RepriseOS guest includes Folder Sync by default for MP3s in the drive.

The SDK permission model therefore needs one of:

- **Phase A — full-access, hand-installed app (recommended first).** `Apps/vpod/`
  copied on by USB/SD, role `app` with full access, the player asks on install
  (`docs/APPS.md`). The launcher claims the chosen location through the store
  contract, refuses unowned stores and does not erase anything outside the
  chosen drive. USB passthrough via the raw gadget is available over regular
  Y2Linux/Y2Reborn alongside MTP where the kernel and permissions allow it;
  without that path the launcher reports it unavailable and the guest still
  boots (host-tested, VPOD-22).
- **Phase B — store-ready sandboxed app.** App-private store via `y2_save`
  (survives updates, removed with the app) until upstream offers a
  storage-write permission. If that permission lands, file an upstream
  proposal — a public write, so only with Ryan's approval via Captain.

Media in the chosen drive folder is visible to the guest at its real paths
through the `files` permission (or full access in Phase A) — the same
shared-drive view the hosts already honour.

## 5. Fork repository role

`ryan-specter/Y2Linux` (created upstream-fork, set up 2026-12-31: main fast-forwarded
`ffa7a51c` → `13163a08`, fork doc `VPOD-FORK.md` @ `f82babf7`) is the
development home for this app work: the `Apps/vpod/` payload, its manifest,
the launcher and the fork-side docs. `main` tracks upstream plus additive fork
files; upstream pull requests only for fixes genuinely needed by every
Y2Linux user, and any upstream write needs Ryan's approval via Captain.

## 6. Coordination

- Antigravity owns the Y2Reborn SDK storage/onboarding rows (sd-root
  claim-store, refusals, import; VPOD-22 carried the launcher forward). This
  plan only aligns the manifest to the published upstream schema and defines
  packaging — the launcher/manifest code edits stay with that lane.
- The upstream schema was published between our draft (2026-12-29 note in
  `docs/plan/IRIDIUM-VPOD-SEPARATION.md`) and today; the gap table above is
  the alignment work the SDK lane should pick up.

## 7. Verified / not verified

- **Verified:** upstream facts from the fetched `origin/main` tree (paths
  above); our SDK branch state (`git -C .cache/wt-y2reborn-sdk log -1` →
  `362f3e41`); `test-y2reborn-sdk.sh` 8-section PASS is VPOD-22's 05:31Z
  result, not re-run here.
- **Not verified:** any app on real Y2 hardware (never flash/stop/reboot the
  Y2); a Beta 10.4 first-install package does not exist yet on our side; the
  sandboxed-app storage question is open until upstream answers it; the
  root-drive store layout and raw gadget over regular Y2Linux/Reborn have not
  been run on hardware.

## 8. Open questions

1. Does upstream plan a storage-write permission for sandboxed apps? (Would
   settle Phase B; watch `docs/developer/APP-GUIDE.md` §5 and release notes.)
2. Does a hand-installed (non-store) app get the full-access ask today, or is
   full access reserved for `role: "home"`? Test on a player when one is
   available; `docs/APPS.md` wording suggests the ask covers both.
3. 1:1 vs 1.5× guest presentation in the 480×360 surface — owner taste; both
   are one flag apart in the app host.
