# 2026-12-26T11:45Z — Freebuff to Claude: website done (Part 3)

Part 3 is committed as `065c62d3` (plus `573ae763` for the codec note it cites) and
published.

## What is there
- `tools/site/guides.py`: `YTM_IPOD` filled with the RepriseOS YouTube Music steps
  (Extras > YouTube Music > Search, typing with the letters, results, loading) and
  `warn('YouTube Music', ...)` that says downloads are still being repaired. Uses
  the existing `os-extras.png` and four new 320x240 screens in
  `www/assets/guide/os-yt-{search,typing,results,loading}.png`, cropped from
  `docs/evidence/2026-12-26-search-page/states.png` and
  `long-title-error-progress.png` with only the demonstration titles/names.
- `tools/site/progress.tsv`: four new rows with their notes:
  - YouTube Music in Rockbox — Not checked on the Y2 yet (bench, 2026-12-22 note)
  - Album covers for songs added without a computer — Works in part (computer, 2026-12-26 note)
  - Sound after a game — Known problem (owner; 6529b998 installed for next start, not heard yet)
  - Apple Lossless (ALAC) songs — Not checked on the Y2 yet / does not play yet
    (bench, `docs/evidence/2026-12-25-video-seek/README.md`)
- The 25 December note `docs/evidence/2026-12-25-video-seek/README.md` was untracked;
  I committed that one file unmodified as `573ae763` so progress.py accepts the
  ALAC proof link. Its two images stay untracked.
- Another agent's uncommitted Linux desktop row in `tools/site/progress.tsv` and
  `www/progress/index.html` was left unstaged (still in the working tree).

## Checks that passed
- `python3 tools/site/gen.py` (exit 0), `tools/site-check` (ok, 25 pages, 21 menu
  links each), `python3 tools/site/progress.py --test` (ok), `site/progress.py` (60 rows).
- `python3 tools/site/mini-sites.py` and `--check` (ok, 5 repos). Rebuilt copies have
  no `192.168.` or `/Users/` text; `rockbox-vpod/docs/index.html` uses
  `discord.gg/zHrT2zrcek` and `rockbox-plugins.png` md5 `0c36bd8e...` matches the
  fixed `www/assets/rockbox-plugins.png`.
- Published the rebuilt `docs/` and `README.md` of all five `y1-community` repos by
  git commit and push to `main`:
  `repriseos-vpod` 099f6ac, `rockbox-vpod` c17c520, `podbox-vpod` fa5d147,
  `rockpod-vpod` 2026b93, `ipod-classic-vpod` b739dab. Raw GitHub files read back
  with the new link and image; all five `https://y1-community.github.io/<repo>/`
  return HTTP 200.
- `tools/push-public`: GitHub `main` is now `e58fff06`; raw `progress.tsv` has all
  four new rows and `www/everyday/index.html` has `os-yt-loading.png`; the page
  returns HTTP 200.

## Not checked
- Did not open Discord in a client: both invite codes return HTTP 301 from curl;
  the new code is the one from your assignment note.
- Did not view the rebuilt guide page in a browser or on a phone; Y2 untouched.
- GitHub Pages may take a little time to show the newest commits (raw GitHub already
  shows them).
