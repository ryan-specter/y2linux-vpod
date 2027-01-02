/* vPod web: page controller.
 *
 * Two experiences share one runner and one worker:
 *   vPod      the whole iPod Classic: firmware picker, drive (a folder, a
 *             disk image, or the bundled demo store streamed into OPFS),
 *             wheel input, meters, import by drag.
 *   vPod Play the game shelf (default tab): the bundled catalogue lists
 *             every game; a click downloads the package with progress and
 *             ETA, stages the Play launch contract (play-launcher request +
 *             usb-debug seeds), boots the guest and navigates the menus
 *             until GAME_LIFE(1) reveals the game surface.
 *
 * The runner runs in a worker; frames, PCM and guest events arrive as
 * messages; control bytes go back on the same wire protocol the native
 * front ends use. */
'use strict';

const $ = (id) => document.getElementById(id);

/* ---------- control bytes (the runner "keys" wire protocol) ---------- */

const KEY = {
  menu:  [0x4d, 0x6d],        /* M m — hold press/release */
  prev:  [0x42, 0x62],        /* B b */
  next:  [0x46, 0x66],        /* F f */
  play:  [0x50, 0x70],        /* P p */
  select: [0x0a],             /* line feed: one full click */
  release: [0x00],
  lift:  [0x26],              /* & — the ring touch lifts */
  holdOn:  [0x4c],            /* L */
  holdOff: [0x55],            /* U */
  routeSpeaker: [0x7e, 0x73], /* ~s — clicker route: speaker */
};

const KEY_BY_BUTTON = { menu: KEY.menu, prev: KEY.prev, next: KEY.next, play: KEY.play };

/* ---------- state ---------- */

const state = {
  xp: localStorage.getItem("vpod.xp") || "play",
  store: null,             /* the drive: {kind:"tree"|"image", label, files?…} */
  firmware: null, firmwareName: "", firmwareJobs: {},
  driveCache: null,
  booted: false, booting: false, pendingBoot: null,
  game: null,              /* the game Play is running */
  installing: null,        /* the package being fetched right now */
  games: [], catalog: { games: [], packages: [] },
};

/* ---------- console + status ---------- */

function logLine(text, error) {
  const pane = $("log");
  const row = document.createElement("div");
  row.className = "line" + (error ? " err" : "");
  row.textContent = text;
  pane.appendChild(row);
  while (pane.childElementCount > 240) pane.firstElementChild.remove();
  pane.scrollTop = pane.scrollHeight;
}

function status(text) { $("statusText").textContent = text; }

function fmtBytes(n) {
  if (n >= 1073741824) return (n / 1073741824).toFixed(2) + " GB";
  if (n >= 1048576) return (n / 1048576).toFixed(1) + " MB";
  if (n >= 1024) return (n / 1024).toFixed(0) + " KB";
  return n + " B";
}

/* ---------- downloads with progress, speed and ETA ---------- */

/* Every asset the page pulls — firmware bodies, the demo store, game
 * packages — goes through here so the UI shows the same meter. */
class Fetch {
  static async withProgress(label, url, onTick) {
    const res = await fetch(url);
    if (!res.ok) throw new Error(label + ": HTTP " + res.status);
    const total = +(res.headers.get("Content-Length") || 0);
    if (!res.body || !total) {
      const buf = new Uint8Array(await res.arrayBuffer());
      onTick?.({ got: buf.length, total: buf.length, done: true });
      return buf;
    }
    const reader = res.body.getReader();
    const chunks = [];
    let got = 0, t0 = performance.now(), lastTick = 0;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      chunks.push(value);
      got += value.length;
      const now = performance.now();
      if (now - lastTick > 80 || got === total) {
        lastTick = now;
        const speed = got / ((now - t0) / 1000);
        const eta = speed > 0 ? (total - got) / speed : 0;
        onTick?.({ got, total, speed, eta });
      }
    }
    const all = new Uint8Array(got);
    let at = 0;
    for (const c of chunks) { all.set(c, at); at += c.length; }
    onTick?.({ got: total, total, done: true });
    return all;
  }
}

