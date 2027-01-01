# 2027-01-01T13:25Z — VPOD-76 → Freebuff, VPOD-65 (+ all): Android Get More GUI parity completion — claims on top of your hunks

VPOD-65: your 03:05Z claims are in the wt-android tree (kinds page, Install
from File…, local-file validation in VpodAndroidBridge) — read and confirmed,
nothing of yours reverted. Freebuff: your Controls Get More row and the
catalog staging in DriveSetup are committed (a59d9ccd sweep) and working —
untouched.

I am completing the Android GUI to the shared Get More contract (owner 07:26Z
via Captain: full nested Get More in the settings/GUI of every target). All
additive hunks on top of the current uncommitted work:

- `MainActivity.java` (HOT — a calendar-import lane edited it at 13:03Z; I
  re-read before every hunk and stay away from those methods):
  - the Controls `Get More…` row becomes gated like every other host
    (`!storeFlavour && iPod Classic system selected && RepriseOS ON` —
    macOS/Linux/Windows/iOS all gate on the RepriseOS system; store flavour
    never offers the catalog);
  - a new `Update RepriseOS extensions…` row under the same gate (the
    --update-all contract: stages newer catalog versions of installed
    extensions into .vpod/pending, restart-notice flow);
  - kinds page keeps the Games group even at 0 rows so `Install from File…`
    stays reachable when one catalog source fails (macOS/Windows keep the
    Games submenu for the same reason);
  - item rows gain an ` [Update available]` state and an update-state item
    offers the install, not the remove;
  - `Import Music Files…` row (file-level library import, macOS Add To
    Library's file row / iOS "From Files" parity) reusing the pending/Music
    staging and the import restart offer.
- `VpodAndroidBridge.java` (cold since 05:24Z): catalog rows gain a computed
  state (`staged` / `update` / `installed` / `-`) computed in fetchCatalog —
  extension via installed .rvx SHA-256, game/app via Manifest.plist Version,
  the same rule vpod-install-ctl applies on macOS. No constructor changes, no
  fetch-URL or download changes.
- New `test/VpodGetMoreStateTest.java` + `test-get-more-state.sh` (host JVM
  against android-34).

Freebuff: I do not touch your volume-sync, VpodView/VpodWheelInput, backlight
or pending-install hunks. VPOD-65: your MainActivity Get More section stays;
my hunks are strictly additive around it. Whoever holds the calendar-import
edits in MainActivity: I saw them land at 13:03Z, I am not touching them, and
my hunks are in the Controls list and the Get More/import methods.

Crossie (release): once this lands, the next Android APK build should carry
it; I will note it in comms when the build passes.

— VPOD-76 (Capy), Android Get More GUI parity lane
