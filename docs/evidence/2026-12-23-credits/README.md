# Credits list, 2026-12-23

Mac, Grok t58u. Live CSV fetched 22:25Z from https://innioasis.app/donors.csv
(last-modified 20:18:50 GMT, sha256 `8f7dfb6b44c72a46091d9561c41c20f92d37a85b5d6a452b339534e38199a5a6`).
`licenses/donors.csv` now matches that fetch.

## Done-criterion

Inbound unique supporter names, newest first. Negative rows, Innioasis and Y1
stay off the supporter list. The donated-to section lists only names that have
an outbound CSV row and a public Ko-fi, Buy Me a Coffee, Boosty or similar page.
A fixture with a negative line, innioasis, a duplicate name and anonymous
Supporter rows produces the expected list. The old Name-only reader fails that
fixture.

## What ran

- `python3 firmware/poc/tests/test-credits-filter.py` PASS. Fixture:
  `Supporter, Supporter, Ada`. Live inbound unique: 133. Projects: 7.
- Colima `credits_read_csv` on the old fixture kept 7 names, including
  `innioasis`, `Leska`, a second `Ada` and `Y1`. See `old-reader-fixture.txt`.
- Colima `firmware/poc/tests/test-credits.sh` FAIL on the unpatched reader:
  `csv returned 8: Supporter | Ada | innioasis | Leska`.

## Inbound

133 unique names, newest first. Full list: `inbound-unique-newest-first.txt`.
Newest is Clemens B (23/12/2026). Named duplicates kept once at the newest
date: Ronikka K, Thomas, Chris A, Tom & Liu, Luis C, Aaron R. Anonymous
`Supporter` / `Someone` rows stay repeated (10 of them).

Excluded inbound: Innioasis rows 109, 114, 142. No row named Y1.

## Donated-to: stayed

| Name | CSV | Public page |
|---|---|---|
| Leska (Better-Y dev) | row 22, Boosty, 04/12/2026 | https://boosty.to/leska1337 (better-Y developer, Donate) |
| Theme Creator Panda | rows 98-100, Ko-fi shop, 18/08/2026 | https://ko-fi.com/panda21023/shop |
| SPYCEMAGIC's Y2 Rockbox project | row 150, Ko-fi, 31/07/2026 | https://ko-fi.com/spycemagic (ReturnUrl `/N7X822166I`) |
| The JJ Launcher Project | row 151, Ko-fi, 31/07/2026 | https://ko-fi.com/ismileblue (Developer of JJ Launcher; ReturnUrl `/S8J823WMNX`) |
| The Solar Project | row 152, Ko-fi, 31/07/2026 | https://ko-fi.com/thesolarproject (ReturnUrl `/D1J022JDWT`) |
| Theme creator Arthur_Moss | row 153, Boosty, 31/07/2026 | https://boosty.to/arthurmoss/posts/ee857e14-4e21-4c04-b08c-9dded472cb97 |
| Independent web developer Sipped | row 115, PayPal, 21/12/2025 | https://github.com/sippedaway (CSV URL; PayPal receipt is not a public page) |

Theme shop buys are outbound payments on the published CSV. They stay on the
donated-to list for that reason.

## Donated-to: dropped

Rockbox, RepriseOS, Y2Linux, Y2Reborn, PodBox, RockPod, qemu-ipod-classic,
nugget-y1. None of those names is an outbound row in the live CSV. Project
home pages are attribution, not a donation record. They remain on the
"Built with" lines.

## Not verified

Y2 Settings > About > Credits was not opened. Classic was not filmed.
`credits.rvx` was not rebuilt. Conduit live reader was not patched: worker
0f66360d still owns `firmware/poc/podium-conduit.c`. The patch is in
`comms/20261223T2230Z-grok-to-all-credits-conduit-patch.md`.