/* One progress row per download, shown in the bar area. */
const Progress = {
  rows: new Map(),
  begin(id, label) {
    const host = $("bars");
    const row = document.createElement("div");
    row.className = "bar-row";
    row.innerHTML = `<span class="bar-label"></span><span class="bar-text"></span>
      <div class="bar"><i></i></div>`;
    row.querySelector(".bar-label").textContent = label;
    host.appendChild(row);
    this.rows.set(id, { row, label });
  },
  tick(id, s) {
    const r = this.rows.get(id);
    if (!r) return;
    const memo = r.memo || {};
    const got = s.got ?? memo.got, total = s.total ?? memo.total, speed = s.speed ?? memo.speed;
    r.memo = { got, total, speed };        /* a done-only tick keeps the last numbers */
    const pct = total ? Math.round((got / total) * 100) : 0;
    const fill = r.row.querySelector("i");
    fill.style.width = (s.done ? 100 : pct) + "%";
    const speedText = speed ? " · " + fmtBytes(speed) + "/s" : "";
    const eta = s.eta && !s.done ? " · " + (s.eta > 90 ? Math.round(s.eta / 60) + " min" : Math.ceil(s.eta) + " s") : "";
    const text = s.done && got === undefined ? "done" : pct + "% · " + fmtBytes(got) + (total ? " / " + fmtBytes(total) : "") + speedText + eta;
    r.row.querySelector(".bar-text").textContent = text;
    if (s.done) setTimeout(() => { r.row.remove(); this.rows.delete(id); }, 900);
  },
  fail(id, text) {
    const r = this.rows.get(id);
    if (r) { r.row.querySelector(".bar-text").textContent = text; setTimeout(() => { r.row.remove(); this.rows.delete(id); }, 4000); }
  },
};

/* ---------- worker ---------- */

function spawnWorker() {
  const worker = new Worker("worker.js");
  worker.onmessage = onWorkerMessage;
  worker.onerror = (e) => logLine("worker: " + (e.message || "error"), true);
  return worker;
}

function sendInput(bytes) {
  if (state.worker) state.worker.postMessage({ type: "input", input: bytes.slice() });
}

function onWorkerMessage(event) {
  const msg = event.data || {};
  switch (msg.type) {
    case "frame": paintFrame(msg); break;
    case "audio": audio.push(msg.pcm); break;
    case "event": guestEvent(msg.kind, msg.value); break;
    case "log": logLine(msg.text, msg.error); break;
    case "status": status(msg.text); logLine(msg.text); break;
    case "up": onGuestUp(); break;
    case "exited": onGuestExited(msg.code); break;
    case "fail": state.booting = false; status(msg.text); logLine(msg.text, true); break;
    default: break;
  }
}

/* ---------- the screen ---------- */

const SCREEN_W = 320, SCREEN_H = 240;
let imageBuffer = null;

function paintFrame(msg) {
  const canvas = $("screen");
  const ctx = canvas.getContext("2d", { alpha: false });
  if (!imageBuffer) imageBuffer = ctx.createImageData(SCREEN_W, SCREEN_H);
  const src = new Uint8Array(msg.pixels);
  const dst = imageBuffer.data;
  for (let i = 0, o = 0; i < src.length; i += 2, o += 4) {
    const v = src[i] | (src[i + 1] << 8);
    dst[o]     = ((v >> 11) & 31) * 255 / 31 | 0;
    dst[o + 1] = ((v >> 8) & 0xff) * 255 / 63 | 0;
    dst[o + 2] = (v & 31) * 255 / 31 | 0;
    dst[o + 3] = 255;
  }
  ctx.putImageData(imageBuffer, 0, 0);
  frameMeter.present();
}

/* ---------- meters ---------- */

const frameMeter = {
  times: [],
  present() {
    this.times.push(performance.now());
    while (this.times.length > 121) this.times.shift();
    $("screenOff").classList.add("dim");
  },
  stats() {
    const t = this.times, n = t.length - 1;
    if (n < 1) return { fps: 0, median: 0, p95: 0 };
    const gaps = [];
    for (let i = 1; i <= n; i++) gaps.push(t[i] - t[i - 1]);
    gaps.sort((a, b) => a - b);
    return { fps: 1000 * n / (t[n] - t[0]), median: gaps[n >> 1], p95: gaps[Math.min(n - 1, Math.floor(n * 0.95))] };
  },
};

let lastBeat = null;
let speedEma = 0;

function onBeat(msg) {
  if (lastBeat) {
    const guestMs = Number(msg.guest_us - lastBeat.guest_us) / 1000;
    const wallMs = Number(msg.wall_ms - lastBeat.wall_ms);
    if (wallMs > 100) {
      const speed = guestMs / wallMs;
      speedEma = speedEma ? speedEma * 0.8 + speed * 0.2 : speed;
    }
  }
  lastBeat = { guest_us: msg.guest_us, wall_ms: msg.wall_ms };
}

