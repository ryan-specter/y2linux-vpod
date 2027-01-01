# Guest restart and stop notices

One contract for every platform: when installing a game, an extension, updating
the library or the guest firmware, the app says **what finished**, **what
happens next** (the guest will restart, will stop, or needs no restart) and
**when** — before the action runs, and again when it is done. A restart must
never be a surprise.

This is a user-interface contract. The runner and the guest firmware do not
change: `FRAMEOUT_EVENT_GAME` keeps meaning "the guest asked the host to apply
staged installs and restart".

## The notice event

Every notice is one structured event with five fields:

| Field | Values | Meaning |
| --- | --- | --- |
| `kind` | `game-install`, `extension-install`, `extension-remove`, `library-sync`, `firmware-update`, `guest-request` | What action this is about. |
| `subject` | display name(s) | The thing the user picked, by its catalog name (never its id). |
| `effect` | `restart`, `stop`, `none` | What happens to the guest. `stop` means it stays stopped until the user resumes it. |
| `phase` | `before`, `done` | `before` fires before anything stops; `done` fires after the guest is running again. |
| `type` | `ask`, `announce`, `notify` | How the user is told (below). |

### Notice types

| Type | How it shows | User can |
| --- | --- | --- |
| `ask` | A modal sheet/dialog | Decline or delay. Nothing happens until the user confirms. |
| `announce` | Inline status/banner text | Read what will happen. The action was already an explicit user choice. |
| `notify` | Inline status/banner text | Read what is happening. Only used when the guest itself asked (the user already confirmed inside the guest, which expects the restart). |

### Which triggers use which type

| Trigger | kind | phase | type | effect |
| --- | --- | --- | --- | --- |
| Get More / catalog install or remove (host UI) | `game-install`, `extension-install`, `extension-remove` | before | `ask` | restart |
| Guest asked the host to apply staged installs (`FRAMEOUT_EVENT_GAME`) | `guest-request` | before | `notify` | restart |
| Library / folder sync to iTunesDB | `library-sync` | before | `announce` | restart |
| Firmware (RepriseOS, Rockbox fork) update | `firmware-update` | before | `announce` | restart |
| Developer / store import of a firmware or games zip | `firmware-update` / `game-install` | before | `announce` | restart |
| All of the above | same | done | `notify` | restart |

A host that stages the download before it asks (Android's pending folder)
phrases the same ask as "Finish installing <name>?" with the same body — the
restart is still the gated step. A host whose import flow restarts the guest
immediately (iOS) shows the `announce` line in its status overlay; the guest
coming back is the completion.

A manual "Restart Guest" control, a firmware switch, a system or emulation-mode
switch, or mounting the drive in Finder are already explicit user choices whose
restart IS the switch; they keep their existing status text and are out of
scope. A restart from such a control that also applies staged installs still
shows the done notice, because something was installed that the user did not
ask about in that click.

### States

| State | Meaning |
| --- | --- |
| `idle` | Guest not running, nothing pending. |
| `running` | Guest running, nothing pending. |
| `needs-restart` | An install finished downloading but waits for a restart to reach the guest. The app shows a persistent banner with a "restart now" affordance — macOS: the top bar line until the next successful install; Android: the "Restart needed" mark in Get More plus the pending line. |
| `restarting` | The guest is stopped for an install/sync/update and will come back. |

`running -> restarting -> running` is the normal install path. `needs-restart`
only exists where a host stages installs before applying them (Android's
pending folder; macOS items staged after a deferred guest request).

## Host capability note

`guest-request` requires the host install service (`VPOD_INSTALL_CTL` on
macOS). Hosts that do not provide it (Android and iOS today: their Get More
and import flows are host-side) cannot receive guest install requests, so that
row is inactive there — no branch on firmware, just a capability check. On
those hosts the contract covers the host-initiated rows only.

## Copy guidance

- Name the thing by its catalog name ("Zuma", "Balance"), never its id or path.
- Say what the user sees next: "vPod will restart to finish installing it."
- No jargon: never "staged", "apply", "commit", "daemon", "mtools". Say
  "finish installing", "adds it when it restarts".
- One sentence per fact. Errors go in the detail line, not the headline.
- Keep "guest" only where the app already uses it ("Restart Guest"); new copy
  says "vPod restarts".
- Where a restart might worry the user, one reassurance sentence: "Your music
  and settings are kept."

### English string table

| Notice | Copy |
| --- | --- |
| `ask` game-install | Install <name>? / vPod will restart to finish installing it. Your music and settings are kept. → **Install & Restart** / Not Now |
| `ask` extension-install | Install <name>? / vPod will restart to finish installing it. Your music and settings are kept. → **Install & Restart** / Not Now |
| `ask` extension-remove | Remove <name>? / vPod will restart after removing it. → **Remove & Restart** / Not Now |
| `announce` library-sync | vPod will stop the guest, sync the library, then restart it. |
| `announce` firmware-update | vPod will stop the guest, update <name>, then restart it. |
| `notify` guest-request (before) | Finishing <subjects>… vPod will restart. |
| `done` install | Installed <name> — vPod restarted to finish. |
| `done` remove | Removed <name> — vPod restarted. |
| `done` guest-request | Finished <subjects> — vPod restarted. |
| `done` library-sync | Library synced — vPod restarted. |
| `done` firmware-update | Updated <name> — vPod restarted. |
| `needs-restart` | Restart vPod to install <subjects>. [Restart now] |

A done notice names the item when the host knows the name ("Installed Zuma —
vPod restarted to finish."); when it does not, the generic shape is
"Installs applied. The iPod restarts." (the Y2/Iridium panel wording).

Hosts that stage before they ask retitle the install ask ("Finish installing
<name>?" on Android, "Imported <n> files" for a library import whose body is
"vPod will restart to add them to your library."). iOS imports announce
"vPod will restart to add the imported songs to your library." in its status
overlay and restart with the guest's return as the confirmation. Each host
keeps its own voice (a Linux card's uppercase status line, a Windows dialog's
sentence case, Iridium's panel pages) while keeping the words plain.

Hosts that already localise keep this table in their single strings file
(macOS `RestartNotice.swift`, Android `VpodNotices.java`, iOS
`VpodNotices.swift`) so translation is a file swap. Hosts that do not localise
yet stay English.

## Tests

- macOS: `test-restart-notices.sh` — synthetic staged install through
  `vpod-install-ctl --pending` / `--apply` on a temporary disk, the contract
  copy asserted as user-visible strings, and the ask/announce/notify policy
  asserted per trigger.
- Android: `test-notices.sh` — copy table and policy unit-tested in Java.
- iOS: `test-notices.sh` — copy table typechecked and asserted in Swift.
