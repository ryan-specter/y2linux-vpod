# Click-wheel game packages and extracted metadata

These zips are the click-wheel game packages listed by the Iridium and vPod
projects. The page for them on the website is
`www/games/clickwheel/` and is built from `metadata.json` by
`tools/site/clickwheel.py`.

## Extracted assets

`tools/games-assets` reads every zip in this folder and writes:

- `assets/manifests/<slug>.Manifest.plist`: the untouched `Manifest.plist`
  from the package (the manifest inside the nested zip for Zuma 1.1).
- `assets/icons/<slug>.jpg`: the untouched `iTunesArtwork` icon.
- `assets/splashes/<slug>.png`: the 320x216 565L launching-artwork image
  converted to PNG.
- `metadata.json`: name, version, GUID, publisher/developer, genre, release
  date, a description derived from those package fields, platforms, download
  and source URLs, hashes and asset paths. Duplicate copies point at their
  canonical game.
- `www/assets/games/{icons,splashes}`: copies of the icons and splashes used
  by the static website.

Run `python3 tools/games-assets` to regenerate them and
`python3 tools/games-assets --check` to verify the tree. The tool needs only
Python 3's standard library.

The public repository also carries packages that are not in this local folder
(they were uploaded to GitHub only). `tools/games-assets` reads those from their
unpacked copy in `~/Documents/GitHub/games` and takes their SHA-256 and size
from the LFS pointer in `~/Documents/GitHub/y2linux-vpod`, so the archive covers
every package GitHub serves. Override the two paths with `VPOD_GAMES_LIBRARY`
and `VPOD_PUBLIC_REPO`.

The games remain the property of their owners. Use a package only when you own
a copy lawfully.
