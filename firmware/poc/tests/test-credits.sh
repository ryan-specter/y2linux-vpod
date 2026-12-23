#!/bin/sh
# test-credits: the compiled-in credits data (ko-fi link, donors, donated-to
# projects) and the donor CSV reader used for the cached/built-in list.
# The fixture has a negative row, innioasis, a duplicate name and Supporter.
# The old Name-only reader kept all seven names; this check requires the new list.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

printf '\357\273\277Name,Amount,Date,URL,Method,Message\r\nSupporter,1,06/01/2026,,Ko-fi,\r\nAda,2,02/01/2026,,Ko-fi,\r\ninnioasis,3,04/01/2026,,PayPal,\r\nLeska,-7,05/01/2026,,Boosty,\r\nAda,4,01/01/2026,,Ko-fi,\r\nSupporter,5,03/01/2026,,Ko-fi,\r\nY1,6,07/01/2026,,PayPal,\r\n"Quoted, Name",8,08/01/2026,,Ko-fi,\r\n\r\n' > "$tmp/donors.csv"
printf 'No header here\n' > "$tmp/plain.csv"

cat > "$tmp/t.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>

int main(int argc, char **argv)
{
    char names[8][48];
    int n = credits_read_csv(argv[1], names, 8);
    /* Newest first: Quoted Name 08/01, Supporters 06/01 and 03/01, Ada 02/01. */
    if (n != 4 || strcmp(names[0], "Quoted, Name") || strcmp(names[1], "Supporter") ||
        strcmp(names[2], "Supporter") || strcmp(names[3], "Ada")) {
        fprintf(stderr, "csv returned %d: %s | %s | %s | %s\n", n,
                n > 0 ? names[0] : "", n > 1 ? names[1] : "",
                n > 2 ? names[2] : "", n > 3 ? names[3] : "");
        return 1;
    }
    if (credits_read_csv(argv[2], names, 8) != 0) {
        fprintf(stderr, "csv accepted a file without the Name header\n");
        return 1;
    }
    if (credits_read_csv("/nonexistent/donors.csv", names, 8) != 0)
        return 1;
    if (strcmp(CREDITS_STATIC[0], "Support us at ko-fi.com/teamslide") ||
        CREDITS_DONOR_COUNT < 100 || CREDITS_PROJECTS_COUNT != 7) {
        fprintf(stderr, "credits header wrong: %d donors, %d projects\n",
                CREDITS_DONOR_COUNT, CREDITS_PROJECTS_COUNT);
        return 1;
    }
    if (strcmp(CREDITS_PROJECTS[0], "Leska (Better-Y dev)") ||
        strcmp(CREDITS_PROJECTS[CREDITS_PROJECTS_COUNT - 1], "Independent web developer Sipped"))
        return 1;
    if (strcmp(CREDITS_DONORS[0], "Clemens B") || CREDITS_DONORS[1][0] == 0)
        return 1;
    (void)argc;
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/t" "$tmp/t.c" -lm -lpthread || fail "credits harness does not build"
"$tmp/t" "$tmp/donors.csv" "$tmp/plain.csv" || fail "credits checks failed"
echo "test-credits: PASS"
