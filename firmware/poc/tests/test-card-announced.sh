#!/bin/sh
# Host test for the conduit's known-card record (podium-conduit.c
# card_announced / card_mark_announced): "Setup found" is shown only for a
# microSD card the player has not met. The record is one line, the card's SD
# CID, in /data/podium/card-announced.
#
# Checks: no record means "not met"; the recorded CID is "met" and any other
# CID is not; an empty record matches nothing; and with no card (no CID) the
# marker writes nothing. Runs on Linux as root in a throwaway container,
# because the record's path is the player's own (/data/podium).
#
# Usage: docker run --rm -v "$PWD":/w -w /w vpod-arm:latest \
#            sh firmware/poc/tests/test-card-announced.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }

[ "$(id -u)" = 0 ] || fail "run as root in a container: the record lives in /data/podium"
[ ! -e /data/podium/card-announced ] || fail "a record already exists; this is not a throwaway system"

cat > "$tmp/t.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>
static void put(const char *s)
{
    FILE *f = fopen(CARD_ANNOUNCED, "we");
    assert(f);
    fputs(s, f);
    fclose(f);
}
int main(void)
{
    assert(!card_announced("0353445355313647"));             /* no record */
    put("0353445355313647\n");
    assert(card_announced("0353445355313647"));               /* this card */
    assert(!card_announced("1b534d454231515430"));            /* another card */
    put("\n");
    assert(!card_announced(""));                              /* empty record */
    unlink(CARD_ANNOUNCED);
    card_mark_announced();                                    /* no card here */
    assert(access(CARD_ANNOUNCED, F_OK) != 0);
    assert(access(CARD_ANNOUNCED ".new", F_OK) != 0);
    puts("test-card-announced: PASS (no record, this card, another card, empty, no card)");
    return 0;
}
EOF
mkdir -p /data/podium
cc -O1 -w -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" -o "$tmp/t" "$tmp/t.c" -lm -lpthread ||
    fail "the conduit does not build on the host"
"$tmp/t"
rm -f /data/podium/card-announced
