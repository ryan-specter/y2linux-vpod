# Rockbox themes: catalogue, previews, offline set and Get Themes

**Shelved 26 December 2026.** Get Themes (`themes.rock`), `/usr/bin/iridium-themes`,
the theme catalogue, previews and the offline set are no longer packaged or
listed in Get More / the own add-on catalog, and `iridium-rockbox-addons`
removes `themes.rock` from profiles. The source and this document stay for a
later revision; users can still copy themes from themes.rockbox.org by hand.

The iPod Classic (ipod6g) has 753 Rockbox themes on themes.rockbox.org.
This repository keeps the theme list, a picture for each theme and a
12-theme offline set. One Linux tool, `/usr/bin/iridium-themes`, does the
network work for every front end:

- the native Rockbox add-on **Get Themes** (`Plugins > Applications >
  Get Themes`), built from `firmware/rockbox-plugins/themes.c`;
- Iridium menus and tests that call the tool directly.

The Linux tool is the only owner of the network, unzip and card-writing
rules. The Rockbox add-on only draws screens and writes the files the tool
gives it.

## Files on the player

`firmware/install-vpod.py` stages these to
`/usr/share/iridium/rockbox-themes` in every Iridium package:

| File | Meaning |
| --- | --- |
| `catalog.tsv` | One row per theme, tab-separated: id, name, author, bytes, licence, version, image, archive, sha256, description. Row 1 is the header. |
| `previews/<id>.1bpp.gz` | 320x240, 1 bit per pixel, MSB first, 40 bytes a row, 9600 bytes before gzip. A set bit is drawn in the theme's foreground colour. |
| `offline/<id>.zip` | The original theme archive, byte for byte, for the 12 IDs in `offline.txt`. |
| `offline.txt` | One theme ID per line. |

The tool also reads `/data/iridium/themes` for its state (`installed`
list) and looks for installed markers in `.rockbox*` profiles under
`/data/podium/disk`, `/media/*` and `/mnt/*`. Environment overrides for
tests and unusual cards: `IRIDIUM_THEMES_DIR`, `IRIDIUM_THEMES_STATE`,
`IRIDIUM_THEMES_PROFILES`, `IRIDIUM_THEMES_OUT` (job folder),
`IRIDIUM_THEMES_SITE` (site base URL), `IRIDIUM_THEMES_NO_NET=1`.

### Offline set

The 12 archives (about 1.1 MB) are: 4280 Pearl, 4279 Onyx, 4286
BONES_CE, 4285 NANO, 4284 Aurora, 4281 Zune, 4287 FAUX_WAVE, 1310
iClassic, 3240 MacClassicCol, 2022 Googley-Classic-Blue, 2793 breeze and
1739 Terminal. `tools/fetch-rockbox-themes --offline ID...` fetches them
and records their SHA-256 in the catalogue.

## Building the data on a computer

```
tools/fetch-rockbox-themes                # catalogue + previews + offline set
tools/fetch-rockbox-themes --offline 4280 1739
```

The tool reads the catalogue from
`https://themes.rockbox.org/rbutilqt.php?target=ipod6g`, takes the preview
image from each theme's `image` field and converts it with pure Python
(no Pillow): palette depths 1, 2, 4 and 8 work. Three of the 753 themes
(IDs 153, 999 and 1366) have interlaced PNGs and no preview; Get Themes
still lists and installs them, with text only. Run the tool again to fill
failed previews.

## /usr/bin/iridium-themes command line

Every command prints tab-separated lines and ends with `ok` (or `ok<TAB>...`);
a failure prints `error<TAB>text` and exits non-zero.

| Command | Output |
| --- | --- |
| `list [OFFSET]` | Up to 50 rows `ID<TAB>NAME<TAB>AUTHOR<TAB>BYTES<TAB>INSTALLED`, then `ok<TAB>TOTAL`. |
| `info ID` | `name`, `author`, `licence`, `version`, `size`, `installed`, `description` lines, then `ok`. |
| `preview ID FILE` | Writes the 9600-byte 1-bit picture to FILE, then `ok<TAB>FILE<TAB>9600`. |
| `get ID DIR` | Downloads (site first, then the offline copy if the SHA-256 matches) and unpacks to `DIR/.rockbox/`, only `wps`, `themes`, `fonts`, `icons`, `backdrops`, then `ok<TAB>DIR/.rockbox`. |
| `install ID ROOT` | Installs into every `.rockbox*` profile under ROOT while no firmware runs; never replaces a different file; writes the marker `themes/.iridium-theme-ID`. |

