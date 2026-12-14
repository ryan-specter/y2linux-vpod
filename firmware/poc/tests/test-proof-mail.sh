#!/bin/sh
# Checks the proof-email sender on the host, without a network or a credential.
#
# What it proves: a message with no attachment, a missing file, an empty file,
# more than 15 MiB of attachments, no evidence directory or no Next: line is
# refused and writes nothing; a dry run with an image and a recording writes
# both proof.eml and proof.txt, the subject starts with [vPod] and the area,
# and the message carries one part per attachment. The point of the rule is
# that proof travels with the email, so a sender that accepts a bare claim is
# worse than none.
#
# Usage: sh firmware/poc/tests/test-proof-mail.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tool="$here/../../../tools/proof-mail"
[ -f "$tool" ] || { echo "test-proof-mail: no $tool" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

count=0
fail() { echo "test-proof-mail: FAIL: $*" >&2; exit 1; }
pass() { count=$((count + 1)); echo "PASS: $*"; }

ev="$tmp/evidence"
mkdir -p "$ev"
# A real 1x1 PNG, so the test exercises the same MIME guess a panel frame gets.
printf 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==' |
    base64 -d >"$ev/shot.png" 2>/dev/null || printf 'png' >"$ev/shot.png"
printf 'fake recording for the MIME test\n' >"$ev/clip.m4a"

# One place for the required fields, so a refusal test cannot pass because it
# also omitted something else. Extra arguments are appended.
run_common() {
    "$tool" --area fm --claim "the Radio menu plays 98.5 MHz" \
        --evidence "$ev" --observed "Radio row present" \
        --not-observed "RDS text" \
        --next "email the FM gate to the owner" "$@"
}

# 1. No attachment: the proof is the point, so this must not produce a message.
if run_common >/dev/null 2>"$tmp/err"; then
    fail "a message with no attachment was accepted"
fi
[ ! -f "$ev/proof.eml" ] || fail "the refused message wrote proof.eml"
pass "no attachment is refused, nothing written"

# 2. A missing file is not an attachment.
if run_common --attach "$ev/absent.png" >/dev/null 2>&1; then
    fail "a missing attachment was accepted"
fi
pass "a missing attachment is refused"

# 3. An empty file is not proof either.
: >"$ev/empty.png"
if run_common --attach "$ev/empty.png" >/dev/null 2>&1; then
    fail "an empty attachment was accepted"
fi
pass "an empty attachment is refused"

# 4. The size cap keeps the message deliverable.
dd if=/dev/zero of="$ev/big.bin" bs=1048576 count=20 >/dev/null 2>&1
if run_common --attach "$ev/big.bin" >/dev/null 2>"$tmp/err"; then
    fail "a 20 MiB message was accepted"
fi
grep -q "15 MiB" "$tmp/err" || fail "the size refusal did not name the cap"
pass "an over-size message is refused, and says why"

# 5. The evidence folder must exist, because the message is filed there.
if "$tool" --area fm --claim "x" --evidence "$tmp/absent-dir" \
        --attach "$ev/shot.png" --observed "y" --next "z" >/dev/null 2>&1; then
    fail "a missing evidence directory was accepted"
fi
pass "a missing evidence directory is refused"

# 6. No Next: line means the loop stops.
if "$tool" --area fm --claim "x" --evidence "$ev" --attach "$ev/shot.png" \
        >/dev/null 2>&1; then
    fail "a message without --next was accepted"
fi
pass "a missing Next: line is refused"

# 7. The dry run writes the message and both parts, with no credential.
run_common --attach "$ev/shot.png" --attach "$ev/clip.m4a" --dry-run \
    >"$tmp/out" 2>"$tmp/err" || {
        sed 's/^/  /' "$tmp/err" >&2
        fail "the dry run failed"
    }
[ -f "$ev/proof.eml" ] || fail "no proof.eml"
[ -f "$ev/proof.txt" ] || fail "no proof.txt"
grep -q "Subject: \[vPod\] fm: the Radio menu plays 98.5 MHz - " "$ev/proof.eml" ||
    fail "the subject does not carry [vPod], the area and the claim"
grep -q "multipart/mixed" "$ev/proof.eml" || fail "the message is not multipart"
grep -q 'filename="shot.png"' "$ev/proof.eml" || fail "shot.png is not attached"
grep -q 'filename="clip.m4a"' "$ev/proof.eml" || fail "clip.m4a is not attached"
grep -q "^Next: email the FM gate to the owner" "$ev/proof.txt" || fail "no Next: line in the body"
grep -q "^not observed" "$ev/proof.txt" || fail "the body hides what was not checked"
pass "the dry run writes proof.eml and proof.txt with both proof files attached"

# 8. A real send without a credential is reported, never claimed.
rc=0
VPOD_PROOF_MAIL_PASS= VPOD_PROOF_MAIL_PASSFILE= "$tool" \
    --area fm --claim "x" --evidence "$ev" --attach "$ev/shot.png" \
    --observed "y" --next "z" >"$tmp/out" 2>"$tmp/err" || rc=$?
[ "$rc" -eq 3 ] || fail "a send with no credential exited $rc, not 3"
grep -q "^not sent: " "$tmp/out" || fail "the no-credential run did not say 'not sent'"
pass "a send with no credential prints 'not sent' and exits 3"

echo "test-proof-mail: ok ($count checks)"
