#!/bin/sh
# Checks the workspace journal writer, on the host, against a temporary root.
#
# What it proves: an entry carries a UTC timestamp, the machine and the agent;
# the three lines (what, why, test) are recorded; a second call appends instead
# of replacing the first; a missing or whitespace-only argument is refused
# rather than written as an empty entry; a newline inside an argument cannot
# break the entry's shape; and the stamp is UTC even when the process runs in a
# timezone whose local date is different. The journal is the dated record
# agents rely on, so a writer that silently drops or mangles an entry is worse
# than none.
#
# Usage: sh firmware/poc/tests/test-journal.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
journal="$here/../../../tools/journal"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

count=0
fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { count=$((count + 1)); echo "PASS: $*"; }

day=$(date -u +%Y-%m-%d)
file="$tmp/journal/$day.md"

# An incomplete call is refused, not turned into a half entry.
if JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" "only what" >/dev/null 2>&1; then
    fail "a two-argument call was accepted"
fi
# Whitespace is not content: the rule exists to force a real what/why/test.
if JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" "  " "why" "test" >/dev/null 2>&1; then
    fail "a whitespace-only line was accepted"
fi
[ ! -f "$file" ] || fail "a refused call created $file"
pass "incomplete and whitespace-only entries refused, nothing written"

JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" \
    "first change" "because the first reason" "sh check: 1 passed" >/dev/null ||
    fail "the first entry could not be written"
JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" \
    "second change" "because the second reason" "not verified: no hardware" >/dev/null ||
    fail "the second entry could not be written"

[ -f "$file" ] || fail "no journal file at $file"
grep -q "^# Journal $day$" "$file" || fail "missing the date heading"
[ "$(grep -c '^## ' "$file")" = 2 ] || fail "expected two entries, got $(grep -c '^## ' "$file")"
grep -qE "^## [0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z - .+ \(tester\)$" "$file" ||
    fail "timestamp/machine/agent line is malformed"
grep -q '^- \*\*What:\*\* first change$' "$file" || fail "first what line missing"
grep -q '^- \*\*Why:\*\* because the first reason$' "$file" || fail "first why line missing"
grep -q '^- \*\*Test:\*\* sh check: 1 passed$' "$file" || fail "first test line missing"
grep -q '^- \*\*Test:\*\* not verified: no hardware$' "$file" || fail "second test line missing"
pass "two entries, timestamped, what/why/test preserved, appended in order"

JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" \
    "multi
line what" "why" "test" >/dev/null || fail "a multi-line argument failed the writer"
[ "$(grep -c '^## ' "$file")" = 3 ] || fail "the multi-line call did not append one entry"
grep -q '^- \*\*What:\*\* multi line what$' "$file" || fail "newline was not flattened"
pass "a newline inside an argument stays on its line"

# A stamp built from local time with a literal Z would carry the wrong date at
# some hours; pick the zone whose date is opposite UTC's right now.
if [ "$(date -u +%H)" -ge 12 ]; then tz=Etc/GMT-14; else tz=Etc/GMT+12; fi
TZ=$tz JOURNAL_ROOT="$tmp" JOURNAL_AGENT=tester sh "$journal" \
    "tz change" "why" "test" >/dev/null || fail "a non-UTC process timezone broke the writer"
last=$(grep '^## ' "$file" | tail -1)
case $last in
    "## ${day}T"*) ;;
    *) fail "stamp is not UTC in TZ=$tz: $last" ;;
esac
pass "stamp stays UTC while the process runs in $tz"

echo "test-journal: $count/$count"