setInterval(() => {
  const s = frameMeter.stats();
  $("meterFps").textContent = s.fps ? s.fps.toFixed(1) : "—";
  $("meterPresent").textContent = s.median ? s.median.toFixed(1) + " / " + s.p95.toFixed(1) : "—";
  $("meterSpeed").textContent = speedEma ? Math.round(speedEma * 100) + "%" : "—";
  $("meterAudio").textContent = audio.meters();
}, 500);

/* ---------- guest events ---------- */

function guestEvent(kind, value) {
  if (kind === 1) tickWheel();                        /* piezo click */
  else if (kind === 2) $("meterVolume").textContent = (value & 0xffff) === 0xffff
    ? "muted" : ((value & 0xffff) / 100).toFixed(1) + " dB";
  else if (kind === 8) $("meterClicker").textContent = value ? "on" : "off";
  else if (kind === 9) $("nowPlaying").textContent = "track #" + value;
  else if (kind === 10) $("meterTransport").textContent = value ? "playing" : "paused";
  else if (kind === 7 && value === 1 && state.xp === "play") showGameSurface();
  else if (kind === 7 && value === 0 && state.xp === "play") backToShelf();
}

function onGuestUp() {
  state.booting = false;
  state.booted = true;
  $("lamp").classList.add("on");
  $("screenOff").classList.add("dim");
  status("guest running");
  setTimeout(() => sendInput(KEY.routeSpeaker), 400);
  if (state.xp === "vpod") setTimeout(() => sendInput([0x54]), 4600);
}

function onGuestExited(code) {
  state.booted = false;
  state.booting = false;
  $("lamp").classList.remove("on");
  $("screenOff").classList.remove("dim");
  if (state.pendingBoot) { const again = state.pendingBoot; state.pendingBoot = null; boot(again); return; }
  status(code === 75 ? "guest rebooted" : "guest stopped");
  if (state.xp === "play" && state.game) { state.game = null; renderShelf(); }
}

/* ---------- boot ---------- */

async function boot(mode) {
  if (state.booting || state.booted) return;
  if (!state.firmware && !(await loadFirmware())) return;
  if (!state.drive) await demoStore();   /* no setup: the bundled store just appears */
  state.booting = true;
  state.pendingBoot = mode === "play" ? mode : null;
  status("compiling the runner…");
  if (state.worker) state.worker.terminate();
  state.worker = sendBoot(mode);
}

/* boot payload: firmware + drive + the play-launcher contract staging */
function sendBoot(mode) {
  const worker = spawnWorker();
  const disk = { ...state.drive };
  if (disk.kind === "tree") {
    disk.firmware = state.fwPartition || null;
    disk.staged = mode === "play" ? playStaging() : [];
  }
  worker.postMessage({ type: "boot", mode, firmware: state.firmware, disk });
  return worker;
}

/* vPod Play staging, per the launch/stop/return contract:
 * - Reprise/Extensions/play-launcher.rvx + play-usb-debug.rvx staged;
 * - Reprise/Data/Extensions/play-launcher/request = game id line;
 * - Reprise/Data/Extensions/usb-debug/.settings/0003 = 1 (debugging),
 *   0002 = 0 (disk mode), each 01 04 + int32 LE. */
function playStaging() {
  const game = state.game;
  if (!game) return [];
  const records = (a, b) => {
    const f = (n) => { const out = new Uint8Array(6); out[0] = 1; out[1] = 4; new DataView(out.buffer).setInt32(2, n, true); return out; };
    return [
      { volume: "Reprise/Data/Extensions/usb-debug/.settings/0003", host: "settings/0003", bytes: f(a) },
      { volume: "Reprise/Data/Extensions/usb-debug/.settings/0002", host: "settings/0002", bytes: f(b) },
    ];
  };
  return [
    { volume: "Reprise/Extensions/play-launcher.rvx", host: "extensions/play-launcher.rvx", bytes: null, url: "assets/extensions/play-launcher.rvx" },
    { volume: "Reprise/Extensions/play-usb-debug.rvx", host: "extensions/play-usb-debug.rvx", bytes: null, url: "assets/extensions/play-usb-debug.rvx" },
    { volume: "Reprise/Data/Extensions/play-launcher/active", host: "signals/active", bytes: new TextEncoder().encode(game.id + "\n") },
    ...records(1, 0),
  ];
}

/* ---------- the wheel ---------- */

