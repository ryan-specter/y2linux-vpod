#!/bin/sh
# Host check of the guest restart/stop notice copy (docs/GUEST-RESTART-NOTICES.md):
# VpodNotice wording, typechecked and asserted. Runs on macOS without an iOS SDK.
set -eu

DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC="$DIR/VpodIOS"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

swiftc -warnings-as-errors -typecheck "$SRC/VpodNotices.swift"

cat >"$TMP/main.swift" <<'EOF'
import Foundation

func check(_ ok: Bool, _ what: String) {
    if !ok { fputs("FAIL \(what)\n", stderr); exit(1) }
}

check(VpodNotice.importing(count: 3) == "Copying 3 songs…", "importing line counts songs")
check(VpodNotice.importing(count: 1) == "Copying 1 song…", "importing line is singular for one")
check(VpodNotice.importRestart == "vPod will restart to add the imported songs to your library.",
      "import restart announce says what happens next")
check(VpodNotice.firmwareRestart(name: "reprise.bin") == "vPod will restart to run reprise.bin.",
      "firmware restart announce names the firmware")

let all = [VpodNotice.importing(count: 2), VpodNotice.importRestart,
           VpodNotice.firmwareRestart(name: "x.bin")].joined(separator: " ").lowercased()
for word in ["staged", "apply", "daemon", "mtools", "commit"] {
    check(!all.contains(word), "copy avoids the plumbing word '\(word)'")
}

print("notice-self-test: PASS")
EOF
swiftc -warnings-as-errors "$SRC/VpodNotices.swift" "$TMP/main.swift" -o "$TMP/notice-test" 2>/dev/null
"$TMP/notice-test"
