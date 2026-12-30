# vPod Web (browser) target

Run the iPod Classic simulator in a browser. This is a new target alongside
`platform/macos` and `platform/android`; it does not touch them or the `y1`
branch.

## Build

```sh
sh platform/web/build.sh
python3 -m http.server -d platform/web/build 8080
# open http://127.0.0.1:8080/
```

`build.sh` uses Docker `emscripten/emsdk:latest` by default; set `EMCC=emcc`
(for a local Emscripten SDK) or `EMCC_IMAGE=<image>` to override. Output goes
to `platform/web/build` (ignored by git):

- `vpod-runner.js` + `vpod-runner.wasm`: the production Classic runner compiled
  for wasm32 (interpreter path, 512 MB fixed linear memory).
- `index.html`, `styles.css`, `app.js`, `worker.js`: the iPod Classic shell
  with an on-screen click wheel, system selector (RepriseOS / Rockbox), Hold
  switch, firmware (`osos.bin`) and disk image pickers, emulation-mode selector
  and a log view.

## What works today

- The runner compiles to WebAssembly with Emscripten 7.0.5 and **boots the
  guest under the host interpreter**. `test-web.sh` builds the same sources for
  Node and checks the real boot lines:
  `S5L8702 cold boot at 08000000` and `cpu: host interpreter (performance mode)`.
- The page shell builds and serves; JS files pass `node --check`.
- Firmware and disk image are kept in the page only (browser memory), sent to
  the worker and written into the runner's Emscripten filesystem before boot.

## Limits and exact blockers (not yet working in the browser)

1. **Frame output**: `frameout.c` writes frames to a POSIX FIFO
   (`/data/local/tmp/frames.fifo`); in Emscripten that fails
   (`frameout: cannot make /data/local/tmp/frames.fifo`) and no pixels reach the
   page yet. Needs an `__EMSCRIPTEN__` frame/event hook that forwards frames to
   the worker (or an in-memory ring) instead of a FIFO.
2. **Input**: button presses from the page are posted to the worker but the
   runner does not read them yet; it needs a wasm-side event queue feeding the
   guest click-wheel/button state.
3. **Audio**: stdout DAC streaming has no browser sink yet (WebAudio hook
   needed).
4. **No host JIT in wasm32**: `jit.c` only selects host JITs for `__aarch64__`,
   `__x86_64__`/`_M_X64`; wasm uses the interpreter (Performance/Augmented and
   Accurate both do so until a wasm JIT exists).
5. **Fixed guest mappings**: the runner's `mmap(MAP_FIXED)` calls fail on
   wasm32; the S5L8702 model falls back to its backing store and the interpreter
   boots (confirmed in the Node smoke test). Code that casts guest addresses to
   host pointers (e.g. `mach_probe_hit`) would need a wasm guard if probes are
   enabled.
6. **Main loop**: the guest runs a blocking loop inside the worker, which is
   correct for the page staying responsive, but the worker is single-threaded
   and there is no SharedArrayBuffer requirement yet.
7. **Firmware files are not bundled**: the user picks `osos.bin` (unencrypted
   2.0.5 firmware) and an optional disk image in the page. Store-branded
   "Rockbox UI Simulator" quirks are not wired into the shell yet.

## Checks run

```sh
sh platform/web/build.sh          # exit 0, writes build/vpod-runner.wasm (437 KB)
node --check platform/web/app.js
node --check platform/web/worker.js
sh platform/web/test-web.sh       # PASS: wasm runner boots guest interpreter
```