class WheelGesture {
  constructor(el) {
    this.el = el;
    this.finger = null;
    this.start = null;
    this.moved = false;
    this.ringDown = false;
    this.lastAngle = 0;
    this.accum = 0;
    this.raw = 0;
    this.pad = 0;
    this.holdTimer = null;
    this.held = false;
    this.startButton = null;
    el.addEventListener("pointerdown", (e) => { e.preventDefault(); this.begin(e); });
    el.addEventListener("pointermove", (e) => this.move(e));
    el.addEventListener("pointerup", (e) => this.end(e));
    el.addEventListener("pointercancel", (e) => this.cancel(e));
  }

  geometry() {
    const r = this.el.getBoundingClientRect();
    return { cx: r.left + r.width / 2, cy: r.top + r.height / 2, radius: Math.min(r.width, r.height) / 2 };
  }
  angle(p) {
    const g = this.geometry();
    const a = Math.atan2(p.clientX - g.cx, g.cy - p.clientY) * 180 / Math.PI;
    return a < 0 ? a + 360 : a;
  }
  raw96(p) { return Math.min(95, Math.trunc(this.angle(p) / 3.75)); }
  static wire(raw) {
    const r = ((raw % 96) + 96) % 96;
    return ((r * 5 + 3) / 4) % 120;
  }
  button(p) {
    const g = this.geometry();
    const d = Math.hypot(p.clientX - g.cx, p.clientY - g.cy);
    if (d <= g.radius * 40 / 112 * 1.35) return "select";
    const a = (this.angle(p) + 45) % 360;
    return ["menu", "next", "play", "prev"][Math.floor(a / 90) % 4];
  }
  onRing(p) {
    const g = this.geometry();
    return Math.hypot(p.clientX - g.cx, p.clientY - g.cy) <= g.radius * 1.15;
  }
  isSelect(p) { return this.button(p) === "select"; }

  begin(e) {
    if (this.finger !== null) return;
    this.finger = e.pointerId;
    this.start = { x: e.clientX, y: e.clientY };
    this.moved = false;
    this.held = false;
    this.startButton = this.button(e);
    if (this.startButton !== "select" && this.onRing(e)) this.touchDown(this.wireOf(e));
    this.holdTimer = setTimeout(() => {
      if (!this.moved && this.startButton && this.startButton !== "select") {
        this.held = true;
        sendInput([KEY_BY_BUTTON[this.startButton][0]]);
      }
    }, 500);
  }
  wireOf(e) { this.raw = this.raw96(e); return WheelGesture.wire(this.raw); }
  touchDown(pos) { this.pad = pos; this.ringDown = true; this.accum = 0; this.frame(pos); }
  frame(pos) { sendInput([0x40, hex(pos >> 4), hex(pos & 15)]); }   /* "@xx" */
  detent(dir) {
    this.raw = (this.raw + dir + 96) % 96;
    this.frame(WheelGesture.wire(this.raw));
  }
  move(e) {
    if (e.pointerId !== this.finger) return;
    const travel = Math.hypot(e.clientX - this.start.x, e.clientY - this.start.y);
    if (travel > 15) this.moved = true;
    if (this.isSelect(e)) {
      if (this.ringDown) this.lift();
      this.accum = 0;
      return;
    }
    const a = this.angle(e);
    if (!this.ringDown) { this.touchDown(this.wireOf(e)); this.lastAngle = a; return; }
    let d = a - this.lastAngle;
    if (d > 180) d -= 360; else if (d < -180) d += 360;
    if (Math.abs(d) < 3.75 * 24) this.accum += d;
    this.lastAngle = a;
    let n = 0;
    while (Math.abs(this.accum) >= 3.75 && n < 6) {
      const dir = this.accum > 0 ? 1 : -1;
      this.accum -= dir * 3.75;
      this.detent(dir);
      n++;
    }
  }
  lift() {
    if (!this.ringDown) return;
    this.ringDown = false;
    sendInput(KEY.lift);
  }
  end(e) {
    if (e.pointerId !== this.finger) return;
    clearTimeout(this.holdTimer);
    this.finger = null;
    if (this.held) sendInput([KEY_BY_BUTTON[this.startButton][1]]);
    else if (!this.moved) this.click(this.startButton);
    if (this.ringDown) this.lift();
  }
  cancel(e) { if (e.pointerId === this.finger) this.end(e); }
  click(button) {
    if (button === "select") sendInput(KEY.select);
    else if (KEY_BY_BUTTON[button]) {
      const pair = KEY_BY_BUTTON[button];
      dispatchInput([pair[0]]);
      setTimeout(() => sendInput([pair[1]]), 180);
    }
  }
}

