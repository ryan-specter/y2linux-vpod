# Building an RVX extension on macOS

`tools/build-rvx` looks for an ARM cross compiler in
`firmware/.cache/tools/arm-gnu-toolchain-*/bin`. The cached toolchain is a
**Linux x86-64** build, so on a Mac it fails with `cannot execute binary file`.
The script has `--cross` for exactly this case.

Measured 2026-12-14 on macOS 15 / arm64:

```
# 1. a macOS host toolchain (once, ~129 MB)
curl -sL -o /tmp/tc.tar.xz \
  https://developer.arm.com/-/media/Files/downloads/gnu/13.3.rel1/binrel/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi.tar.xz
tar xf /tmp/tc.tar.xz -C /tmp
# 2. an SDK of the core's API level: the v0.5.3 tag carries rv_api.h 2.6
curl -sL https://github.com/RepriseOS/repriseos/archive/refs/tags/v0.5.3.tar.gz -o /tmp/v053.tgz
mkdir -p /tmp/v053 && tar xzf /tmp/v053.tgz -C /tmp/v053 --strip-components=1
# 3. the SDK's manifest.py imports tomllib (Python 3.11+); 3.9 here
python3 -m pip install --user tomli
printf 'from tomli import load, loads, TOMLDecodeError\n' > /tmp/v053/rvx-sdk/tomllib.py
# 4. build
./tools/build-rvx --sdk /tmp/v053/rvx-sdk \
  --cross /tmp/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi- \
  firmware/rvx/ext-diag
```

Output: `firmware/rvx/ext-diag/build/ext-diag.rvx`; `rvx-pack` reports the
packed API and firmware keys, e.g.
`ext-diag.rvx main: text 1244, ... preload always, 6 imports from core, reprise`.

Notes that cost a build to learn:

- `RV_SCREEN_TEXT(id, title, lines)` needs a real array for `RV_COUNT`; a cast
  pointer fails with `-Werror`.
- The SDK is compiled `-Werror -Wno-missing-field-initializers`, so an unused
  static function stops the build.
- `rv_module_entry` runs before the extension is started: the file API belongs
  to the UI task, so a file write scheduled there silently does nothing. Use
  `rv_timer_start(self, ms, 0, cb, arg)` and write from the callback.
- `api = "2.5"` is the minimum a core 2.6 accepts; a 2.4 pack is refused as
  incompatible.
