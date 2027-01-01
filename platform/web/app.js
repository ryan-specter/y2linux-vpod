/* vPod web: page controller. Two experiences share one runner: vPod (the
 * whole iPod) and vPod Play (the game shelf). The runner boots in a worker;
 * frames, PCM and guest events arrive as messages; control bytes go back on
 * the same wire protocol the native front ends use. */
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
  experience: localStorage.getItem("vpod.xp") || "vpod",
  drive: null,             /* {kind:"tree"|"image", label, files?, file?, totalBytes} */
  firmware: null,
  firmwareName: "",
  firmwarePicker: null,
  booted: false,
  booting: false,
  play: null,              /* the game Play launched */
  games: [],
};

/* ---------- console pane ---------- */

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

/* ---------- worker ---------- */

function spawnWorker() {
  const worker = new Worker("worker.js");
  worker.onmessage = onWorkerMessage;
  worker.onerror = (e) => logLine("worker: " + (e.message || "error"), true);
  return worker;
}

function sendInput(bytes) {
  if (state.worker) state.worker.postMessage({ type: "input", bytes: Array.from(bytes) });
}

function onWorkerMessage(event) {
  const msg = event.data || {};
  switch (msg.type) {
    case "frame": paintFrame(msg); break;
    case "audio": audio.push(msg.pcm); break;
    case "event": guestEvent(msg.kind, msg.value); break;
    case "log": logLine(msg.text, msg.error); break;
    case "status": status(msg.text); logLine(msg.text); break;
    case "beat": onBeat(msg); break;
    case "fail":
      state.booting = false;
      status(msg.text);
      logLine(msg.text, true);
      break;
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
    dst[o + 1] = ((v >> 5) & 63) * 255 / 63 | 0;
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
    const now = performance.now();
    this.times.push(now);
    while (this.times.length > 121) this.times.shift();
  },
  stats() {
    const t = this.times, n = t.length - 1;
    if (n < 4) return { fps: 0, median: 0, p95: 0 };
    const gaps = [];
    for (let i = 1; i <= n; i++) gaps.push(t[i] - t[i - 1]);
    gaps.sort((a, b) => a - b);
    return {
      fps: 1000 * n / (t[n] - t[0]),
      median: gaps[n >> 1],
      p95: gaps[Math.min(n - 1, Math.floor(n * 0.95))],
    };
  },
};

let lastBeat = null;
let speedEma = 0;

function onBeat(msg) {
  if (lastBeat) {
    const guestMs = (msg.guest_us - lastBeat.guest_us) / 1000;
    const wallMs = msg.wall_ms - lastBeat.wall_ms;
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
  $("meterSpeed").textContent = speedEma ? (speedEma * 100).toFixed(0) + "%" : "—";
  $("meterAudio").textContent = audio.meters();
}, 500);

/* ---------- guest events ---------- */

function guestEvent(kind, value) {
  if (kind === 1) tickWheel();                       /* piezo click */
  else if (kind === 2) $("meterVolume").textContent = (value & 0xffff) === 0xffff
    ? "muted" : ((value & 0xffff) / 100).toFixed(1) + " dB";
  else if (kind === 8) $("meterClicker").textContent = value ? "on" : "off";
  else if (kind === 9) $("nowPlaying").textContent = "track #" + value;
  else if (kind === 10) $("meterPlaystate").textContent = value ? "playing" : "paused";
  else if (kind === 7 && value === 0 && state.experience === "play" && state.play) leaveGame();
}

