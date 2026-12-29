# FM Radio location search picker

**When:** 2026-12-29T01:27Z, MacBookAir (Buffy)
**Request:** Radio location lookup could not search for a place and pick one from a list like the other search screens.

## What changed (working tree, uncommitted)

- `firmware/poc/podium-radio-ctl`
  - New verb `fm-location-search QUERY`: Open-Meteo geocoding (`PODIUM_GEO_SEARCH_URL` override), URL-encoded query, BusyBox-safe awk parse, max 8 rows: `City, Region<TAB>Country<TAB>City, Region, CC`. Errors: `error<TAB>No internet connection` / `No places found` / `Could not reach the location service`.
  - `fm_geo_resolve` custom branch reads `City, Region, CC` (2-field `City, CC` and freeform unchanged).
- `firmware/poc/podium-radio.c`
  - `enter_text_mode` / `enter_search_text`: search-style keyboard (magnifier row, like the Search screens); `enter_text` unchanged for the other pages.
  - `fm_location_pick()`: "Search Location" keyboard -> `fm-location-search` behind "Station Info / Searching" -> "Choose Location" list (place + country, "Search Again" row) -> saves the pick with `fm-location`. Back on the keyboard or list returns to Radio Settings; empty results show "No Places Found" and return to the keyboard; a failed save returns to the list.
  - `fm_location_page` row "Set Location..." opens the picker (replaces the old free-text City, CC keyboard).
- Tests: `firmware/poc/tests/test-present.sh` (stub verb, offline refusal, UI scripts: pick 1st/2nd, Search Again re-search, empty result saves nothing). `firmware/poc/tests/test-fm-online-rds.sh` (untracked peer file; added /geosearch mock, search rows, space encoding, 3-field resolve via Ontario station scoring, unknown place, offline).

## Verification

- `docker run --rm -v "$PWD":/src -w /src gcc:13 sh firmware/poc/tests/test-present.sh` -> all PASS, `test-present: ok`.
- `sh firmware/poc/tests/test-fm-online-rds.sh` -> 8 PASS, `test-fm-online-rds: ok`.
- ARM `podium-radio` built (armbox:setup, same flags as tools/build-poc.sh), no warnings in changed ranges.
- Deployed to Y2 `/usr/bin/podium-radio` md5 `9d24c965f03d582e8aade3c755eaba1d`, `/usr/bin/podium-radio-ctl` md5 `0164ed81d514d15c0cdbc5618d177ff0` (old radio `30a3113f` was the pre-audit build; old ctl `51382188`).
- Y2 real ctl + Open-Meteo: `fm-location-search london` returns 8 real rows; `new york` returns 8; `zzzz` returns `error No places found`.
- Y2 test-mode run (PODIUM_RADIO_TEST, real ctl + real network, `PODIUM_DOCK_JACK=1` because the jack was unplugged; temp `PODIUM_FM_LOCATION_FILE`) typed "london", showed "Choose Location" list, picked London, England -> saved `London, England, GB`; frames viewed (keyboard, Searching, results list, Saving, Radio Settings note, FM Radio note). Real `/data/podium/fm-location` untouched (still `off`).

## Not done

- Not committed/pushed: `podium-radio.c`, `podium-radio-ctl`, `test-present.sh` carry large uncommitted FM work from another worker and `test-fm-online-rds.sh` is untracked, so only-own-hunks staging is not separable.
- Not viewed on the live panel: the device jack is unplugged so the Quick Menu hides the FM Radio row; the test-mode run used the overridden jack only.
- No r17 rebuild/publication.
- Y2 lock released, temp dirs removed.
