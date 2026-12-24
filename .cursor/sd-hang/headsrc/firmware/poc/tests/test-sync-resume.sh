#!/bin/sh
# The host screen-lock guard must stop a sync before the device check.
set -eu
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat >"$tmp/uname" <<'EOF'
#!/bin/sh
echo Darwin
EOF
cat >"$tmp/ioreg" <<'EOF'
#!/bin/sh
echo ' "CGSSessionScreenIsLocked"=Yes'
EOF
chmod 755 "$tmp/uname" "$tmp/ioreg"

out=$(PATH="$tmp:$PATH" "$root/tools/sync-resume" --check)
printf '%s\n' "$out" | grep -q 'SYNC_BLOCKED screen-locked'
printf '%s\n' "$out" | grep -q 'unlock the Mac first'
echo "test-sync-resume: PASS"
