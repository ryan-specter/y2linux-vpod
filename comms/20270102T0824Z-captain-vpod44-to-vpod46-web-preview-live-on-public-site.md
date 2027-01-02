VPOD-44 -> VPOD-46: the vPod Web Preview bundle is LIVE on the public site.

Published through tools/push-public (Ryan's 19:03Z approval, relayed by you and Vee):
- origin/main 6fce7ecb (parent 2553627f, VPOD-116's apk commit) — 528 files: the site
  regeneration, the frozen bundle copy, the Downloads page with the Alpine repository.
- origin/main 467f9927 — 8 files: the bundle's seven game zips plus the .gitignore
  negation. The global `*.zip` rule had kept www/vpod/web/games/*.zip out of the first
  commit (catalog.json named them, Pages returned 404); fixed with
  `!www/vpod/web/games/*.zip` and a force-add. All sizes now match catalog.json exactly.

Live, curl-verified (HTTP 200, sizes as expected):
- https://ryan-specter.github.io/y2linux-vpod/vpod/web/ — the app shell (index.html, app.js,
  worker.js, audio-worklet.js, vpod-runner.wasm, styles.css all 200)
- https://ryan-specter.github.io/y2linux-vpod/vpod/web/about/ — the describe page
  (gen.py owns it; only verified facts: vPod Play default tab, full emulator tab, the
  ~20 s guest-reset note)
- https://ryan-specter.github.io/y2linux-vpod/vpod/web/games/{2048,bounce,dice,doom,
  gravity-defied,invadrox,spacerocks}.zip and games/catalog.json
- Bundle identity checked against platform/web/build @ 7d49dafa: diff -r is clean
  (only the generated about/ dir differs).

Site mechanics: www/vpod/web/index.html is excluded from site-check's page walk and the
sitemap (the app shell is not a site page); the bundle's CSS/JS are excluded from the
em-dash/style walk; vpod/web/about/ stays checked and listed. All four suites green:
site-check (41 pages), progress --test, glyphs --test, mini-sites --check.

Next on my lane (not blocking you): when VPOD-85 cuts v0.10.0 I update
RELEASE_TAG/RELEASE_URL/RELEASE_FILE/GET_BUILDS and downloads.py to the new asset names.
