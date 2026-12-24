#!/bin/sh
# Checks podium-ssh: password login always exists, and root and ROOT share
# the same password hash after set, randomise and ensure (with an owner key).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

mkdir -p "$tmp/data" "$tmp/run" "$tmp/bin"
cat > "$tmp/bin/mkpasswd" <<'EOF'
#!/bin/sh
# deterministic SHA-512 crypt-like hash: password is the last argument
printf '$6$test$%s\n' "$3"
EOF
cat > "$tmp/bin/chown" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod 755 "$tmp/bin/mkpasswd" "$tmp/bin/chown"
cat > "$tmp/bin/flags" <<EOF
#!/bin/sh
echo "\$*" >> "$tmp/flags.log"
EOF
chmod 755 "$tmp/bin/flags"
printf 'root:x:0:0:root:/root:/bin/sh\nROOT:x:0:0:ROOT:/root:/bin/sh\n' > "$tmp/passwd"
printf 'root:old:0:0:99999:7:::\nROOT:other:0:0:99999:7:::\n' > "$tmp/shadow"

run_ssh() {
    PATH="$tmp/bin:$PATH" PODIUM_SSH_DATA="$tmp/data" PODIUM_SHADOW="$tmp/shadow" \
    PODIUM_PASSWD="$tmp/passwd" PODIUM_FLAGS_TOOL="$tmp/bin/flags" \
    PODIUM_RUN="$tmp/run" PODIUM_SSH_LOG="$tmp/ssh.log" \
        sh "$here/../podium-ssh" "$@"
}
hashes() {
    sed -n 's/^root:\([^:]*\):.*/\1/p' "$tmp/shadow"
    sed -n 's/^ROOT:\([^:]*\):.*/\1/p' "$tmp/shadow"
}

run_ssh set ROOT secret123 >/dev/null
[ "$(hashes | sort -u)" = '$6$test$secret123' ] || fail "set ROOT did not update root and ROOT"
grep -qx 'user=ROOT' "$tmp/data/podium-credentials" || fail "stored user changed"
grep -qx 'password=secret123' "$tmp/data/podium-credentials" || fail "stored password changed"
[ -e "$tmp/data/password-auth" ] || fail "password auth was not enabled"
grep -q '^apply$' "$tmp/flags.log" || fail "flags apply was not called"
pass "set ROOT applies one password to root and ROOT"

run_ssh set root anotherpass >/dev/null
[ "$(hashes | sort -u)" = '$6$test$anotherpass' ] || fail "set root did not update both accounts"
pass "set root applies to both spellings"

# A rootfs update resets shadow; ensure (even with an owner key present) must
# put the stored password back on both accounts and enable password auth.
mkdir -p "$tmp/data/authorized_keys.d"
: > "$tmp/data/authorized_keys.d/authorized_keys"
printf 'root:old:0:0:99999:7:::\nROOT:other:0:0:99999:7:::\n' > "$tmp/shadow"
rm -f "$tmp/data/password-auth"
run_ssh ensure
[ "$(hashes | sort -u)" = '$6$test$anotherpass' ] || fail "ensure did not reapply both accounts"
[ -e "$tmp/data/password-auth" ] || fail "ensure did not enable password auth"
pass "ensure restores both accounts with an owner key"

# No stored credential and an owner key present: ensure still makes a password.
rm -f "$tmp/data/podium-credentials"
printf 'root:old:0:0:99999:7:::\nROOT:other:0:0:99999:7:::\n' > "$tmp/shadow"
run_ssh ensure
[ -s "$tmp/data/podium-credentials" ] || fail "ensure made no password with an owner key"
pw=$(sed -n 's/^password=//p' "$tmp/data/podium-credentials")
[ -n "$pw" ] || fail "ensure stored an empty password"
[ "$(hashes | sort -u)" = "\$6\$test\$$pw" ] || fail "new password not applied to both accounts"
run_ssh menu | grep -q "^Password: $pw\$" || fail "menu does not show the password"
pass "ensure and menu always provide a password login"

# The page says why the login cannot be used now: SSH switched off, or held
# down while a firmware runs; it says nothing when SSH is reachable.
flags_status() {
    printf '#!/bin/sh\n[ "$1" = status ] && printf "%%s\\n" %s\nexit 0\n' "$*" > "$tmp/bin/flags"
}
flags_status ssh_on=no ssh_no=yes guest=stopped wifi_ssh_guest=no
run_ssh menu | grep -q "^SSH is off. Turn it on in Settings > Remote Access.$" || fail "menu hides that SSH is off"
flags_status ssh_on=no ssh_no=no guest=running wifi_ssh_guest=no
run_ssh menu | grep -q "^Off while the iPod runs. Change it in Settings > Remote Access.$" || fail "menu hides the guest hold"
flags_status ssh_on=no ssh_no=no guest=running wifi_ssh_guest=yes
[ "$(run_ssh menu | grep -c "^SSH is off\|^Off while")" = 0 ] || fail "menu warns while SSH is reachable"
flags_status ssh_on=yes ssh_no=yes guest=running wifi_ssh_guest=no
[ "$(run_ssh menu | grep -c "^SSH is off\|^Off while")" = 0 ] || fail "menu warns under the ssh_on override"
pass "menu names the switch when SSH is not reachable"