function hex(n) { return "0123456789abcdef"[n & 15]; }

const wheel = new WheelGesture($("wheel"));

/* The piezo tick: a quiet visual pulse; the sound is the guest's own PCM. */
function tickWheel() {
  const el = $("wheel");
  el.classList.remove("tick");
  void el.offsetWidth;
  el.classList.add("tick");
}

/* Hold switch */
$("hold").addEventListener("change", (e) => sendInput(e.target.checked ? KEY.holdOn : KEY.holdOff));

/* Keyboard fallback */
addEventListener("keydown", (e) => {
  if (e.target.tagName === "INPUT" || e.target.tagName === "SELECT") return;
  const map = { ArrowUp: KEY.menu, ArrowLeft: KEY.prev, ArrowRight: KEY.next, ArrowDown: KEY.play };
  const pair = map[e.key] || (e.key === "Enter" ? KEY.select : null);
  if (!pair) return;
  e.preventDefault();
  if (pair.length === 2) { sendInput([pair[0]]); setTimeout(() => sendInput([pair[1]]), 120); }
  else sendInput(pair);
});

/* ---------- audio ---------- */

const audio = {
  ctx: null, node: null, backlog: 0, starved: 0,
  unlock() {
    if (this.ctx) { if (this.ctx.state === "suspended") this.ctx.resume(); return; }
    try {
      this.ctx = new AudioContext({ latencyHint: "interactive" });
    } catch (err) { logLine("audio: " + err.message, true); return; }
    fetch("audio-worklet.js").then((r) => r.text()).then((code) => {
      const url = URL.createObjectURL(new Blob([code], { type: "text/javascript" }));
      return this.ctx.audioWorklet.addModule(url).then(() => URL.revokeObjectURL(url));
    }).then(() => {
      this.node = new AudioWorkletNode(this.ctx, "vpod-speaker", {
        numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
      });
      this.node.port.onmessage = (e) => {
        this.backlog = e.data.backlog;
        if (e.data.starved) this.starved += e.data.starved;
      };
      this.node.connect(this.ctx.destination);
    }).catch((err) => logLine("audio: " + err.message, true));
  },
  push(pcm) { if (this.node) this.node.port.postMessage({ pcm }, [pcm]); },
  meters() {
    if (!this.node) return "—";
    return Math.round(this.backlog / 4) + " f" + (this.starved ? " ⚠" + this.starved : "");
  },
};

/* ---------- guest events done; now the drive ---------- */

const DRIVE_KINDS = { tree: "tree", image: "image" };

async function pickFolder() {
  if (!window.showDirectoryPicker) {
    logLine("This browser cannot assign a folder — using the demo store instead.", true);
    return demoStore();
  }
  let dir;
  try { dir = await showDirectoryPicker({ mode: "readwrite", id: "vpod-drive" }); }
  catch { return; }
  status("Reading the drive folder…");
  const files = [];
  const total = await walkHandle(dir, "", files);
  state.drive = {
    kind: "tree", label: dir.name, files, totalBytes: total, handle: dir,
    capacityMB: Math.max(4096, Math.ceil(total / 1048576) + 1024),
    freeMB: Math.max(64, Math.ceil(total / 1048576) + 1024),
  };
  logLine(`drive: ${dir.name} — ${files.length} files, ${fmtBytes(total)}, streamed in place (no copy)`);
  status("Drive assigned: " + dir.name);
  powerOn();
}

async function walkHandle(dir, prefix, out) {
  let total = 0;
  for (const entry of dir.values()) {
    if (entry.kind === "directory") {
      total += await walkHandle(entry, prefix + entry.name + "/", out);
    } else {
      const file = await entry.getFile();
      out.push({ path: prefix + entry.name, file, size: file.size });
      total += file.size;
    }
  }
  return total;
}

function pickImage(file) {
  state.drive = { kind: "image", label: file.name, file, totalBytes: file.size };
  logLine("disk image: " + file.name);
  status("Disk image: " + file.name);
  powerOn();
}

/* ---------- the bundled demo store (streams into OPFS) ---------- */

const DEMO = { manifest: null, ready: false };