/* ---------- the click wheel ---------- */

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
    if (d <= g.radius * 40 / 112 * 1.6) return "select";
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
  frame(pos) { sendInput([0x40, hex(pos >> 4), hex(pos & 15)]); }  /* "@xx" */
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
    if (Math.abs(d) < 90) this.accum += d;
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
  cancel(e) {
    if (e.pointerId !== this.finger) return;
    this.end(e);
  }
  click(button) {
    if (button === "select") sendInput(KEY.select);
    else if (KEY_BY_BUTTON[button]) {
      const pair = KEY_BY_BUTTON[button];
      sendInput([pair[0]]);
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
$("hold").addEventListener("change", (e) =>
  sendInput(e.target.checked ? KEY.holdOn : KEY.holdOff));

/* Keyboard fallback */
addEventListener("keydown", (e) => {
  if (e.target.tagName === "INPUT" || e.target.tagName === "SELECT") return;
  const map = { ArrowUp: KEY.menu, ArrowLeft: KEY.prev, ArrowRight: KEY.next, ArrowDown: KEY.play };
  const pair = map[e.key] || (e.key === "Enter" || e.key === " " ? KEY.select : null);
  if (!pair) return;
  e.preventDefault();
  if (pair.length === 2) { sendInput([pair[0]]); setTimeout(() => sendInput([pair[1]]), 120); }
  else sendInput(pair);
});

/* ---------- audio ---------- */

const audio = {
  ctx: null, node: null, backlog: 0, starved: 0,
  async unlock() {
    if (this.ctx) {
      if (this.ctx.state === "suspended") await this.ctx.resume();
      return;
    }
    this.ctx = new AudioContext({ latencyHint: "interactive" });
    const res = await fetch("audio-worklet.js");
    const url = URL.createObjectURL(new Blob([await res.text()], { type: "text/javascript" }));
    await this.ctx.audioWorklet.addModule(url);
    URL.revokeObjectURL(url);
    this.node = new AudioWorkletNode(this.ctx, "vpod-speaker", {
      numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
    });
    this.node.port.onmessage = (e) => {
      this.backlog = e.data.backlog;
      if (e.data.starved) this.starved += e.data.starved;
    };
    this.node.connect(this.ctx.destination);
  },
  push(pcm) {
    if (this.node) this.node.port.postMessage({ pcm }, [pcm]);
  },
  meters() {
    if (!this.node) return "—";
    return Math.round(this.backlog / 4) + " f" + (this.starved ? " ⚠" + this.starved : "");
  },
};

/* ---------- the drive ---------- */

const DOT_PROBES = [".vpod", ".rockbox", ".rockbox-rockpod", ".vpod-store", ".vpod-folder-drive"];

async function assignFolder() {
  if (!window.showDirectoryPicker) {
    logLine("This browser cannot assign a folder (no File System Access API). Use Chrome, Edge, or Safari 18+.");
    return;
  }
  let dir;
  try { dir = await showDirectoryPicker({ mode: "readwrite", id: "vpod-drive" }); }
  catch { return; }
  status("Reading the drive folder…");
  const files = [];
  const total = await walkHandle(dir, "", files);
  const mb = Math.ceil(total / 1048576);
  state.drive = {
    kind: "tree", label: dir.name, files, totalBytes: total, handle: dir,
    capacityMB: Math.max(4096, mb + 1024),
    freeMB: Math.max(64, mb + 1024),
  };
  logLine(`drive: ${dir.name} — ${files.length} files, ${fmtMB(total)}, streamed in place (no copy)`);
  status("Drive assigned: " + dir.name);
  refreshShelf();
}

async function walkHandle(dir, prefix, out) {
  let total = 0;
  for await (const entry of dir.values()) {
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
  logLine("disk image: " + file.name + " (" + fmtMB(file.size) + ")");
  status("Disk image: " + file.name);
}

function fmtMB(bytes) { return (bytes / 1048576).toFixed(0) + " MB"; }

/* ---------- firmware ---------- */

const FIRMWARE_ALIAS = {
  reprise: "/assets/firmware/reprise.bin",
  reprise: "/assets/firmware/reprise.bin",
  osos: "/assets/firmware/osos.bin",
};

async function loadFirmware() {
  const system = $("system").value;
  if (state.firmware && state.firmwareName === system) return true;
  try {
    const res = await fetch(FIRMWARE_ALIAS[system]);
    if (!res.ok) throw new Error("HTTP " + res.status);
    state.firmware = new Uint8Array(await res.arrayBuffer());
    state.firmwareName = system;
    logLine(`firmware: ${system} body, ${fmtMB(state.firmware.length)} (served by the local test server)`);
    return true;
  } catch (err) {
    logLine(`no ${system} body on the server (${err.message}) — pick one below`, true);
    return false;
  }
}

async function pickFirmware(file) {
  state.firmware = new Uint8Array(await file.arrayBuffer());
  state.firmwareName = "picked:" + file.name;
  logLine(`firmware: ${file.name} (${fmtMB(file.size)})`);
}

/* ---------- firmware partition for folder drives ---------- */

let fwPartition = null;

async function pickFwPartition(file) {
  fwPartition = file;
  logLine(`firmware partition: ${file.name} (${fmtMB(file.size)}) — staged for the drive`);
}

/* ---------- boot ---------- */

async function boot(mode) {
  if (state.booting) return;
  if (state.booted) { logLine("already booted"); return; }
  if (!state.firmware && !(await loadFirmware())) return;
  if (!state.drive) { logLine("assign a drive folder or pick a disk image first"); return; }
  state.booting = true;
  status("compiling the runner…");
  if (!state.worker) state.worker = spawnWorker();
  const disk = { ...state.drive };
  if (disk.kind === "tree") {
    disk.firmware = fwPartition;
    disk.staged = mode === "play" ? playStaging() : [];
  }
  state.worker.postMessage({
    type: "boot",
    mode,
    firmware: state.firmware,
    disk,
  });
}

/* vPod Play stages two things over the guest's own manifest: the play-launch
 * extension (when the drive does not already carry it) and the launch request
 * the extension reads at boot — the same staging the vPod Play host does. */
function playStaging() {
  if (!state.play) return [];
  const staged = [];
  if (PLAY_LAUNCHER_RVX) {
    staged.push({
      volume: "Reprise/Extensions/play-launcher.rvx",
      host: "ext/play-launcher.rvx",
      bytes: PLAY_LAUNCHER_RVX,
    });
  }
  staged.push({
    volume: "Reprise/Data/Extensions/play-launcher/request",
    host: "ext/request",
    bytes: new TextEncoder().encode(state.play.id + "\n"),
  });
  return staged;
}

function leaveGame() {
  state.play = null;
  showExperience("play");
}

/* ---------- the shelf ---------- */

const GAMES_DIR = "Reprise/Games";
const PLAY_LAUNCHER_RVX = null; /* filled at build time when staged locally */

async function refreshShelf() {
  const shelf = $("shelf");
  shelf.textContent = "";
  const games = [];
  if (state.drive && state.drive.kind === "tree") {
    for (const f of state.drive.files) {
      if (!f.path.startsWith(GAMES_DIR) || !f.path.endsWith("Manifest.plist")) continue;
      const folder = f.path.slice(GAMES_DIR.length + 1, f.path.length - "/Manifest.plist".length);
      games.push({
        id: folder,
        folder,
        manifestHandle: f,
        drive: state.drive,
      });
    }
  }
  for (const g of games) {
    await describeGame(g);
    shelf.append(gameCard(g));
  }
  if (!games.length) {
    shelf.append(hintCard("No games on this drive",
      "Games live in Reprise/Games on the drive. Assign a drive with games, or add some below."));
  }
  state.games = games;
}

/* Name, publisher and icon, read from the game's own files: Manifest.plist
 * first, then the built-in catalogue for the names Apple never wrote. */
async function describeGame(g) {
  g.name = g.folder;
  g.publisher = "";
  g.version = "";
  g.source = /^[0-9]+$/.test(g.folder) ? "Apple click-wheel game" : "RepriseOS homebrew";
  try {
    const text = await (await g.manifestHandle.getFile()).text();
    g.name = (matchPlistKey(text, "Name") || g.name).trim();
    g.publisher = (matchPlistKey(text, "Author") || matchPlistKey(text, "Publisher") || "").trim();
    g.version = (matchPlistKey(text, "Version") || "").trim();
    g.executable = matchPlistKey(text, "ExecutablePath");
    g.artwork = matchPlistKey(text, "LaunchingArtwork");
  } catch { /* manifest unreadable: keep the folder name */ }
  const known = CATALOG[g.id];
  if (known) {
    if (!g.name || g.name === g.folder) g.name = known.name;
    g.source = known.source;
  }
}

function matchPlistKey(text, key) {
  const re = new RegExp(`<key>${key}</key>\\s*<string>([^<]*)</string>`);
  const m = text.match(re);
  return m ? m[1] : "";
}

/* The built-in catalogue, generated from the click-wheel catalog at build
 * time; served next to the page. */
let CATALOG = {};
fetch("games/catalog.json").then((r) => (r.ok ? r.json() : {}))
  .then((j) => { CATALOG = j.games || {}; })
  .catch(() => {});

function hintCard(title, text) {
  const div = document.createElement("div");
  div.className = "hint";
  div.innerHTML = `<strong></strong><span></span>`;
  div.firstElementChild.textContent = title;
  div.lastElementChild.textContent = text;
  return div;
}

async function gameCard(g) {
  const card = document.createElement("button");
  card.className = "game";
  card.type = "button";
  const art = document.createElement("img");
  art.alt = "";
  art.loading = "lazy";
  art.src = await artworkFor(g);
  const meta = document.createElement("div");
  meta.className = "meta";
  const strong = document.createElement("strong");
  strong.textContent = g.name;
  const small = document.createElement("span");
  small.textContent = [g.publisher, g.version && "v" + g.version, g.source].filter(Boolean).join(" · ");
  meta.append(strong, small);
  card.append(art, g.meta = meta);
  card.addEventListener("click", () => launch(g));
  return card;
}

async function artworkFor(g) {
  try {
    const drive = state.drive;
    const base = `${GAMES_DIR}/${g.folder}`;
    const wanted = g.artwork || "iTunesArtwork";
    const entry = drive.files.find((f) => f.path === `${base}/${wanted}`);
    if (entry) return URL.createObjectURL(await entry.file);
  } catch { /* fall through to the drawn tile */ }
  const initials = g.name.replace(/[^A-Za-z0-9]/g, "").slice(0, 2).toUpperCase() || "·?";
  const svg = `<svg xmlns='http://www.w3.org/2000/svg' width='88' height='88'>
    <rect width='88' height='88' rx='10' fill='#e9e9ee'/>
    <text x='44' y='55' font-family='Helvetica' font-size='34' font-weight='700'
      text-anchor='middle' fill='#7a7a82'>${initials}</text></svg>`;
  return "data:image/svg+xml," + encodeURIComponent(svg);
}

async function launch(g) {
  logLine(`play: launching ${g.name} (${g.id}) — booting straight into it`);
  state.play = g;
  await boot("play");
}

/* Add more: fetch a package, unpack it in the page, install it into the
 * assigned drive folder. Requires the drive to be writable. */
async function addMore() {
  if (!state.drive || state.drive.kind !== "tree" || !state.drive.handle) {
    logLine("Add more needs an assigned drive folder (writable).", true);
    return;
  }
  let catalog;
  try { catalog = await (await fetch("games/catalog.json")).json(); }
  catch { logLine("no catalogue served here", true); return; }
  const pick = catalog.packages || [];
  if (!pick.length) { logLine("catalogue has no packages", true); return; }
  const choice = pick[pickCursor++ % pick.length];
  logLine(`installing ${choice.name} (${fmtMB(choice.size)}) from ${choice.url}`);
  try {
    const bytes = new Uint8Array(await (await fetch(choice.url)).arrayBuffer());
    const entries = await unzip(bytes);
    const dir = await state.drive.handle.getDirectoryHandle("Reprise", { create: true });
    const gamesDir = await dir.getDirectoryHandle("Games", { create: true });
    const gameDir = await gamesDir.getDirectoryHandle(choice.id, { create: true });
    for (const entry of entries) {
      if (entry.dir) continue;
      const path = entry.name.replace(/^\/+/, "").split("/");
      let at = gameDir;
      for (const part of path.slice(0, -1)) at = await at.getDirectoryHandle(part, { create: true });
      const fh = await at.getFileHandle(path[path.length - 1], { create: true });
      const w = await fh.createWritable();
      await w.write(entry.bytes);
      await w.close();
    }
    logLine(`installed ${choice.name} — refresh the shelf to see it`);
    refreshShelf();
  } catch (err) {
    logLine("install failed: " + err.message, true);
  }
}
let pickCursor = 0;

/* A small zip reader: central directory + STORE or deflate-raw entries,
 * enough for the game packages. */
async function unzip(bytes) {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  let eocd = -1;
  for (let i = bytes.length - 22; i >= Math.max(0, bytes.length - 65558); i--) {
    if (view.getUint32(i, true) === 0x06054b50) { eocd = i; break; }
  }
  if (eocd < 0) throw new Error("not a zip file");
  const count = view.getUint16(eocd + 10, true);
  let at = view.getUint32(eocd + 16, true);
  const out = [];
  for (let i = 0; i < count; i++, at += 46) {
    const method = view.getUint16(at + 10, true);
    const csize = view.getUint32(at + 20, true);
    const nameLen = view.getUint16(at + 28, true);
    const extraLen = view.getUint16(at + 30, true);
    const commentLen = view.getUint16(at + 32, true);
    const localAt = view.getUint32(at + 42, true);
    const name = new TextDecoder().decode(bytes.subarray(at + 46, at + 46 + nameLen));
    const localName = view.getUint16(localAt + 26, true);
    const localExtra = view.getUint16(localAt + 28, true);
    const dataStart = localAt + 30 + localName + localExtra;
    const compressed = bytes.subarray(dataStart, dataStart + csize);
    let plain;
    if (method === 0) plain = compressed.slice();
    else if (method === 8) plain = new Uint8Array(await inflateRaw(compressed));
    else throw new Error("zip method " + method + " unsupported");
    out.push({ name, bytes: plain });
  }
  return out;
}

async function inflateRaw(bytes) {
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream("deflate-raw"));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

/* ---------- experience switcher ---------- */

function showExperience(xp) {
  state.experience = xp;
  localStorage.setItem("vpod.xp", xp);
  document.body.classList.toggle("play", xp === "play");
  document.body.classList.toggle("booted", xp === "play" && state.play != null ? false : state.booted);
  for (const el of document.querySelectorAll(".xp-switch button"))
    el.setAttribute("aria-pressed", String(el.dataset.xp === xp));
}

/* ---------- wire up ---------- */

function wire() {
  $("assignDrive").addEventListener("click", assignFolder);
  $("imageFile").addEventListener("change", (e) => e.target.files[0] && pickImage(e.target.files[0]));
  $("fwPartition").addEventListener("change", (e) => e.target.files[0] && pickFwPartition(e.target.files[0]));
  $("firmwareFile").addEventListener("change", (e) => e.target.files[0] && pickFirmware(e.target.files[0]));
  $("bootBtn").addEventListener("click", () => boot("vpod"));
  document.querySelectorAll(".xp-switch button").forEach((el) =>
    el.addEventListener("click", () => showExperience(el.dataset.xp)));
  showExperience(state.experience);
}

wire();
