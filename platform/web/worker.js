/* vPod Web worker: loads the Emscripten runner and calls its main().
 * The guest runs in the host interpreter path on wasm32. Frame output and
 * input injection are not wired yet; stdout/stderr is forwarded to the page.
 */
/* global createVpodRunner */
self.onmessage = async (event) => {
  const msg = event.data || {};
  if (msg.type !== "boot") return;
  const post = (kind, text) => self.postMessage({ type: kind, text: String(text) });
  try {
    const module = await createVpodRunner({
      noInitialRun: true,
      print: (line) => post("stdout", line),
      printErr: (line) => post("stderr", line),
      locateFile: (file) => file,
    });
    module.FS_createDataFile("/", "osos.bin", new Uint8Array(msg.firmware), true, true, true);
    const args = ["runner", "/osos.bin"];
    if (msg.disk) {
      module.FS_createDataFile("/", "disk.img", new Uint8Array(msg.disk), true, true, true);
      args.push("/disk.img");
    }
    const ptrs = args.map((arg) => {
      const n = module.lengthBytesUTF8(arg) + 1;
      const p = module._malloc(n);
      module.stringToUTF8(arg, p, n);
      return p;
    });
    const argv = module._malloc(ptrs.length * 4);
    ptrs.forEach((p, i) => module.HEAPU32[(argv >> 2) + i] = p);
    post("status", "Starting " + args.join(" "));
    module._main(ptrs.length, argv);
    post("status", "Runner exited");
  } catch (err) {
    post("stderr", (err && err.stack) || String(err));
  }
};