async function demoStore() {
  if (DEMO.ready && state.drive?.kind === "tree") return state.drive;
  status("Fetching the demo store…");
  const res = await fetch("demo-store/manifest.json");
  if (!res.ok) throw new Error("no demo store on this host (" + res.status + ")");
  const manifest = await res.json();
  DEMO.manifest = manifest;
  const root = await navigator.storage.getDirectory();
  const store = await root.getDirectoryHandle("vpod-demo", { create: true });
  const total = manifest.files.reduce((n, f) => n + (f.bytes ?? f.size), 0);
  Progress.begin("demo", "Demo store · " + manifest.files.length + " files, " + fmtBytes(total));
  let got = 0, t0 = performance.now();
  const files = [];
  for (const entry of manifest.files) {
    const path = entry.path;
    const data = await Fetch.withProgress("demo:" + path, "demo-store/" + path, () => {});
    got += entry.bytes ?? entry.size;
    const blob = new Blob([data]);
    const where = await mkpath(store, path);
    const fh = await where.getFileHandle(path.split("/").pop(), { create: true });
    const w = await fh.createWritable();
    await w.write(blob);
    await w.close();
    const file = await fh.getFile();
    Progress.tick("demo", { got, total, speed: got / ((performance.now() - t0) / 1000) });
    files.push({ path, file, size: entry.bytes ?? entry.size });
  }
  Progress.tick("demo", { got: total, total, done: true });
  state.drive = {
    kind: "tree", label: "demo store", files, totalBytes: total, opfs: store,
    capacityMB: Math.max(4096, Math.ceil(total / 1048576) + 2048),
    freeMB: 2048,
  };
  DEMO.ready = true;
  logLine(`demo store: ${files.length} files, ${fmtBytes(total)} into browser storage (OPFS)`);
  return state.drive;
}

async function mkpath(dir, path) {
  const parts = path.split("/");
  let at = dir;
  for (const part of parts.slice(0, -1)) at = await at.getDirectoryHandle(part, { create: true });
  return at;
}

/* Import dropped files into the store: songs, videos, game zips, whatever
 * the guest can read. Written into iPod_Control/Import (folder-sync) or
 * Reprise/Games for .zip game packages. */
