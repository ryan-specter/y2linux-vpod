#!/bin/sh
# test-credits: the compiled-in credits data (ko-fi link, donors, donated-to
# projects) and the donor CSV reader used for the cached/built-in list.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

printf '\357\273\277Name,Amount,Date,URL,Method,Message\r\n"Ada, Count",5,2026-01-01,,Ko-fi,hi\r\nGrace H,3,2026-01-02,,Ko-fi,\r\nLeska,-7.95,2026-01-03,,Boosty,\r\n\r\n' > "$tmp/donors.csv"
printf 'No header here\n' > "$tmp/plain.csv"

cat > "$tmp/t.c" <<'EOF'
#define main conduit_main
#include "podium-conduit.c"
#undef main
#include <assert.h>

int main(int argc, char **argv)
{
    char names[6][48];
    int n = credits_read_csv(argv[1], names, 6);
    if (n != 3 || strcmp(names[0], "Ada, Count") || strcmp(names[1], "Grace H") ||
        strcmp(names[2], "Leska")) {
        fprintf(stderr, "csv returned %d: %s | %s | %s\n", n, names[0], names[1], names[2]);
        return 1;
    }
    if (credits_read_csv(argv[2], names, 6) != 0) {
        fprintf(stderr, "csv accepted a file without the Name header\n");
        return 1;
    }
    if (credits_read_csv("/nonexistent/donors.csv", names, 6) != 0)
        return 1;
    if (strcmp(CREDITS_STATIC[0], "Support us at ko-fi.com/teamslide") ||
        CREDITS_DONOR_COUNT < 140 || CREDITS_PROJECTS_COUNT != 8) {
        fprintf(stderr, "credits header wrong: %d donors, %d projects\n",
                CREDITS_DONOR_COUNT, CREDITS_PROJECTS_COUNT);
        return 1;
    }
    if (strcmp(CREDITS_PROJECTS[0], "Rockbox") ||
        strcmp(CREDITS_PROJECTS[CREDITS_PROJECTS_COUNT - 1], "nugget-y1"))
        return 1;
    if (strcmp(CREDITS_DONORS[0], "Supporter") || CREDITS_DONORS[1][0] == 0)
        return 1;
    (void)argc;
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" -I"$poc/../runner" \
    -o "$tmp/t" "$tmp/t.c" -lm -lpthread || fail "credits harness does not build"
"$tmp/t" "$tmp/donors.csv" "$tmp/plain.csv" || fail "credits checks failed"
echo "test-credits: PASS"
