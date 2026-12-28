# Site and image load speed (2026-12-27)

Goal: make the pages and their screenshots load faster without changing the
look. Measured from the files; no browser timing or Lighthouse run.

## What changed

- `tools/site/optimize-images.py` (new): writes a WebP copy beside every
  opaque screenshot PNG in `www/assets` (200 pixels or wider, no alpha) at
  quality 75, method 6, `-sharp_yuv`. Small UI buttons, alpha images and the
  78x121 feature icons stay PNG. The original PNG stays in place as the
  lossless source and for the image-size lookup in `tools/site/extensions.py`.
  The script also points the wheel frame names in
  `www/assets/wheel/walk.js` at the `.webp` files.
- `tools/site/gen.py`: after building each page (and the home page) it now:
  - swaps any `src` (and `srcset` URL) ending in `.png` to the `.webp` twin
    when one exists beside the PNG, so `pages.py`, `guides.py`,
    `extensions.py` and `home.html` keep their existing names and new PNGs
    still work until the optimizer is run again;
  - adds `decoding="async"` to every image;
  - adds `loading="lazy"` to images below the fold that had no `loading` or
    `fetchpriority` attribute. The first two images of a page and the leader
    or hero player (`div.screen` and `fetchpriority="high"`) stay eager.
- `www/**/index.html` regenerated with `gen.py`.
- `www/assets/wheel/walk.js`: 43 frame names changed from `.png` to `.webp`.

No changes in `tools/site/guides.py`, `tools/site/pages.py`,
`tools/site/mini-sites.py`, `www/shared/poster.css` or `route.js`.

## Measurements

Image bytes are file sizes of the images actually referenced by the 31 built
pages. The old HTML in `git HEAD` was used for the before values.

| Measure | Before | After |
|---|---|---|
| Unique referenced images (229 files) | 3094.7 KB | 1946.7 KB |
| Per-page image bytes, summed over all pages | 7458.6 KB | 5382.4 KB |
| Eager images without lazy or high priority | 1138.5 KB | 552.7 KB |
| Wheel frames (43, loaded by the home wheel) | 888.6 KB | 496.0 KB |
| Home page HTML image bytes: eager / lazy | 120 KB / 647 KB | same split after WebP |
| PNG to WebP total for 235 converted screenshots | 4071.6 KB | 2455.3 KB (60%) |

The `www/assets` folder on disk is larger now (6.9 MB) because both the PNG
source and the WebP copy stay; pages reference only the WebP files, so the
published PNGs are not downloaded.

## Checks run

- `/opt/homebrew/bin/python3.12 tools/site/optimize-images.py`:
  235 webp written (0 failed), 103 skipped (alpha buttons and small icons).
- `/opt/homebrew/bin/python3.12 tools/site/gen.py`: clean.
- `tools/site-check`: ok, 31 pages, 21 menu links each.
- `/opt/homebrew/bin/python3.12 tools/site/glyphs.py --test`: ok.
- Pillow check of every `<img>` in the built pages: every `src` exists, every
  `width`/`height` matches the real PNG or WebP size (0 mismatches), every tag
  has `decoding="async"`, no tag has duplicate `loading`/`fetchpriority`, and
  no referenced PNG has an unused WebP twin.
- Viewed one converted screenshot (`guide/os-main.png` vs its q75 WebP): text
  and colours look the same at 480x360.

## Limits and follow-up

- No browser load test, Lighthouse score or phone timing was measured; the
  numbers above are file sizes. The visual result in a browser was not viewed.
- `docs/WEBSITE.md` now describes the WebP twins made by `optimize-images.py`
  and how `gen.py` uses them (added 2026-12-28).
- New screenshots added later (for example `www/assets/guide/lock-*.png`) work
  as PNG immediately. Run `python3 tools/site/optimize-images.py` then
  `python3 tools/site/gen.py` after they land to add their WebP copies.
- `www/assets/y2.webp` and `y2-611.webp` were already WebP and were not
  re-encoded.