`get` validates every zip member before unpacking and refuses `..`,
absolute paths, symlinks and folders outside the five allowed names.

### Job mode (`IRIDIUM_THEMES_OUT`)

When `IRIDIUM_THEMES_OUT` is set to a folder, the tool makes one file
instead of using FILE or DIR:

- `preview ID` writes `$IRIDIUM_THEMES_OUT/ID.1bpp`;
- `get ID` writes the container `$IRIDIUM_THEMES_OUT/ID.theme`.

The last line is `ok<TAB>PATH`; progress lines start with `@progress`.
This is the form the Rockbox add-on uses through the runner's job calls.

## The IRTHEME1 container

`get ID` in job mode packs the unpacked theme as one file so the add-on can
read it with `job_read`:

```
IRTHEME1\n
F\tSIZE\tREL\n        one line per file, REL below .rockbox
F\tSIZE\tREL\n
D\n
raw bytes of each file, in the same order
```

REL must start with `wps/`, `themes/`, `fonts/`, `icons/` or `backdrops/`,
must not be absolute, and must not contain `..` or `\`. The add-on refuses
a container that breaks these rules, and stops at 80 files or a 16 KB
header.

## Add-on behaviour

- The list shows 50 themes, with title, author and an icon; the first row
  is "Previous 50 themes" after the first page and the last row is "More
  themes (next 50)" when more exist.
- Details shows the theme name, author, licence, version, size and
  wrapped description on Rockbox's current colours and font, with an 80x60
  thumbnail when a preview exists. Next/Prev toggles a full-screen 320x240
  picture page. OK on the text page asks to install; OK on the picture
  returns to the text page; Menu/Cancel goes back to the list.
- Install asks "Install <name>?" then fetches the container as a job with
  progress and Cancel. Files are written under `/.rockbox/`. An existing
  file is never replaced: identical bytes are skipped, different bytes are
  kept (the add-on says how many files it kept). It writes the marker
  `themes/.iridium-theme-<id>`, then asks "Make <name> your theme when
  Rockbox starts again?". Yes copies the theme's first
  `themes/<name>.cfg` to `/.rockbox/config.cfg` and keeps the old config
  once as `/.rockbox/config.cfg.before-iridium-theme`. No leaves the
  current theme alone.
- If a theme has no preview, the details page opens without a picture.
- A job that is refused with an error line shows the host's sentence. An
  older runner without the job ops gets "Update Iridium on your Y2, then
  try again.".

### Hypercall operations for the runner

The add-on uses hypercall 0x101 (see `firmware/rockbox-plugins/rb_radio.h`).
The runner (`firmware/runner/s5l8702.c`, Claude's file) must add tool
index 4 with environment `VPOD_THEMES_CTL` and tool
`/usr/bin/iridium-themes`, and these table rows:

| Op | Tool index | Verb | Timeout | Request | Folder env |
| --- | --- | --- | --- | --- | --- |
| 42 | 4 | `list` | 10000 ms | `OFFSET` or empty | none |
| 43 | 4 | `info` | 10000 ms | `ID` | none |
| 44 | 4 | `preview` | 60000 ms | `ID`, as a job only | `IRIDIUM_THEMES_OUT` |
| 45 | 4 | `get` | 120000 ms | `ID`, as a job only | `IRIDIUM_THEMES_OUT` |

For ops 44 and 45 `c->folder_env = "IRIDIUM_THEMES_OUT"`; `jobs.c`
answers `ok<TAB>NAME<TAB>BYTES` and the add-on reads the file with
operation 32 (`<jobid><TAB><offset>`). Without `folder_env`, the tool
would need a path and would not be a job.

## Tests and status

- Host model and UI tests: `make -C firmware/rockbox-plugins test`
  (builds and runs `test_themes`, including a full `plugin_start()` flow
  from list to install and config switch).
- ARM build: `docker run --rm -u $(id -u):$(id -g) -v
  "$PWD/firmware/rockbox-plugins:/src" -w /src vpod-arm:soft make rocks
  verify` (or a host `arm-linux-gnueabihf-gcc`). `themes.rock` is 14744
  bytes with the Rockbox 4.0 ipod6g header and no libgcc calls.
- Shell tool test: `firmware/poc/tests/test-iridium-themes.sh` (local
  `file://` site and offline fallback).
- Not tried on the Y2: runner ops 42..45 are not in `s5l8702.c` yet, and
  the add-on has not been opened on a player.