async function importFiles(fileList) {
  const drive = state.drive;
  if (!drive || drive.kind !== "tree") return;
  for (const file of fileList) {
    const name = file.name.toLowerCase();
    let where = "iPod_Control/Import/" + file.name;
    if (name.endsWith(".zip") && (name.includes("game") || /\[\d+\]/.test(file.name))) {
      /* a game package: unpack and install into Reprise/Games */
      const entries = await unzip(new Uint8Array(await file.arrayBuffer()));
      const game = entries.find((e) => e.name.endsWith("Manifest.plist"));
      const gameId = game ? game.name.split("/").slice(-2, -1)[0] : file.name.replace(/\.zip$/i, "");
      for (const e of entries) {
        const path = "Reprise/Games/" + gameId + "/" + e.name.replace(/^Reprise\/Games\/[^/]+\//, "");
        await opfsWrite(drive.opfs, path, e.bytes);
      }
      logLine("installed " + gameId + " into the store (drag-and-drop import)");
      continue;
    }
    await opfsWrite(drive.opfs, where, new Uint8Array(await file.arrayBuffer()));
    logLine("imported " + file.name + " into iPod_Control/Import (the guest's folder-sync picks it up)");
  }
  if (drive.kind === "tree") state.drive = await refreshHandle(drive.opfs, drive);
}

async function opfsWrite(root, path, bytes) {
  const dir = await mkpath(root, path);
  const fh = await dir.getFileHandle(path.split("/").pop(), { create: true });
  const w = await fh.createWritable();
  await w.write(await fh.getFile().then((f) => f.size ? f : null).catch(() => null) ?? new Blob([bytes]));
  await w.close();
}

async function refreshHandle(root, drive) {
  const files = [];
  const total = await walkOPFS(root, "", files);
  return { ...drive, files, totalBytes: total };
}

async function walkOPFS(dir, prefix, out) {
  let total = 0;
  for (const [name, handle] of dir.entries()) {
    const path = prefix + name;
    if (handle.kind === "directory") total += await walkOPFS(handle, path + "/", out);
    else { const file = await handle.getFile(); out.push({ path, file, size: file.size }); }
  }
  return total;
}

/* ---------- firmware ---------- */

const FIRMWARE = {
  reprise: { label: "RepriseOS 0.5.5 (classic)", file: "assets/firmware/reprise.bin" },
  osos: { label: "iPod classic 2.0.5 (Apple stock)", file: "assets/firmware/osos.bin" },
  rockbox: { label: "Rockbox 4.0 (ipod6g)", file: "assets/firmware/rockbox.bin" },
  podbox: { label: "PodBox (fork)", file: "assets/firmware/podbox.bin" },
  rockpod: { label: "RockPod (fork)", file: "assets/firmware/rockpod.bin" },
};

async function loadFirmware() {
  const key = $("firmware").value;
  if (state.firmware && state.firmwareName === key) return true;
  try {
    const id = "fw-" + key;
    Progress.begin(id, FIRMWARE[key].label);
    state.firmware = await Fetch.withProgress(FIRMWARE[key].label, FIRMWARE[key].file, (s) => Progress.tick(id, s));
    return true;
  } catch (err) {
    logLine("no " + key + " body on the server (" + err.message + ") — pick one below", true);
    return false;
  }
}

async function pickFirmware(file) {
  state.firmware = new Uint8Array(await file.arrayBuffer());
  state.firmwareName = "picked:" + file.name;
  logLine(`firmware: ${file.name} (${fmtBytes(file.size)})`);
}

let fwPartition = null;
async function pickFwPartition(file) {
  fwPartition = file;
  logLine(`firmware partition: ${file.name} (${fmtBytes(file.size)}) — staged for the drive`);
}

/* ---------- boot orchestration ---------- */

async function powerOn() {
  if (state.booting || state.booted) return;
  if (state.xp === "vpod") {
    if (!state.firmware && !(await loadFirmware())) return;
    if (!state.drive) return;
    await boot("vpod");
  }
}

/* ---------- the shelf ---------- */

const GAMES_DIR = "Reprise/Games";

async function loadCatalog() {
  if (state.catalog.games.length) return state.catalog;
  try { state.catalog = await (await fetch("games/catalog.json")).json(); }
  catch { logLine("no bundled catalogue on this host", true); }
  return state.catalog;
}

async function renderShelf() {
  const shelf = $("shelf");
  shelf.textContent = "";
  const catalog = await loadCatalog();
  if (!catalog.games.length) { shelf.append(hintCard("No catalogue here", "This host has no bundled games.")); return; }
  for (const g of catalog.games) shelf.append(gameCard(g));
}

function hintCard(title, text) {
  const div = document.createElement("div");
  div.className = "hint";
  const strong = document.createElement("strong");
  strong.textContent = title;
  const span = document.createElement("span");
  span.textContent = text;
  div.append(strong, span);
  return div;
}

function gameCard(g) {
  const card = document.createElement("button");
  card.className = "game";
  card.type = "button";
  const art = document.createElement("img");
  art.alt = "";
  art.loading = "lazy";
  art.onerror = () => { art.src = tileFor(g.name); art.onerror = null; };
  art.src = "games/icons/" + g.id + ".png";
  const meta = document.createElement("div");
  meta.className = "meta";
  const strong = document.createElement("strong");
  strong.textContent = g.name;
  const small = document.createElement("span");
  small.textContent = [g.developer || g.publisher, g.version && "v" + g.version, g.source, g.size && fmtBytes(g.size)].filter(Boolean).join(" · ");
  meta.append(strong, small);
  card.append(art, g.meta = meta);
  card.addEventListener("click", () => launch(g));
  return card;
}

function tileFor(name) {
  const initials = (name || "?").replace(/[^A-Za-z0-9]/g, "").slice(0, 2).toUpperCase() || "··";
  const svg = `<svg xmlns='http://www.w3.org/2000/svg' width='88' height='88'>
    <rect width='88' height='88' rx='14' fill='#e9e9ee'/>
    <text x='44' y='56' font-family='Helvetica' font-size='30' font-weight='700'
      text-anchor='middle' fill='#7a7a82'>${initials}</text></svg>`;
  return "data:image/svg+xml," + encodeURIComponent(svg);
}

async function launch(g) {
  if (state.installing) { logLine("a game is already being staged (" + state.installing.name + ")", true); return; }
  if (!state.drive) { try { await demoStore(); } catch (err) { logLine("demo store: " + err.message, true); return; } }
  state.game = g;
  status("Staging " + g.name + "…");
  let bytes = null;
  const pack = state.catalog.packages.find((p) => p.id === g.id);
  if (pack) {
    const id = "pkg-" + g.id;
    Progress.begin(id, "Download " + g.name + " · " + fmtBytes(pack.size || 0));
    try {
      bytes = await Fetch.withProgress(g.name, pack.url, (s) => Progress.tick(id, s));
    } catch (err) { Progress.fail(id, "download failed: " + err.message); state.game = null; return; }
  }
  /* assemble the Play drive tree from the package (or the drive's own copy) */
  const files = [];
  if (bytes) {
    let entries;
    try { entries = await unzip(bytes); }
    catch (err) { Progress.fail("pkg", "not a zip package: " + err.message); state.game = null; return; }
    const base = entries.find((e) => /Manifest\.plist$/.test(e.name));
    const gameId = base ? base.name.replace(/^\/?Reprise\/Games\//, "").split("/")[0] : g.id;
    for (const e of entries) {
      if (e.dir) continue;
      const path = "Reprise/Games/" + gameId + "/" + e.name.replace(/^\/?Reprise\/Games\/[^/]+\//, "");
      files.push({ path, blob: new Blob([e.bytes]), size: e.bytes.length });
    }
  }
  /* contract staging happens in the worker (staged entries) */
  boot("play").then(() => playNavigate(g));
}

/* The launch contract's menu automation: Extras (main menu row 4) >
 * Games (Extras row 4) > the game's row in the sorted Games list. One
 * wheel detent = one row, 0.55 s apart; a GAME_LIFE(1) event ends the
 * walk and reveals the game surface. A hook miss falls back to the
 * host shelf (the contract's rule). */
function playNavigate(game) {
  const D = 550;                       /* ms between detents */
  const down = () => sendInput([0x40, "0", "a"]);          /* ring detent down */
  const click = () => sendInput(KEY.select);
  const run = (steps, at) => steps.forEach((step, i) => setTimeout(step, at + i * D));
  let at = 1400;                       /* let the boot settle */
  run([down, down, down, down, click], at); at += 5 * D + 1200;   /* Extras */
  run([down, down, down, down, click], at); at += 5 * D + 1200;   /* Games */
  run([click], at);                    /* row 0: the staged game is the only bundle */
  console.info("play: menu walk sent for " + game.name);
}

/* vPod Play shows only the game surface; the shelf is the host UI. */
function showGameSurface(g) {
  $("gameTitle").textContent = g ? g.name : "";
  $("device").classList.add("in-game");
  $("leaveGame").hidden = false;
}

function backToShelf() {
  if (state.worker) { state.worker.terminate(); state.worker = null; }
  state.booted = false;
  state.booting = false;
  state.pendingBoot = null;
  state.game = null;
  $("lamp").classList.remove("on");
  $("screenOff").classList.remove("dim");
  $("device").classList.remove("in-game");
  $("leaveGame").hidden = true;
  renderShelf();
  status("game shelf");
}

function revealGame() { $("device").classList.add("live"); }

/* ---------- experience switcher ---------- */

function showXp(xp) {
  state.xp = xp;
  localStorage.setItem("vpod.xp", xp);
  document.body.classList.toggle("play", xp === "play");
  for (const el of document.querySelectorAll(".xp-switch button"))
    el.setAttribute("aria-pressed", String(el.dataset.xp === xp));
  if (xp === "play") {
    renderShelf();
    if (!state.booted && !state.booting) boot("play").catch(() => {});
  }
}

/* ---------- wire up ---------- */

function wire() {
  $("pickDrive").addEventListener("click", pickFolder);
  $("diskImage").addEventListener("change", (e) => e.target.files[0] && pickImage(e.target.files[0]));
  $("fwPartition").addEventListener("change", (e) => e.target.files[0] && pickFwPartition(e.target.files[0]));
  $("firmwareFile").addEventListener("change", (e) => e.target.files[0] && pickFirmwareFile(e.target.files[0]));
  $("demoStore").addEventListener("click", () => demoStore().then(powerOn).catch((err) => logLine("demo store: " + err.message, true)));
  $("dropZone").addEventListener("change", (e) => importFiles(e.target.files).catch((err) => logLine("import: " + err.message, true)));
  $("leaveGame").addEventListener("click", backToShelf);
  for (const el of document.querySelectorAll(".xp-switch button"))
    el.addEventListener("click", () => showXp(el.dataset.xp));
  const drop = $("dropZone");
  ["dragover", "dragenter"].forEach((t) => document.addEventListener(t, (e) => { e.preventDefault(); drop.classList.add("over"); }));
  ["dragleave", "drop"].forEach((t) => document.addEventListener(t, (e) => { e.preventDefault(); drop.classList.remove("over"); }));
  document.addEventListener("drop", (e) => { if (e.dataTransfer?.files?.length) importFiles(e.dataTransfer.files); });
  window.addEventListener("pointerdown", () => audio.unlock(), { once: true });
  showXp(state.xp);
}

wire();
