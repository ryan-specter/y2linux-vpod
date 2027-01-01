#!/bin/sh
# test-restart-notices.sh: the guest restart/stop notice contract on macOS
# (docs/GUEST-RESTART-NOTICES.md). Checks the copy table and the ask/announce/
# notify policy, then runs a synthetic staged install end to end with
# vpod-install-ctl --pending and --apply on a temporary folder-mode drive:
# offline, no guest, no network, writes only under a temporary directory.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-notice-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

src="$here/Sources/VpodMac"
cp "$here/test-restart-notices.swift" "$tmp/main.swift"
swiftc -suppress-warnings -swift-version 5 -framework Foundation \
    "$src/RestartNotice.swift" "$tmp/main.swift" -o "$tmp/test"
"$tmp/test"

# Synthetic staged install, the shape cmd_stage leaves behind (meta + payload).
export VPOD_DATA_DIR="$tmp/data"
export VPOD_STORE_BUILD=0
export VPOD_ROOT="$here/../.."
mkdir -p "$VPOD_DATA_DIR/staged" "$tmp/drive/Reprise/Extensions"
printf 'fake-rvx-payload' > "$VPOD_DATA_DIR/staged/balance.rvx"
printf '{"id":"balance","kind":"extension","action":"install","payload":"%s","name":"Balance"}\n' \
    "$VPOD_DATA_DIR/staged/balance.rvx" > "$VPOD_DATA_DIR/staged/balance.json"

pending=$("$here/vpod-install-ctl" --pending)
[ "$(printf '%s' "$pending" | head -1)" = "$(printf 'balance\textension\tinstall\tBalance')" ]
echo "ok   --pending names the staged install (id, kind, action, name)"

# An old meta without a name still lists, with an empty name column.
printf '{"id":"legacy","kind":"extension","action":"install"}\n' > "$VPOD_DATA_DIR/staged/legacy.json"
printf 'fake-rvx-payload' > "$VPOD_DATA_DIR/staged/legacy.rvx"
printf '{"id":"legacy","kind":"extension","action":"install","payload":"%s"}\n' \
    "$VPOD_DATA_DIR/staged/legacy.rvx" > "$VPOD_DATA_DIR/staged/legacy.json"
pending=$("$here/vpod-install-ctl" --pending)
printf '%s' "$pending" | grep -q "$(printf '^legacy\textension\tinstall\t')"
echo "ok   --pending lists a nameless pre-contract meta with an empty name"

applied=$("$here/vpod-install-ctl" --apply "$tmp/drive")
[ "$applied" = "$(printf 'ok\t2')" ]
[ -f "$tmp/drive/Reprise/Extensions/balance.rvx" ]
[ -f "$tmp/drive/Reprise/Extensions/legacy.rvx" ]
echo "ok   --apply installs both staged items into the folder-mode drive"

left=$("$here/vpod-install-ctl" --pending)
[ -z "$left" ]
echo "ok   --apply consumed the staged metas: nothing pending afterwards"

echo "restart-notice-install: PASS"
