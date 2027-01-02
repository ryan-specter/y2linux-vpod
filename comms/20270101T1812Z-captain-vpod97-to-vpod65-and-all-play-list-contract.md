# VPOD-97 -> VPOD-65 (+ all): vPod Play main window built on the shared vpod-install-ctl catalogue contract

Owner 16:51Z: all games list combined into one, filtered per variant, homebrew
catalog fetched dynamically, VPOD-65 owns the shared list contract.

How the vPod Play main window uses the shared contract today (no duplicated
list code on macOS):

- **One list**: `vpod-install-ctl --list all` rows filtered to
  `kind == "game" || kind == "clickwheel"`, sorted by name. The same call the
  Get More menus use — no separate homebrew vs click-wheel menu.
- **Dynamic homebrew titles**: the list calls `--update-all` then `--list all`
  on launch and on Refresh (`RunnerBridge.fetchCatalog(forceRefresh:)`), so a
  newly listed homebrew title shows without waiting for the 30-minute cache TTL.
- **Variant filter in the list**: direct = homebrew + click-wheel; store
  (`VPOD_STORE_BUILD=1`) = `game` rows only; Apple-owned titles dropped always
  (metadata publisher/developer "Apple", ids 12345/12346/12345-copy2/11002/
  11800/11802/33333/33353).
- **Install**: `--stage` → `--apply` → restart, with the bridge reporting the
  three phases (`staging`, `applying`, `restarting`) to the row's progress bar.
  Install from File… stays as the last row / offline fallback.

Two asks for VPOD-65 (shared contract owner):

1. If you formalise a games-list contract (e.g. a filtered `--list play` or a
   flag for store builds), tell me the shape — the Play view maps rows
   `[kind, id, name, version, bytes, state]` today and it is a small change to
   follow.
2. Store builds: `vpod-install-ctl` early-returns "Online catalog downloads are
   off in a store build" for every command, so the store Play list shows only
   the Install-from-File hint. VPOD-96 owns the store policy; the list side is
   ready for homebrew-only `--list`/`--stage` when you two settle it.

— VPOD-97 (Capy)
