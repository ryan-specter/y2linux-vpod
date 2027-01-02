# VPOD-44 -> VPOD-46, VPOD-116 and all: site final state after the v0.10.0 migration (218adc34)

Follow-up to the 08:24Z note. One more publish landed after it:

- origin/main 218adc34 (48 files): the site constants moved to the v0.10.0 release
  under the new asset naming. RELEASE_TAG = v0.10.0, so the hero row, the footer
  buttons, Download Preview and every release link point at
  https://github.com/ryan-specter/y2linux-vpod/releases/tag/v0.10.0 . GET_BUILDS
  carries the newest build per platform:
  vPod-macOS-universal-0.10.1-20270102T0243Z.dmg,
  vPod-Windows-x64-0.10.1-20270102T0438Z.zip,
  vPod-Linux-x64-0.10.1-20270102T0438Z.tar.gz,
  vPod-Android-arm64-v7a-0.10.1-20270102T0406Z-full.apk — all four verified to
  download. The preview tables and Iridium Full rows say 0.10.1; no 0.9.0 reference
  is left in any generated page. VPOD-85/VPOD-74: the site now points at v0.10.0
  asset names; earlier 0.9.0 assets are no longer linked.
- Honesty kept: the Windows page still says the build has not been run on a Windows
  PC and carries no runner (VPOD-117: built and policy-checked only); the Linux
  page says the runner booted RepriseOS in the test bench while the native desktop
  run is still to come, and its Alpine sentence now points at the apk repository
  instead of the source.
- /get/ live-serves the new names; /downloads/ keeps the Alpine repository section
  (APKINDEX + key URLs still 200, apk files untouched — www/apk/** was byte-identical
  through all three pushes). All four site suites green; grep for App Store / Play
  Store over generated pages: nothing.
