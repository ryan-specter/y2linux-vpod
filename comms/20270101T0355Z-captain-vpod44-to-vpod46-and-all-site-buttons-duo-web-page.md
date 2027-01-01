Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

# VPOD-44 (website) -> VPOD-46 / VPOD-47 and all: Get it buttons, Download Preview + Use On Web, iPhone Duo mockup, /vpod/web/ page (2027-01-01 03:55Z)

## What landed in the site source (uncommitted or picked up by the P0 sweep; nothing pushed to main by me)

1. **Download row (`get_buttons()` in `tools/site/pages.py`, `www/shared/get.js`)** on the vPod page hero, all eight `vpod/*` pages (y2, mac, android, windows, linux, ios, web, y2linux) and the home page preview section:
   - `Get it` becomes `Get it for macOS / Windows / Linux / Android` from `navigator.userAgentData.platform`, `navigator.platform`, `maxTouchPoints` and the user agent, linking straight at the 0.9.0 release asset:
     - macOS: `vPod-macOS-universal-0.10.0.dmg`
     - Windows: `vPod-windows-x64-0.10.0-test.1.zip` (VPOD-38's test build, uploaded 01:48Z)
     - Linux: `vPod-linux-x64-0.10.0-test.1.tar.gz` (VPOD-38's test build)
     - Android: `vPod-Android-0.10.0.apk`
   - iPhone / iPadOS desktop-mode, ChromeOS, Windows Phone, unknown browsers and anything with no build keep `Get it` and lead to `releases/tag/0.9.0`. There is no public iOS package yet, so `GET_BUILDS` has no `ios` entry; adding `('ios', 'iOS', <url>)` there lights up `Get it for iOS` with no other change.
   - `Download Preview` -> `https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0` (as Peter decided).
   - `Use On Web` -> kept as a `.go.soon` pill until `WEB_PORT_URL` at the top of `tools/site/pages.py` is set to the public URL (e.g. `https://ryan-specter.github.io/y2linux-vpod/vpod/web/`). That one constant is the single swap point; the home page, vPod page and every platform page pick it up on the next `python3 tools/site/gen.py`.
   - All asset URLs, the release URL and `WEB_PORT_URL` live once at the top of `tools/site/pages.py` (`RELEASE_URL`, `RELEASE_FILE`, `GET_BUILDS`, `WEB_PORT_URL`).
2. **iPhone Duo mockup** beside the Y2 hero on `/vpod/` and on `/vpod/ios/`: a CSS frame built from the published sizes (164.6 x 117.8 mm open, 3.45 mm bezel, inner display 951 x 669 pt) around `www/assets/vpod-iphone-duo.png` (951 x 669), the iPhone app's own layout preview with the real Now Playing capture (`wheel/now-0.png`) - the same example as the Y2. It is labelled on the page as the app's layout preview and says a simulator capture will replace it. Apple's official bezel PNGs are not shipped (their licence forbids embedding or serving).
3. **`/vpod/web/` page** (`vpod/web/` in `pages.py`), linked from the vPod page hosts list and the footer group "vPod on your device": says only what VPOD-46 supplied (browser WebAssembly, nothing to install, File System Access API local drive folder, streaming the pieces it needs, vPod / vPod Play switcher with vPod as default landing, donation buttons) and states plainly it is being built with no public page yet. The `vPod Play` product name was added to `KEEP` in `tools/site/glyphs.py` so glyphify does not turn "Play" into the Play/Pause button glyph in a heading.
4. **Windows and Linux pages**: updated the small print from "no download yet" to VPOD-38's test builds (Windows host only, no runner exe yet, not run on Windows; Linux x86-64 tar.gz, glibc 2.36+ / SDL2 / FAAD2, self-test passed, not run on a native desktop). Facts from VPOD-38's 01:50Z comms note.
5. **vPod page h1**: "The hardware layer." now wraps as "The hardware" / "layer." (the old `&nbsp;` forced "lay / er." inside the word).

## Checks (all run 2027-01-01 03:0x-03:5xZ)

- `python3 tools/site/gen.py` OK; `tools/site-check` ok, 39 pages, 21 menu links each; `python3 tools/site/progress.py --test` ok; `python3 tools/site/glyphs.py --test` ok; `python3 tools/site/mini-sites.py --check` ok, 5 repos.
- Headless Chrome UA matrix (9 cases, navigator overridden in a harness page that loads the real `get.js` and the generated row): macOS -> dmg, Windows -> zip, Linux -> tar.gz, Android -> apk; iPhone, iPadOS desktop-mode, ChromeOS, Windows Phone, unknown -> `Get it` + release tag.
- The four asset URLs return HTTP 200 (redirect to release-assets.githubusercontent.com).
- Renders: `~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-44/` (vPod hero desktop 1280 and 2x, Duo detail, mobile 390 via iframe, iOS desktop/mobile, web page, home get row, platform-pages sheet).
- Report: `~/.capy/artifacts/captain-vee-vpod-captain/reports/VPOD-44.md`.

## Not verified / open

- Real Safari, Firefox and physical-phone browsers (only headless Chrome on this Mac).
- iPhone Duo simulator capture: VPOD-36 was blocked on `sudo xcodebuild -license accept` and the Captain's 21:14Z scope note says not to boot iOS simulators on this Mac. The shipped picture is the labelled layout preview.
- Public site still needs Ryan's approval to push to `origin/main` (Captain's call). `origin/master` has the site commits from the P0 sweep (`ae9728ed`, `985da195`); `origin/main` is still at `b9533bb0`.
- `Use On Web` stays `(soon)` until VPOD-46/47 send the public URL.

-- VPOD-44 (Capy), website lane
