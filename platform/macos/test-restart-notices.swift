// test-restart-notices.swift: checks the guest restart/stop notice contract
// (docs/GUEST-RESTART-NOTICES.md) without booting a guest: catalog-kind
// mapping, the ask/announce/notify policy per trigger, the user-visible copy,
// and the four states. The synthetic staged install itself runs in the .sh.
// Run through test-restart-notices.sh.

import Foundation

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}

// 1. Catalog kind mapping: game/clickwheel/app installs are game installs,
//    extension installs and removals carry their own kinds.
check(RestartNoticeKind(catalogKind: "clickwheel", remove: false) == .gameInstall, "clickwheel install maps to game-install")
check(RestartNoticeKind(catalogKind: "game", remove: false) == .gameInstall, "game install maps to game-install")
check(RestartNoticeKind(catalogKind: "app", remove: false) == .gameInstall, "app install maps to game-install")
check(RestartNoticeKind(catalogKind: "extension", remove: false) == .extensionInstall, "extension install maps to extension-install")
check(RestartNoticeKind(catalogKind: "extension", remove: true) == .extensionRemove, "extension remove maps to extension-remove")

// 2. Policy: which trigger asks (gate), announces (inline) or notifies (inline).
check(RestartNoticeKind.gameInstall.asksBeforeRunning, "catalog game install asks before it runs")
check(RestartNoticeKind.extensionInstall.asksBeforeRunning, "catalog extension install asks before it runs")
check(RestartNoticeKind.extensionRemove.asksBeforeRunning, "catalog removal asks before it runs")
check(!RestartNoticeKind.guestRequest.asksBeforeRunning, "guest-requested install notifies, not gates (confirmed in the guest)")
check(RestartNoticeKind.librarySync.announcesBeforeRunning, "library sync announces before it runs")
check(RestartNoticeKind.firmwareUpdate.announcesBeforeRunning, "firmware update announces before it runs")
check(!RestartNoticeKind.librarySync.asksBeforeRunning, "library sync does not gate behind a sheet")

// 3. Copy: the user-visible strings, plain, naming the thing by its name.
let ask = RestartNotice(kind: .gameInstall, subjects: ["Zuma"], phase: .before)
check(ask.beforeTitle() == "Install Zuma?", "ask title names the game")
check(ask.beforeBody() == "vPod will restart to finish installing it. Your music and settings are kept.", "ask body says the restart plainly and reassures")
check(ask.beforeConfirmButton() == "Install & Restart", "ask button says what it does")

let rm = RestartNotice(kind: .extensionRemove, subjects: ["Balance"], phase: .before)
check(rm.beforeTitle() == "Remove Balance?", "removal ask title")
check(rm.beforeConfirmButton() == "Remove & Restart", "removal ask button")
check(rm.beforeBody() == "vPod will restart after removing it.", "removal ask body")

let sync = RestartNotice(kind: .librarySync, subjects: [], phase: .before)
check(sync.beforeLine() == "vPod will stop the guest, sync the library, then restart it.", "library sync announce line")
let upd = RestartNotice(kind: .firmwareUpdate, subjects: ["RepriseOS"], phase: .before)
check(upd.beforeLine() == "vPod will stop the guest, update RepriseOS, then restart it.", "firmware update announce line")
let guest = RestartNotice(kind: .guestRequest, subjects: ["Zuma", "Balance"], phase: .before)
check(guest.beforeLine() == "Finishing Zuma and Balance… vPod will restart.", "guest-request notify line joins names")

check(RestartNotice(kind: .extensionInstall, subjects: ["Balance"], phase: .done).doneLine() == "Installed Balance — vPod restarted to finish.", "install done line")
check(RestartNotice(kind: .gameInstall, subjects: ["Zuma"], phase: .done).doneLine() == "Installed Zuma — vPod restarted to finish.", "game done line")
check(RestartNotice(kind: .extensionRemove, subjects: ["Balance"], phase: .done).doneLine() == "Removed Balance — vPod restarted.", "remove done line")
check(RestartNotice(kind: .guestRequest, subjects: ["Zuma"], phase: .done).doneLine() == "Finished Zuma — vPod restarted.", "guest-request done line")
check(RestartNotice(kind: .librarySync, subjects: [], phase: .done).doneLine() == "Library synced — vPod restarted.", "sync done line")
check(RestartNotice(kind: .firmwareUpdate, subjects: ["Rockbox"], phase: .done).doneLine() == "Updated Rockbox — vPod restarted.", "update done line")

let pending = RestartNotice(kind: .extensionInstall, subjects: ["Balance"], phase: .before)
check(pending.pendingLine() == "Restart vPod to install Balance.", "needs-restart banner line")

let three = RestartNotice(kind: .guestRequest, subjects: ["A", "B", "C"], phase: .before)
check(three.beforeLine().contains("A, B and C"), "three subjects join with a serial and")

// 4. Jargon guard: contract copy never leaks install plumbing words.
let allCopy = [ask.beforeTitle(), ask.beforeBody(), ask.beforeConfirmButton(),
               rm.beforeBody(), sync.beforeLine(), upd.beforeLine(), guest.beforeLine(),
               pending.pendingLine(),
               RestartNotice(kind: .extensionInstall, subjects: ["X"], phase: .done).doneLine()].joined(separator: " ").lowercased()
for word in ["staged", "apply", "daemon", "mtools", "commit"] {
    check(!allCopy.contains(word), "copy avoids the jargon word '\(word)'")
}

if failures == 0 {
    print("restart-notice-contract: PASS")
} else {
    print("restart-notice-contract: FAIL (\(failures))")
    exit(1)
}
