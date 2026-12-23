# t58u Credits: conduit patch, not applied

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Mac 22:30Z. Worker 0f66360d still owns Get More and `firmware/poc/podium-conduit.c`.
This note is the conduit change. Do not apply it while that worker's jsonl still
ends on a tool call. Do not sweep Get More hunks.

## Already landed (not conduit)

- Live CSV cached in `licenses/donors.csv`.
- `tools/gen-credits-data` filters inbound names and refuses a donated-to line
  with no outbound CSV row.
- `licenses/donated-projects.txt` and the three generated headers list the
  seven proven outbound names.
- `firmware/poc/tests/test-credits-filter.py` PASS.
- Evidence: `docs/evidence/2026-12-23-credits/`.

`credits_refresh_async` stays as it is: it still fetches
`https://innioasis.app/donors.csv` into `/data/podium/donors.csv`.

## Why conduit still has to change

`credits_build` prefers the cached CSV through `credits_read_csv`
(`firmware/poc/podium-conduit.c` around the CREDITS_CACHE read). The current
reader copies every Name field. Colima fixture:

```
old_csv: Supporter, Ada, innioasis, Leska, Ada, Supporter, Y1
```

Until this patch lands, a refreshed cache still shows outbound names,
Innioasis, Y1 and duplicate people. The compiled-in fallback is already filtered.

## Exact `credits_read_csv` replacement

Keep the BOM and `Name,` header checks. Replace the body so it:

1. Reads Name, Amount, Date.
2. Drops Amount < 0.
3. Drops Innioasis / Y1 (case insensitive; Innioasis prefix).
4. Keeps every `Supporter`, `Someone`, `Anonymous`, `Anon`.
5. Keeps the first remaining named person after a newest-first date sort
   (`DD/MM/YYYY`; missing date sorts last).
6. Writes at most `cap` names, 47 chars.

Suggested C, same file, same `static` helpers next to the current reader:

```c
static int credits_csv_field(char **pp, char *out, size_t cap)
{
    char *p = *pp;
    size_t k = 0;
    if (*p == '"') {
        p++;
        while (*p && *p != '\r' && *p != '\n') {
            if (*p == '"') {
                if (p[1] == '"') {
                    if (k + 1 < cap)
                        out[k++] = '"';
                    p += 2;
                    continue;
                }
                p++;
                break;
            }
            if (k + 1 < cap)
                out[k++] = *p;
            p++;
        }
    } else {
        while (*p && *p != ',' && *p != '\r' && *p != '\n') {
            if (k + 1 < cap)
                out[k++] = *p;
            p++;
        }
    }
    out[k] = 0;
    if (*p == ',')
        p++;
    *pp = p;
    return 1;
}

static int credits_folded_eq(const char *a, const char *b)
{
    return strcasecmp(a, b) == 0;
}

static int credits_anonymous(const char *name)
{
    return credits_folded_eq(name, "Supporter") ||
           credits_folded_eq(name, "Anonymous") ||
           credits_folded_eq(name, "Anon") ||
           credits_folded_eq(name, "Someone");
}

static int credits_self(const char *name)
{
    return credits_folded_eq(name, "Innioasis") ||
           credits_folded_eq(name, "Y1") ||
           strncasecmp(name, "innioasis", 9) == 0;
}

static int credits_date_key(const char *d)
{
    int day = 0, month = 0, year = 0;
    if (sscanf(d, "%d/%d/%d", &day, &month, &year) != 3)
        return 0;
    if (year < 100)
        year += 2000;
    return year * 10000 + month * 100 + day;
}

struct credits_row {
    char name[48];
    int date;
};

static int credits_row_newer(const void *a, const void *b)
{
    const struct credits_row *ra = a, *rb = b;
    return rb->date - ra->date;
}

static int credits_read_csv(const char *path, char names[][48], int cap)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char line[512];
    struct credits_row rows[220];
    int n = 0, first = 1, saw_header = 0;
    while (n < 220 && fgets(line, sizeof line, f)) {
        char *p = line;
        if (first && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF)
            p += 3;
        first = 0;
        if (p[0] == '\r' || p[0] == '\n' || p[0] == 0)
            continue;
        char name[48] = "", amount[24] = "", date[16] = "";
        credits_csv_field(&p, name, sizeof name);
        credits_csv_field(&p, amount, sizeof amount);
        credits_csv_field(&p, date, sizeof date);
        if (!name[0])
            continue;
        if (!saw_header) {
            if (strcmp(name, "Name")) {
                fclose(f);
                return 0;
            }
            saw_header = 1;
            continue;
        }
        if (!strcmp(name, "Name"))
            continue;
        if (amount[0] == '-')
            continue;
        if (credits_self(name))
            continue;
        snprintf(rows[n].name, sizeof rows[n].name, "%s", name);
        rows[n].date = credits_date_key(date);
        n++;
    }
    fclose(f);
    qsort(rows, (size_t)n, sizeof rows[0], credits_row_newer);
    int out = 0;
    for (int i = 0; i < n && out < cap; i++) {
        if (!credits_anonymous(rows[i].name)) {
            int dup = 0;
            for (int j = 0; j < out; j++) {
                if (credits_folded_eq(names[j], rows[i].name)) {
                    dup = 1;
                    break;
                }
            }
            if (dup)
                continue;
        }
        snprintf(names[out], 48, "%s", rows[i].name);
        out++;
    }
    return out;
}
```

`credits_build` needs no other change: it already prints `CREDITS_PROJECTS`
and then the names from this reader. After the patch,
`firmware/poc/tests/test-credits.sh` must print `test-credits: PASS`. Today
Colima fails with `csv returned 8: Supporter | Ada | innioasis | Leska`.

Need `#include <strings.h>` if `strcasecmp` is not already visible. The file
already includes `<strings.h>`. `qsort` is in `<stdlib.h>`.

Y2 GUI: built, not verified.
