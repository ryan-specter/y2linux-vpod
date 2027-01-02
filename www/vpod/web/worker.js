/* vPod worker: boots the Classic runner in WebAssembly and keeps the guest
 * running. The page talks to it over postMessage; the runner's frame, audio
 * and control paths post straight out of the wasm heap (frameout.c,
 * dev_i2s.c, machine.c). Input bytes arrive here and are drained by the
 * guest on its housekeeping tick — the same wire protocol the native front
 * end writes into the runner's "keys" file. */
'use strict';

/* Control bytes from the page, drained by the guest (machine.c). */
const queue = [];

let runner = null;
const env = {};

function status(text) { self.postMessage({ type: "status", text: String(text) }); }
function fail(text) { self.postMessage({ type: "fail", text: String(text) }); }

async function boot(msg) {
  if (runner) throw new Error("runner already up");
  Object.assign(env, { RUNNER_TMP: "/tmp/", VPOD_MACHINE: "classic" }, msg.env || {});
  status("compiling the runner");
  importScripts(msg.runnerJs || "./vpod-runner.js");
  runner = await createVpodRunner({
    ENV: env,
    print: (line) => self.postMessage({ type: "log", text: String(line) }),
    printErr: (line) => self.postMessage({ type: "log", error: true, text: String(line) }),
    onAbort: (what) => fail("runner aborted: " + what),
    locateFile: (file) => file,
  });

  const args = ["runner", "/osos.bin"];
  runner.FS.writeFile("/osos.bin", msg.firmware);
  status("osos staged: " + runner.FS.stat("/osos.bin").size + " bytes");
  /* The guest reads control bytes from this array (machine.c EM_JS). */
  runner._vpodKeys = queue;

  const disk = msg.disk;
  if (disk && disk.kind === "image") {
    runner.FS.mkdirTree("/media/disk");
    runner.FS.mount(runner.WORKERFS, { files: [{ name: "disk.img", data: disk.file }] }, "/media/disk");
    args.push("/media/disk/disk.img");
  } else if (disk && disk.kind === "tree") {
    runner.FS.mkdirTree("/media/drive");
    mountTree(disk.files, "/media/drive");
    env.VDISK = "/media/drive";
    if (disk.capacityMB) {
      env.VDISK_SIZE_MB = disk.capacityMB;
      if (disk.freeMB) env.VDISK_FREE_MB = disk.freeMB;
    }
    if (disk.firmware) {
      runner.FS.mkdirTree("/media/fw");
      runner.FS.mount(runner.WORKERFS, { files: [{ name: "Firmware-38.9.0.5", data: disk.firmware }] }, "/media/fw");
      env.VDISK_FIRMWARE = "/media/fw/Firmware-38.9.0.5";
    }
    if (disk.staged && disk.staged.length) {
      for (const f of disk.staged) {
        const bytes = f.bytes || new Uint8Array(await (await fetch(f.url)).arrayBuffer());
        runner.FS.mkdirTree("/staging/" + f.host.slice(0, f.host.lastIndexOf("/")));
        runner.FS.writeFile("/staging/" + f.host, bytes);
      }
      const lines = disk.staged.map((f) => f.volume + "\t/staging/" + f.host).join("\n") + "\n";
      runner.FS.writeFile("/staging/manifest.txt", lines);
      env.VDISK_MANIFEST_EXTRA = "/staging/manifest.txt";
    }
  }
  if (msg.mode === "accurate") env.VPOD_EMU_MODE = "accurate";
  /* The settings travel as --env=K=V arguments; the runner applies them with
   * setenv() once the C environment exists (the JS ENV object only seeds
   * environ, and a putenv from JS is lost to that seed). */
  for (const [k, v] of Object.entries(env)) args.push("--env=" + k + "=" + v);

  status("starting the guest (" + (msg.mode === "accurate" ? "accurate" : "performance") + " interpreter)");
  self.postMessage({ type: "up" });
  let code = null;
  try {
    /* callMain prepends the program name itself: argv[0] is not ours to pass. */
    runner.callMain(args.slice(1));
  } catch (err) {
    if (err && err.status != null) code = err.status;
    else throw err;
  }
  /* On the web the C runner returns after setup so this worker can service
   * input messages while the guest runs in cooperative slices. */
  if (typeof runner._vpod_web_active === "function" && runner._vpod_web_active()) {
    pumpWeb(runner);
    return;
  }
  if (code == null) code = runner.exitCode ?? null;
  self.postMessage({ type: "exited", code });
}

/* Run the guest in short slices, yielding to the worker event loop between
 * them so page input messages reach the runner queue. When the guest sleeps,
 * poll less often and keep polling input so a key wakes it. */
function pumpWeb(runner) {
  let stopped = false;
  const reportExit = (code) => {
    if (stopped) return;
    stopped = true;
    self.postMessage({ type: "exited", code: code ?? 0 });
  };
  const tick = () => {
    if (stopped) return;
    try {
      if (!runner._vpod_web_active()) { reportExit(0); return; }
      const start = performance.now();
      let active = 1;
      do {
        active = runner._vpod_web_step();
        if (!runner._vpod_web_active()) { reportExit(0); return; }
      } while (active === 1 && performance.now() - start < 4);
      setTimeout(tick, active === 1 ? 0 : 4);
    } catch (err) {
      if (err && err.status != null) { reportExit(err.status); return; }
      stopped = true;
      fail("runner error: " + ((err && err.stack) || String(err)));
    }
  };
  setTimeout(tick, 0);
}

/* A directory tree of lazy file handles: one WORKERFS mount with every
 * entry, each name carrying its directories, so reads stream straight from
 * the host file and nothing is copied up front. */
function mountTree(files, root) {
  const entries = files.map((f) => ({ name: f.path, data: f.file }));
  runner.FS.mount(runner.WORKERFS, { files: entries }, root);
}

self.onmessage = (event) => {
  const msg = event.data || {};
  switch (msg.type) {
    case "boot":
      boot(msg).catch((err) => fail((err && err.stack) || String(err)));
      break;
    case "input":
      for (const b of msg.bytes || []) queue.push(b & 0xff);
      if (queue.length > 4096) queue.splice(0, queue.length - 4096);
      break;
    default:
      break;
  }
};
