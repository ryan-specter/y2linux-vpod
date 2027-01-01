/* vPod web: page controller. Two experiences share one runner: vPod (the
 * whole iPod) and vPod Play (the game shelf). The runner boots in a worker;
 * frames, PCM and guest events arrive as messages; control bytes go back on
 * the same wire protocol the native front ends use. */
'use strict';

const $ = (id) => document.getElementById(id);
const CONFIG = (typeof window !== "undefined" && window.VPOD_WEB_CONFIG) || {};
const STORE_BUILD = CONFIG.storeBuild === true;
const core = (typeof window !== "undefined" && window.VPODWebCore) || null;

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
  experience: "play",
  drive: null,             /* {kind:"tree"|"image", label, files?, file?, totalBytes} */
  firmware: null,
  firmwareName: "",
  firmwareSystem: "",
  importedClassicFirmware: null, /* store builds: user's own RepriseOS .bin / 2.0.5 .zip */
  firmwarePicker: null,
  booted: false,
  booting: false,
  play: null,              /* the game Play launched */
  virtualGames: [],        /* local ZIP games imported without a folder drive */
  games: [],
  catalog: { games: [], packages: [], metadata: {}, byId: {} },
  updating: false,
};

const EXCLUDED_EXTENSIONS = [
  "wifi", "bluetooth", "y2-radio", "y2-tvout", "usb-sync-charge", "youtube-music",
  "power-off", "reprise-update", "ext-diag", "extension-manager", "usb-debug",
  "iap-auth-bypass", "battery-percentage",
];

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

/* ---------- downloads: progress bar, speed and ETA ---------- */

function fmtBytes(n) {
  const v = Number(n) || 0;
  if (v >= 1048576) return (v / 1048576).toFixed(v >= 10485760 ? 1 : 2) + " MB";
  if (v >= 1024) return (v / 1024).toFixed(0) + " KB";
  return v + " B";
}
function fmtRate(bps) { return fmtBytes(bps || 0) + "/s"; }
function fmtEta(sec) {
  if (!isFinite(sec) || sec < 0) return "—";
  const s = Math.ceil(sec);
  if (s < 60) return s + "s";
  return Math.floor(s / 60) + "m " + String(s % 60).padStart(2, "0") + "s";
}
let transferGen = 0;
let transferHideTimer = null;
function transferShow(label) {
  const box = $("transfer");
  if (!box) return 0;
  if (transferHideTimer) { clearTimeout(transferHideTimer); transferHideTimer = null; }
  const gen = ++transferGen;
  box.hidden = false;
  box.classList.remove("error", "done");
  $("transferLabel").textContent = label;
  $("transferDetail").textContent = "starting…";
  const bar = $("transferBar");
  bar.style.width = "0%";
  bar.classList.add("unknown");
  return gen;
}
function transferUpdate(gen, label, loaded, total, started) {
  if (gen !== transferGen || !$("transfer")) return;
  const secs = Math.max((performance.now() - started) / 1000, 0.001);
  const rate = loaded / secs;
  const pct = total > 0 ? Math.min(100, (loaded / total) * 100) : 0;
  const bar = $("transferBar");
  bar.classList.toggle("unknown", !(total > 0));
  bar.style.width = total > 0 ? pct.toFixed(1) + "%" : "35%";
  $("transferDetail").textContent = `${fmtBytes(loaded)}${total > 0 ? " / " + fmtBytes(total) : ""} · ${fmtRate(rate)} · ETA ${total > 0 ? fmtEta((total - loaded) / rate) : "—"}`;
}
function transferDone(gen, label, bytes, started) {
  if (gen !== transferGen || !$("transfer")) return;
  const secs = Math.max((performance.now() - started) / 1000, 0.001);
  const box = $("transfer");
  const bar = $("transferBar");
  bar.classList.remove("unknown");
  bar.style.width = "100%";
  box.classList.add("done");
  $("transferDetail").textContent = `${fmtBytes(bytes)} · ${fmtRate(bytes / secs)} · done`;
  const my = gen;
  transferHideTimer = setTimeout(() => {
    if (my === transferGen && $("transfer")) $("transfer").hidden = true;
  }, 2200);
}
function transferFail(gen, label, message) {
  if (gen !== transferGen || !$("transfer")) return;
  const box = $("transfer");
  box.hidden = false;
  box.classList.add("error");
  $("transferLabel").textContent = label;
  $("transferDetail").textContent = "failed · " + message;
}
async function downloadBytes(url, label, expectedBytes = 0, opts = {}) {
  const res = await fetch(url, opts.headers ? { headers: opts.headers } : undefined);
  if (!res.ok) throw new Error("HTTP " + res.status);
  const headerLen = Number(res.headers.get("content-length")) || 0;
  const total = headerLen || Number(expectedBytes) || 0;
  const minShow = opts.minShow === undefined ? 262144 : opts.minShow;
  const show = opts.force === true || !total || total >= minShow;
  const started = performance.now();
  const gen = show ? transferShow(label) : 0;
  try {
    let bytes;
    if (res.body && res.body.getReader) {
      const reader = res.body.getReader();
      const chunks = [];
      let loaded = 0, last = 0;
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        chunks.push(value);
        loaded += value.length;
        const now = performance.now();
        if (show && now - last >= 100) {
          transferUpdate(gen, label, loaded, total, started);
          last = now;
        }
      }
      bytes = new Uint8Array(loaded);
      let at = 0;
      for (const c of chunks) { bytes.set(c, at); at += c.length; }
      if (show) transferUpdate(gen, label, loaded, total, started);
      if (opts.log !== false) {
        const secs = Math.max((performance.now() - started) / 1000, 0.001);
        logLine(`${label}: ${fmtBytes(bytes.length)} at ${fmtRate(bytes.length / secs)}`);
      }
      if (show) transferDone(gen, label, bytes.length, started);
    } else {
      bytes = new Uint8Array(await res.arrayBuffer());
      if (show) transferDone(gen, label, bytes.length, started);
    }
    return bytes;
  } catch (err) {
    if (show) transferFail(gen, label, err.message || String(err));
    throw err;
  }
}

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
    case "up":
      state.booting = false;
      state.booted = true;
      $("lamp").classList.add("on");
      $("screenOff").classList.add("dim");
      /* The clicker route: speaker, so the wheel ticks ride the guest's own
       * PCM. The app stage parks its wait until a finger touches the wheel —
       * the same wake a real iPod needs — so a touch follows the boot (the
       * app stage parks about four seconds in; a retry covers a slow boot). */
      setTimeout(() => sendInput(KEY.routeSpeaker), 400);
      /* The app stage parks until a finger and a button wake it (the same
       * wake a real iPod needs): a touch, then a Menu press, then a retry
       * when the panel has not come up yet. */
      setTimeout(() => sendInput([0x54]), 4600);
      setTimeout(() => sendInput([0x4d, 0x6d]), 7600);
      setTimeout(() => sendInput([0x54, 0x4d, 0x6d]), 10000);
      break;
    case "exited": {
      state.booting = false;
      state.booted = false;
      $("lamp").classList.remove("on");
      $("screenOff").classList.remove("dim");
      status("guest stopped");
      if (state.pendingBoot) {
        logLine("guest rebooted — bringing it back up");
        state.pendingBoot = false;
        boot(state.pendingBoot);
      }
      break;
    }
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
  else if (kind === 10) $("meterTransport").textContent = value ? "playing" : "paused";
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

/* ---------- calendars (.ics) ---------- */

/* Validate and sanitize an .ics import with the same rules as the shared
 * firmware/poc/vpod-calendar.c helper: 8 MiB max, no NUL, VCALENDAR with at
 * least one VEVENT or VTODO, and a safe ASCII .ics file name. */
function validateIcsBytes(bytes) {
  if (!bytes.length) throw new Error("The calendar file is empty.");
  if (bytes.length > 8 * 1024 * 1024) throw new Error("The calendar file is too large.");
  if (bytes.includes(0)) throw new Error("The calendar file is not text.");
  const text = new TextDecoder().decode(bytes);
  let inCal = false, sawCal = false, sawEnd = false, count = 0;
  for (let raw of text.split("\n")) {
    if (raw.endsWith("\r")) raw = raw.slice(0, -1);
    if (!raw.length || raw[0] === " " || raw[0] === "\t") continue;
    const upper = raw.toUpperCase();
    if (upper === "BEGIN:VCALENDAR") { inCal = true; sawCal = true; }
    else if (upper === "END:VCALENDAR") {
      if (!inCal) throw new Error("The calendar file is malformed.");
      inCal = false; sawEnd = true;
    } else if (inCal && upper === "BEGIN:VEVENT") count++;
    else if (inCal && upper === "BEGIN:VTODO") count++;
  }
  if (!sawCal || !sawEnd) throw new Error("That file is not an iCalendar (.ics) file.");
  if (!count) throw new Error("The calendar file has no events.");
  return count;
}

function icsSafeName(raw) {
  let base = String(raw || "");
  const cut = Math.max(base.lastIndexOf("/"), base.lastIndexOf("\\"));
  if (cut >= 0) base = base.slice(cut + 1);
  if (!base) throw new Error("Choose an .ics calendar file.");
  if (!/\.ics$/i.test(base)) throw new Error("Choose a calendar file that ends in .ics.");
  if (new TextEncoder().encode(base).length >= 120) throw new Error("That calendar file name is too long.");
  if (base.startsWith(".")) throw new Error("That calendar file name cannot start with a dot.");
  let out = "";
  for (const b of new TextEncoder().encode(base)) {
    const ok = (b >= 48 && b <= 57) || (b >= 65 && b <= 90) || (b >= 97 && b <= 122)
      || b === 32 || b === 46 || b === 45 || b === 95 || b === 40 || b === 41 || b === 38 || b === 39;
    out += ok ? String.fromCharCode(b) : "_";
  }
  if (!/\.ics$/i.test(out)) throw new Error("Choose a calendar file that ends in .ics.");
  return out;
}

async function importCalendarFile(file) {
  try {
    if (!state.drive || state.drive.kind !== "tree" || !state.drive.handle) {
      throw new Error("Assign a folder drive first so the calendar can be saved to its Calendars folder.");
    }
    const bytes = new Uint8Array(await file.arrayBuffer());
    const count = validateIcsBytes(bytes);
    const name = icsSafeName(file.name);
    const dir = await state.drive.handle.getDirectoryHandle("Calendars", { create: true });
    const fh = await dir.getFileHandle(name, { create: true });
    const w = await fh.createWritable();
    await w.write(bytes);
    await w.close();
    const entry = await fh.getFile();
    const path = `Calendars/${name}`;
    state.drive.files = state.drive.files.filter((f) => f.path !== path);
    state.drive.files.push({ path, file: entry, size: entry.size });
    logLine(`calendar: imported ${name} (${count} event${count === 1 ? "" : "s"}) into Calendars/ — power on again to see it on the iPod`);
    status("Calendar imported: " + name);
  } catch (err) {
    logLine("calendar import failed: " + err.message, true);
  }
}

function pickImage(file) {
  state.drive = { kind: "image", label: file.name, file, totalBytes: file.size };
  logLine("disk image: " + file.name + " (" + fmtMB(file.size) + ")");
  status("Disk image: " + file.name);
}

function fmtMB(bytes) { return (bytes / 1048576).toFixed(0) + " MB"; }

/* ---------- firmware ---------- */

const FIRMWARE_ALIAS = {
  reprise: "assets/firmware/reprise.bin",
  osos: "assets/firmware/osos.bin",
  rockbox: "assets/firmware/rockbox.bin",
  podbox: "assets/firmware/podbox.bin",
  rockpod: "assets/firmware/rockpod.bin",
};

function firmwareLabel(system) {
  switch (system) {
    case "reprise": return STORE_BUILD ? "RepriseOS" : "iPod Classic";
    case "rockbox": return "Rockbox 6G";
    case "podbox": return "PodBox";
    case "rockpod": return "RockPod";
    default: return system;
  }
}

function refreshSystemOptions(prefer) {
  const sel = $("system");
  if (!sel) return;
  const prev = prefer || sel.value;
  const choices = STORE_BUILD
    ? [["rockbox", "Rockbox 6G"], ["podbox", "PodBox"], ["rockpod", "RockPod"]]
    : [["reprise", "iPod Classic"], ["rockbox", "Rockbox 6G"], ["podbox", "PodBox"], ["rockpod", "RockPod"]];
  if (STORE_BUILD && state.importedClassicFirmware) choices.push(["reprise", "RepriseOS"]);
  sel.textContent = "";
  for (const [value, label] of choices) {
    const opt = document.createElement("option");
    opt.value = value;
    opt.textContent = label;
    sel.append(opt);
  }
  if (choices.some(([v]) => v === prev)) sel.value = prev;
  else sel.value = choices[0][0];
  const note = $("systemNote");
  if (note) note.textContent = STORE_BUILD
    ? (state.importedClassicFirmware
        ? "RepriseOS is unlocked by your imported firmware. Choose a Rockbox build or RepriseOS."
        : "Choose a Rockbox build. Import your own RepriseOS .bin or 2.0.5 .zip below to unlock RepriseOS.")
    : "iPod Classic runs the RepriseOS engine. Rockbox builds are also available.";
}

async function loadFirmware(systemOverride = null) {
  const system = systemOverride || (($("system") && $("system").value) || "reprise");
  if (STORE_BUILD && system === "reprise") {
    if (state.importedClassicFirmware) {
      state.firmware = state.importedClassicFirmware.bytes;
      state.firmwareName = "reprise";
      state.firmwareSystem = "reprise";
      return true;
    }
    logLine("store build: import your own firmware file (RepriseOS .bin or 2.0.5 .zip) to unlock RepriseOS", true);
    return false;
  }
  if (state.firmware && (state.firmwareName === system || state.firmwareSystem === system)) return true;
  const path = FIRMWARE_ALIAS[system];
  if (!path) {
    logLine(`unknown system: ${system}`, true);
    return false;
  }
  try {
    state.firmware = await downloadBytes(path, `Firmware ${firmwareLabel(system)}`, 0, { force: true });
    state.firmwareName = system;
    state.firmwareSystem = system;
    bundledBytes.set(path, state.firmware);
    logLine(`firmware: ${firmwareLabel(system)}, ${fmtMB(state.firmware.length)}`);
    return true;
  } catch (err) {
    logLine(`no ${system} body bundled (${err.message}) — pick one below`, true);
    return false;
  }
}

async function pickFirmware(file) {
  try {
    let bytes;
    if (/\.zip$/i.test(file.name)) {
      const entries = await unzip(new Uint8Array(await file.arrayBuffer()));
      const bin = entries.find((e) => /(^|\/)osos\.bin$/i.test(e.name))
        || entries.find((e) => /\.bin$/i.test(e.name));
      if (!bin) throw new Error("the zip has no firmware .bin (look for osos.bin)");
      bytes = bin.bytes;
    } else {
      bytes = new Uint8Array(await file.arrayBuffer());
    }
    if (!bytes.length) throw new Error("the firmware file is empty");
    state.firmware = bytes;
    state.firmwareName = "picked:" + file.name;
    state.firmwareSystem = "reprise";
    state.importedClassicFirmware = { bytes, name: file.name };
    refreshSystemOptions("reprise");
    logLine(`firmware: ${file.name} (${fmtMB(bytes.length)}) — ${firmwareLabel("reprise")} ready`);
    status(firmwareLabel("reprise") + " firmware imported");
  } catch (err) {
    logLine("firmware import failed: " + err.message, true);
  }
}

/* ---------- firmware partition for folder drives ---------- */

let fwPartition = null;

async function pickFwPartition(file) {
  fwPartition = file;
  logLine(`firmware partition: ${file.name} (${fmtMB(file.size)}) — staged for the drive`);
}

/* ---------- boot ---------- */

let bundledManifest = null;
const bundledBytes = new Map();
let PLAY_LAUNCHER_RVX = null;

async function ensureBundled() {
  if (STORE_BUILD || bundledManifest) return;
  try {
    const res = await fetch("assets/manifest.json");
    if (res.ok) bundledManifest = await res.json();
  } catch { /* build without staged assets: fall back to manual files */ }
}

async function bundledFile(path) {
  if (!path || STORE_BUILD) return null;
  if (bundledBytes.has(path)) return bundledBytes.get(path);
  try {
    const bytes = await downloadBytes(path, `Asset ${path.split("/").pop()}`, 0, { force: false, log: false });
    bundledBytes.set(path, bytes);
    return bytes;
  } catch { return null; }
}

async function loadPlayLauncher() {
  if (STORE_BUILD || PLAY_LAUNCHER_RVX) return;
  await ensureBundled();
  const path = (bundledManifest && bundledManifest.playLauncher) || "assets/extensions/play-launcher.rvx";
  const bytes = await bundledFile(path);
  if (bytes) PLAY_LAUNCHER_RVX = bytes;
}

/* Sideload builds carry the canonical firmware and RepriseOS extensions. Stage
 * them into a folder drive when it does not already hold them, the same way a
 * native host seeds its drive. */
async function bundledStaging(drive = state.drive, systemOverride = null) {
  await ensureBundled();
  await loadPlayLauncher();
  if (STORE_BUILD || !bundledManifest || !drive || drive.kind !== "tree") return [];
  const staged = [];
  const have = new Set(drive.files.map((f) => f.path));
  const system = systemOverride || (($("system") && $("system").value) || "reprise");
  if (system === "reprise") {
    const bodyPath = "Reprise/Firmware/reprise.bin";
    const bodySource = (bundledManifest.firmware || {})["reprise.bin"];
    if (bodySource && !have.has(bodyPath)) {
      const bytes = await bundledFile(bodySource);
      if (bytes) staged.push({ volume: bodyPath, host: "fw/reprise.bin", bytes });
    }
    for (const id of bundledManifest.extensions || []) {
      const path = `Reprise/Extensions/${id}.rvx`;
      if (have.has(path)) continue;
      const bytes = await bundledFile(`assets/extensions/${id}.rvx`);
      if (bytes) staged.push({ volume: path, host: `ext/${id}.rvx`, bytes });
    }
    const launcherPath = "Reprise/Extensions/play-launcher.rvx";
    if (PLAY_LAUNCHER_RVX && !have.has(launcherPath)) {
      const path = (bundledManifest && bundledManifest.playLauncher) || "assets/extensions/play-launcher.rvx";
      staged.push({ volume: launcherPath, host: "ext/play-launcher.rvx", bytes: PLAY_LAUNCHER_RVX });
    }
  }
  return staged;
}

function createVirtualDrive() {
  return { kind: "tree", label: "vPod Play", virtual: true, files: [], totalBytes: 0,
           handle: null, capacityMB: 4096, freeMB: 1024 };
}

async function boot(mode, driveOverride = null) {
  if (state.booting) return;
  if (state.booted) { logLine("already booted — stop the guest first"); return; }
  const system = mode === "play" ? "reprise" : (($("system") && $("system").value) || "reprise");
  if (!(await loadFirmware(system))) return;
  const drive = driveOverride || state.drive;
  if (!drive) { logLine("assign a drive folder or pick a disk image first"); return; }
  state.booting = true;
  state.pendingBoot = mode === "play" ? mode : null;
  status("compiling the runner…");
  if (state.worker) state.worker.terminate();
  state.worker = spawnWorker();
  const disk = { ...drive };
  if (disk.kind === "tree") {
    disk.firmware = fwPartition;
    const staged = await bundledStaging(disk, system);
    if (mode === "play") staged.push(...playStaging());
    disk.staged = staged;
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

/* ---------- the shelf ---------- */

const GAMES_DIR = "Reprise/Games";

async function refreshShelf() {
  const shelf = $("shelf");
  shelf.textContent = "";
  const games = [];
  const seen = new Set();
  if (state.drive && state.drive.kind === "tree") {
    for (const f of state.drive.files) {
      if (!f.path.startsWith(GAMES_DIR + "/") || !f.path.endsWith("/Manifest.plist")) continue;
      const folder = f.path.slice(GAMES_DIR.length + 1, f.path.length - "/Manifest.plist".length);
      if (!folder || folder.includes("/")) continue;
      const g = { id: folder, folder, manifestHandle: f, drive: state.drive, installed: true };
      await describeGame(g);
      seen.add(folder.toLowerCase());
      games.push(g);
    }
  }
  for (const g of state.virtualGames || []) {
    if (seen.has(String(g.id).toLowerCase())) continue;
    await describeGame(g);
    seen.add(String(g.id).toLowerCase());
    games.push(g);
  }
  await loadCatalog();
  for (const item of catalogEntries()) {
    const key = String(item.id).toLowerCase();
    if (seen.has(key)) continue;
    seen.add(key);
    games.push({
      id: item.id, folder: safeSegment(item.id), catalog: item,
      name: item.name || item.id,
      developer: item.developer || item.publisher || "",
      publisher: item.publisher || "",
      version: item.version || "",
      released: item.released || "",
      description: item.description || "",
      icon: item.icon || "",
      splash: item.splash || "",
      source: item.source || "RepriseOS homebrew",
      size: item.size || 0,
      downloadUrl: item.url || "",
    });
  }
  for (const g of games) shelf.append(await gameCard(g));
  if (!games.length) {
    if (STORE_BUILD) {
      shelf.append(hintCard("Store build — import a game zip",
        "Use Install game zip… with an unencrypted game .zip you own — no drive folder is needed."));
    } else {
      shelf.append(hintCard("No games available",
        "The game catalog is empty on this build."));
    }
  }
  state.games = games;
}

/* Name, publisher/developer, description, version, icon and splash, read from
 * the game's own Manifest.plist, iTunesMetaData and iTunesArtwork, with the
 * built-in catalog/metadata as fallback for click-wheel titles. */
async function describeGame(g) {
  g.name = g.folder;
  g.guid = "";
  g.publisher = "";
  g.developer = "";
  g.version = "";
  g.released = "";
  g.description = "";
  g.icon = "";
  g.splash = "";
  g.source = /^[0-9]+$/.test(g.folder) || /^[0-9A-Fa-f]+$/.test(g.folder) ? "Apple click-wheel game" : "RepriseOS homebrew";
  let manifest = "";
  try {
    manifest = await (await g.manifestHandle.getFile()).text();
    g.name = (matchPlistKey(manifest, "Name") || g.name).trim();
    g.publisher = (matchPlistKey(manifest, "Author") || matchPlistKey(manifest, "Publisher") || "").trim();
    g.developer = (matchPlistKey(manifest, "Developer") || matchPlistKey(manifest, "Author") || matchPlistKey(manifest, "Publisher") || "").trim();
    g.version = (matchPlistKey(manifest, "Version") || "").trim();
    g.description = (matchPlistKey(manifest, "Description") || "").trim();
    g.guid = matchPlistKey(manifest, "GUID").trim();
    g.executable = matchPlistKey(manifest, "ExecutablePath");
    g.artwork = matchPlistKey(manifest, "LaunchingArtwork");
  } catch { /* manifest unreadable: keep the folder name */ }
  const metaEntry = state.drive && state.drive.files
    ? state.drive.files.find((f) => f.path === `${GAMES_DIR}/${g.folder}/iTunesMetaData`)
    : null;
  if (metaEntry && core) {
    try {
      const meta = core.parseITunesMetaData(new Uint8Array(await metaEntry.file.arrayBuffer()));
      if (meta.name) g.name = meta.name;
      if (!g.publisher && meta.publisher) g.publisher = meta.publisher;
      if (!g.developer && (meta.developer || meta.publisher)) g.developer = meta.developer || meta.publisher;
      if (!g.released && meta.released) g.released = meta.released;
      if (!g.description && meta.description) g.description = meta.description;
      if (!g.version && meta.genre === "iPod Games") { /* genre is not a version */ }
    } catch { /* metadata unreadable: keep manifest/catalog values */ }
  }
  const keys = [g.folder, g.guid, g.name].filter(Boolean);
  const known = core ? (keys.map((k) => CATALOG.byId[String(k).toLowerCase()]).find(Boolean) || null) : null;
  if (known) {
    if ((!g.name || g.name === g.folder) && known.name) g.name = known.name;
    if (known.name) g.name = known.name;
    if (known.version) g.version = known.version;
    if (known.publisher) g.publisher = known.publisher;
    if (known.developer || known.author) g.developer = known.developer || known.author;
    if (known.released) g.released = known.released;
    if (known.description) g.description = known.description;
    if (known.icon) g.icon = known.icon;
    if (known.splash) g.splash = known.splash;
    if (known.source) g.source = known.source;
  }
  g.developer = g.developer || g.publisher;
}

function matchPlistKey(text, key) {
  return core ? core.matchPlistKey(text, key) : "";
}

/* The built-in catalogue, generated at build time; served next to the page. */
let CATALOG = { games: [], packages: [], metadata: {}, byId: {} };
let catalogPromise = null;
function loadCatalog() {
  if (catalogPromise) return catalogPromise;
  catalogPromise = (async () => {
    if (STORE_BUILD) {
      CATALOG = core ? core.normalizeCatalog({}) : CATALOG;
      state.catalog = CATALOG;
      return CATALOG;
    }
    try {
      const res = await fetch("games/catalog.json");
      CATALOG = core ? core.normalizeCatalog(res.ok ? await res.json() : {}) : CATALOG;
    } catch (err) {
      logLine("catalog unavailable: " + err.message, true);
      CATALOG = core ? core.normalizeCatalog({}) : CATALOG;
    }
    state.catalog = CATALOG;
    return CATALOG;
  })();
  return catalogPromise;
}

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
  card.title = `Play ${g.name}`;
  const art = document.createElement("img");
  art.alt = g.name + " icon";
  art.loading = "lazy";
  art.src = await artworkFor(g);
  const meta = document.createElement("div");
  meta.className = "meta";
  const strong = document.createElement("strong");
  strong.textContent = g.name;
  const dev = document.createElement("span");
  dev.className = "developer";
  dev.textContent = g.developer || g.publisher || g.source;
  const small = document.createElement("span");
  small.textContent = [g.version && "v" + g.version, g.released, g.size && fmtBytes(g.size), g.source].filter(Boolean).join(" · ");
  meta.append(strong, dev, small);
  if (g.description) {
    const desc = document.createElement("p");
    desc.className = "desc";
    desc.textContent = g.description;
    meta.append(desc);
  }
  card.append(art, meta);
  const splash = await splashFor(g);
  if (splash) {
    const img = document.createElement("img");
    img.className = "splash";
    img.alt = g.name + " splash";
    img.loading = "lazy";
    img.src = splash;
    meta.append(img);
  }
  card.addEventListener("click", () => launch(g));
  return card;
}

async function artworkFor(g) {
  if (g.icon) return g.icon;
  try {
    const drive = state.drive;
    if (!drive || !drive.files) throw new Error("no drive");
    const base = `${GAMES_DIR}/${g.folder}`;
    const candidates = ["iTunesArtwork", "iTunesArtwork.png", "iTunesArtwork.jpg", "icon.png", "artwork.png"];
    if (g.artwork) candidates.unshift(g.artwork);
    for (const wanted of candidates) {
      const entry = drive.files.find((f) => f.path === `${base}/${wanted}`);
      if (entry) return URL.createObjectURL(await entry.file);
    }
  } catch { /* fall through to the drawn tile */ }
  const initials = g.name.replace(/[^A-Za-z0-9]/g, "").slice(0, 2).toUpperCase() || "·?";
  const svg = `<svg xmlns='http://www.w3.org/2000/svg' width='88' height='88'>
    <rect width='88' height='88' rx='10' fill='#e9e9ee'/>
    <text x='44' y='55' font-family='Helvetica' font-size='34' font-weight='700'
      text-anchor='middle' fill='#7a7a82'>${initials}</text></svg>`;
  return "data:image/svg+xml," + encodeURIComponent(svg);
}

async function splashFor(g) {
  if (g.splash) return g.splash;
  try {
    if (!state.drive || !state.drive.files) throw new Error("no drive");
    const base = `${GAMES_DIR}/${g.folder}`;
    for (const wanted of ["splash.png", "splash.jpg", "iTunesArtwork.png"]) {
      const entry = state.drive.files.find((f) => f.path === `${base}/${wanted}`);
      if (entry) return URL.createObjectURL(await entry.file);
    }
  } catch { /* no splash image */ }
  return "";
}

async function launch(g) {
  try {
    if (state.booted || state.booting) {
      logLine("play: a guest is already running — press Back to shelf first", true);
      return;
    }
    let drive;
    let known;
    if (g.installed && state.drive && state.drive.kind === "tree" && state.drive.handle) {
      drive = state.drive;
      known = { id: g.id, name: g.name };
    } else if (g.virtualZip) {
      drive = createVirtualDrive();
      const installed = await installZipBytes(g.virtualZip, g.id, g.name, drive);
      known = { id: installed.id, name: installed.name };
    } else {
      const item = g.catalog || g;
      if (!item.url) throw new Error("this game has no download URL");
      if (!window.DecompressionStream) throw new Error("this browser cannot unzip games (needs DecompressionStream)");
      status(`Downloading ${g.name}…`);
      const bytes = await downloadBytes(item.url, `Game ${g.name}`, item.size || g.size || 0, { force: true });
      if (bytes.length >= 40 && bytes.length < 512) {
        const head = new TextDecoder().decode(bytes.subarray(0, Math.min(bytes.length, 200)));
        if (head.startsWith("version https://git-lfs.github.com/spec/v1")) {
          throw new Error("the catalog points at a Git LFS pointer; use a build with media URLs");
        }
      }
      drive = createVirtualDrive();
      const installed = await installZipBytes(bytes, item.id, item.name || g.name, drive);
      known = { id: installed.id, name: installed.name };
      logLine(`game ready: ${known.name} (${installed.id}) from ${g.source || "catalog"}`);
    }
    state.play = { id: known.id, name: known.name, source: g.source || "" };
    $("leaveGame").hidden = false;
    logLine(`play: launching ${known.name} (${known.id}) — booting straight into it`);
    status(`Starting ${known.name}…`);
    await boot("play", drive);
  } catch (err) {
    logLine("play failed: " + err.message, true);
    status("Play failed");
    state.booting = false;
    state.pendingBoot = null;
  }
}

/* ---------- Add More: combined catalog, local zip import and self-update ---------- */

function catalogEntries() {
  const packages = new Map((CATALOG.packages || []).map((p) => [String(p.id).toLowerCase(), p]));
  const seen = new Set();
  const out = [];
  for (const g of CATALOG.games || []) {
    if (!g || !g.id) continue;
    const key = String(g.id).toLowerCase();
    if (seen.has(key)) continue;
    seen.add(key);
    const item = Object.assign({}, g);
    const pkg = packages.get(key);
    if (!item.url && pkg) item.url = pkg.url;
    if (!item.size && pkg) item.size = pkg.size;
    if (!item.url && item.source === "Apple click-wheel game") item.url = "";
    out.push(item);
  }
  return out.sort((a, b) => String(a.name || a.id).localeCompare(String(b.name || b.id), undefined, { sensitivity: "base" }));
}

async function addMore() {
  if (STORE_BUILD) {
    logLine("store build: online catalog downloads are off — use Install game zip…", true);
    return;
  }
  await loadCatalog();
  const dialog = $("catalogDialog");
  $("catalogNote").textContent = `Combined RepriseOS homebrew and Click Wheel Games Preservation Project catalog — ${catalogEntries().length} games.`;
  $("catalogSearch").value = "";
  await renderCatalogList();
  if (dialog.showModal) dialog.showModal(); else dialog.setAttribute("open", "");
}

function closeCatalog() {
  const dialog = $("catalogDialog");
  if (dialog.close) dialog.close(); else dialog.removeAttribute("open");
}

async function renderCatalogList() {
  const list = $("catalogList");
  list.textContent = "";
  const query = ($("catalogSearch").value || "").trim().toLowerCase();
  const items = catalogEntries().filter((item) => {
    if (!query) return true;
    return [item.name, item.id, item.version, item.publisher, item.developer, item.description]
      .some((v) => String(v || "").toLowerCase().includes(query));
  });
  if (!items.length) {
    const empty = document.createElement("div");
    empty.className = "catalog-empty";
    empty.textContent = CATALOG.games.length ? "No games match that search." : "The catalog is empty on this build.";
    list.append(empty);
    return;
  }
  const have = new Set((state.drive && state.drive.files || []).map((f) => f.path.toLowerCase()));
  for (const item of items) {
    const row = document.createElement("div");
    row.className = "catalog-item";
    const art = document.createElement("img");
    art.alt = "";
    art.loading = "lazy";
    art.src = item.icon || await artworkFor({ name: item.name, icon: "", folder: item.id, artwork: "", drive: state.drive });
    const info = document.createElement("div");
    info.className = "info";
    const title = document.createElement("strong");
    title.textContent = item.name || item.id;
    const meta = document.createElement("span");
    meta.textContent = [item.developer || item.publisher, item.version && "v" + item.version, item.released, item.source, item.size && fmtMB(item.size)].filter(Boolean).join(" · ");
    info.append(title, meta);
    if (item.description) {
      const p = document.createElement("p");
      p.textContent = item.description;
      info.append(p);
    }
    const installed = have.has(`${GAMES_DIR}/${item.id}/manifest.plist`.toLowerCase());
    const canInstall = state.drive && state.drive.kind === "tree" && state.drive.handle;
    const btn = document.createElement("button");
    btn.className = "ghost";
    btn.type = "button";
    btn.textContent = installed && canInstall ? "Reinstall" : "Play";
    btn.disabled = !item.url;
    if (!item.url) btn.title = "No download URL in this catalog";
    btn.addEventListener("click", async () => {
      if (!canInstall && !installed) {
        closeCatalog();
        await launch({ id: item.id, name: item.name, catalog: item, size: item.size,
                       downloadUrl: item.url, source: item.source || "catalog" });
        return;
      }
      btn.disabled = true;
      btn.textContent = "Installing…";
      try { await installCatalogItem(item); btn.textContent = "Installed"; }
      catch { btn.textContent = "Retry"; btn.disabled = false; }
    });
    row.append(art, info, btn);
    list.append(row);
  }
}

async function installCatalogItem(item) {
  if (!state.drive || state.drive.kind !== "tree" || !state.drive.handle) throw new Error("Assign a writable folder drive first.");
  if (!item.url) throw new Error("This catalog entry has no download URL.");
  logLine(`installing ${item.name || item.id} (${fmtMB(item.size || 0)}) from ${item.url}`);
  const bytes = await downloadBytes(item.url, `Game ${item.name || item.id}`, item.size || 0, { force: true });
  if (bytes.length < 64 || new TextDecoder().decode(bytes.subarray(0, 64)).startsWith("version https://git-lfs")) {
    throw new Error("the repository returned a Git LFS pointer, not the game zip");
  }
  const installed = await installZipBytes(bytes, item.id, item.name || item.id);
  logLine(`installed ${installed.name} (${installed.id}) — refresh the shelf to see it`);
  status("Installed " + installed.name);
  await refreshShelf();
  if ($("catalogDialog").open) await renderCatalogList();
  return installed;
}

async function installLocalGame(file) {
  try {
    if (/\.ipg$/i.test(file.name)) {
      throw new Error("Encrypted .ipg bundles cannot be decrypted in the browser. Choose an unencrypted game .zip.");
    }
    if (!/\.zip$/i.test(file.name)) throw new Error("Choose a game .zip file.");
    if (!window.DecompressionStream) throw new Error("This browser cannot unzip: DecompressionStream is missing.");
    const bytes = new Uint8Array(await file.arrayBuffer());
    const fallbackId = file.name.replace(/\.zip$/i, "");
    if (state.drive && state.drive.kind === "tree" && state.drive.handle) {
      const installed = await installZipBytes(bytes, fallbackId, file.name);
      logLine(`installed ${installed.name} (${installed.id}) from ${file.name} — refresh the shelf to see it`);
      status("Installed " + installed.name);
      await refreshShelf();
      return;
    }
    // No folder assigned: keep the game in memory and boot it from a virtual drive.
    const temp = createVirtualDrive();
    const installed = await installZipBytes(bytes, fallbackId, file.name, temp);
    const manifest = temp.files.find((f) => f.path === `${GAMES_DIR}/${installed.id}/Manifest.plist`);
    const descriptor = {
      id: installed.id, folder: installed.id, name: installed.name, source: "Local game zip",
      virtualZip: bytes,
      manifestHandle: { getFile: async () => (manifest ? manifest.file : new File([], "Manifest.plist")) },
    };
    state.virtualGames = (state.virtualGames || []).filter((g) => g.id !== descriptor.id);
    state.virtualGames.push(descriptor);
    await describeGame(descriptor);
    logLine(`imported ${descriptor.name} (${descriptor.id}) from ${file.name} — ready to play`);
    status("Imported " + descriptor.name);
    await refreshShelf();
  } catch (err) {
    logLine("install failed: " + err.message, true);
  }
}

function sanitizeClickwheelManifest(text) {
  if (typeof DOMParser === "undefined" || typeof XMLSerializer === "undefined") return text;
  try {
    const doc = new DOMParser().parseFromString(text, "application/xml");
    if (doc.querySelector("parsererror")) return text;
    const allowed = new Set([
      "BuildID", "BuildIdentifier", "DRM", "DRMLevel", "Digest", "ExecutablePath",
      "Files", "GUID", "HeapSize", "LaunchingArtwork", "LocalizedNames", "Name",
      "Path", "PlatformID", "PlatformVersion", "Platforms", "Size", "UserDataPath",
      "Verify", "Version",
    ]);
    function cleanValue(node) {
      if (node.nodeType !== 1) return;
      if (node.tagName === "dict") {
        const kids = Array.from(node.children);
        for (let i = 0; i < kids.length; i++) {
          const keyEl = kids[i];
          if (keyEl.tagName !== "key" || i + 1 >= kids.length) continue;
          const val = kids[i + 1];
          const key = keyEl.textContent;
          if (!allowed.has(key)) {
            node.removeChild(keyEl); node.removeChild(val); i++; continue;
          }
          if ((key === "DRM" || key === "Verify") && val.tagName === "true") {
            const f = doc.createElement("false"); node.replaceChild(f, val);
          } else cleanValue(val);
          i++;
        }
      } else if (node.tagName === "array") {
        for (const child of Array.from(node.children)) cleanValue(child);
      }
    }
    const rootDict = doc.documentElement && doc.documentElement.querySelector("dict");
    if (rootDict) cleanValue(rootDict);
    return new XMLSerializer().serializeToString(doc);
  } catch { return text; }
}

function safeSegment(value) {
  return String(value || "").replace(/[^A-Za-z0-9._ ()-]/g, "_").replace(/^\.+/, "").slice(0, 80) || "game";
}

async function writeDrivePath(path, bytes, drive) {
  const parts = String(path).replace(/\\/g, "/").split("/").filter(Boolean);
  if (!parts.length) throw new Error("empty drive path");
  if (!drive.handle) {
    if (drive.kind === "tree") {
      const full = parts.join("/");
      const name = parts[parts.length - 1];
      const file = new File([bytes], name, { type: "application/octet-stream" });
      drive.files = (drive.files || []).filter((f) => f.path !== full);
      drive.files.push({ path: full, file, size: file.size });
      drive.totalBytes = (drive.totalBytes || 0) + file.size;
      return;
    }
    if (!drive.file) throw new Error("this drive cannot be written");
    await writeVolumeFile(drive.file, parts, bytes);
    return;
  }
  let dir = drive.handle;
  for (const part of parts.slice(0, -1)) dir = await dir.getDirectoryHandle(part, { create: true });
  const fh = await dir.getFileHandle(parts[parts.length - 1], { create: true });
  const w = await fh.createWritable();
  await w.write(bytes);
  await w.close();
  const file = await fh.getFile();
  const full = parts.join("/");
  drive.files = drive.files.filter((f) => f.path !== full);
  drive.files.push({ path: full, file, size: file.size });
}

/* Write a game zip into the drive. A click-wheel zip with Manifest.plist at
 * its root becomes Reprise/Games/<GUID>; a RepriseOS homebrew zip that already
 * carries Reprise/... paths is written at the drive root. */
async function installZipBytes(bytes, fallbackId, displayName, drive = null) {
  const target = drive || state.drive;
  if (!target) throw new Error("no drive assigned");
  const entries = (await unzip(bytes)).filter((e) => !e.name.endsWith("/"));
  if (!entries.length) throw new Error("the zip is empty");
  const safe = entries.map((e) => ({ name: core.safeZipPath(e.name), bytes: e.bytes }));
  const manifestEntry = safe.find((e) => e.name === "Manifest.plist");
  let targetPrefix = "";
  let manifestText = "";
  let id = safeSegment(fallbackId || displayName || "game");
  let name = displayName || id;
  if (manifestEntry) {
    manifestText = new TextDecoder().decode(manifestEntry.bytes);
    id = safeSegment(core.matchPlistKey(manifestText, "GUID") || fallbackId || name);
    name = core.matchPlistKey(manifestText, "Name") || name;
    targetPrefix = `${GAMES_DIR}/${id}/`;
  } else if (safe.some((e) => e.name.startsWith("Reprise/"))) {
    targetPrefix = "";
    const first = safe.find((e) => /^Reprise\/(Games|Apps)\/[^/]+\//.test(e.name));
    if (first) {
      const m = first.name.match(/^Reprise\/(?:Games|Apps)\/([^/]+)\//);
      if (m) id = safeSegment(m[1]);
    }
  } else {
    const top = safe[0].name.split("/")[0];
    const topManifest = safe.find((e) => e.name === top + "/Manifest.plist");
    if (!topManifest) throw new Error("the zip is not a game bundle (no Manifest.plist or Reprise/ folder)");
    manifestText = new TextDecoder().decode(topManifest.bytes);
    id = safeSegment(core.matchPlistKey(manifestText, "GUID") || top || fallbackId);
    name = core.matchPlistKey(manifestText, "Name") || name;
    targetPrefix = `${GAMES_DIR}/${id}/`;
    safe.forEach((e) => { e.name = e.name.slice(top.length + 1); });
  }
  for (const entry of safe) {
    if (entry.name.includes("..")) throw new Error("Unsafe path in package: " + entry.name);
    if (manifestEntry || targetPrefix) {
      if (entry.name.startsWith("_") || entry.name === ".DS_Store" || entry.name.endsWith(".sinf") || entry.name === "Manifest.plist.p7b") continue;
    }
    const path = targetPrefix + entry.name;
    if (path.includes("..")) throw new Error("Unsafe path in package: " + entry.name);
    let data = entry.bytes;
    if (entry.name === "Manifest.plist" && manifestEntry && manifestText) {
      data = new TextEncoder().encode(sanitizeClickwheelManifest(manifestText));
    }
    await writeDrivePath(path, data, target);
  }
  return { id, name };
}

async function updateRepriseAndExtensions() {
  if (state.updating) return;
  const note = $("updateNote");
  if (STORE_BUILD) {
    note.textContent = "Store build: online updates are off. Use Developer ZIP imports.";
    return;
  }
  if (!state.drive || state.drive.kind !== "tree" || !state.drive.handle) {
    note.textContent = "Assign a writable folder drive before updating.";
    logLine("update needs an assigned drive folder", true);
    return;
  }
  state.updating = true;
  $("updateBtn").disabled = true;
  stopGuest();
  const updated = [];
  let tag = "";
  let coreCount = 0;
  let officialCount = 0;
  let ownCount = 0;
  let bodyNote = "";
  try {
    await ensureBundled();
    const installedExt = new Set();
    for (const f of state.drive.files) {
      const m = f.path.match(/^Reprise\/Extensions\/([^/]+)\.rvx$/i);
      if (m) installedExt.add(m[1].toLowerCase());
    }
    for (const id of (bundledManifest && bundledManifest.extensions) || []) installedExt.add(String(id).toLowerCase());
    note.textContent = "Checking the latest RepriseOS release…";
    const relRes = await fetch("https://api.github.com/repos/RepriseOS/repriseos/releases/latest", {
      headers: { Accept: "application/vnd.github+json" },
    });
    if (!relRes.ok) throw new Error("RepriseOS release check failed (HTTP " + relRes.status + ")");
    const release = await relRes.json();
    const plan = core.pickRepriseUpdate(release);
    tag = plan.tag;
    logLine(`update: RepriseOS ${tag}`);
    const bundleBytes = await downloadBytes(plan.bundleUrl, `RepriseOS ${tag} bundle`, 0, { force: true });
    let sumsText = "";
    if (plan.sumsUrl) {
      const sumsRes = await fetch(plan.sumsUrl);
      if (sumsRes.ok) sumsText = await sumsRes.text();
    }
    if (sumsText) {
      const want = (sumsText.match(/^([0-9a-f]{64})\s+repriseos-classic\.zip$/mi) || [])[1];
      if (want) {
        const gotBundle = await core.sha256Hex(bundleBytes);
        if (!gotBundle || gotBundle !== want.toLowerCase()) {
          throw new Error("RepriseOS bundle SHA-256 does not match SHA256SUMS");
        }
      }
    }
    const zipEntries = await unzip(bundleBytes);
    const byName = new Map(zipEntries.map((e) => [e.name.replace(/^\/+/, ""), e.bytes]));
    const manifestText = byName.has("manifest.json")
      ? new TextDecoder().decode(byName.get("manifest.json"))
      : "";
    if (!manifestText) throw new Error("RepriseOS bundle has no manifest.json");
    const { extensions } = core.releaseExtensions(manifestText, sumsText, EXCLUDED_EXTENSIONS);
    let bodyFromRecipe = null;
    if (!plan.bodyUrl) {
      const manifestObj = JSON.parse(manifestText);
      const ososFiles = (((manifestObj.components || {}).osos || {}).files) || {};
      if (ososFiles.recipe && ososFiles.data) {
        const recipeBlob = byName.get(ososFiles.recipe + ".blob");
        const dataBlob = byName.get(ososFiles.data + ".blob");
        if (!recipeBlob || !dataBlob) throw new Error("RepriseOS bundle is missing its OS recipe blobs");
        for (const [name, bytes] of byName) {
          if (!name.endsWith(".blob")) continue;
          const want = name.slice(0, -5);
          const got = await core.sha256Hex(bytes);
          if (!got || got !== want) throw new Error(name + " failed SHA-256");
        }
        await ensureBundled();
        const ososPath = (bundledManifest && bundledManifest.firmware && bundledManifest.firmware["osos.bin"])
          || "assets/firmware/osos.bin";
        const ososBytes = await bundledFile(ososPath);
        if (!ososBytes) {
          throw new Error("the bundled osos.bin needed to rebuild RepriseOS is missing");
        }
        bodyFromRecipe = await core.applyOsosRecipe(recipeBlob, dataBlob, ososBytes);
        logLine("update: assembled the RepriseOS body from the release OS recipe");
      }
    }
    for (const ext of extensions) {
      const blob = byName.get(ext.blob);
      if (!blob) throw new Error("RepriseOS bundle is missing " + ext.blob);
      const got = await core.sha256Hex(blob);
      if (!got || got !== ext.sha) throw new Error("RepriseOS extension " + ext.id + " failed SHA-256");
      await writeDrivePath(`Reprise/Extensions/${ext.id}.rvx`, blob, state.drive);
      updated.push(ext.id);
      coreCount++;
    }
    // A schema-2 release carries recipes/assets but no .rvx set; the official
    // RepriseOS extension catalog carries the current RVX bundles.
    const updateFromCatalog = async (base, kind) => {
      let count = 0;
      const res = await fetch(base + "catalog-v1.json");
      if (!res.ok) {
        logLine(`update: ${kind} catalog unavailable (HTTP ${res.status}) — skipped`, true);
        return 0;
      }
      const catalog = await res.json();
      for (const entry of Array.isArray(catalog.extensions) ? catalog.extensions : []) {
        const pkg = core.pickOwnExtension(entry, base);
        if (!pkg || EXCLUDED_EXTENSIONS.includes(pkg.id.toLowerCase())) continue;
        if (installedExt.size && !installedExt.has(pkg.id.toLowerCase())) continue;
        const bytes = await downloadBytes(pkg.url, `${kind} extension ${pkg.id}`, 0, { force: true });
        if (pkg.sha256) {
          const got = await core.sha256Hex(bytes);
          if (!got || got !== pkg.sha256) throw new Error(`${kind} extension ${pkg.id} failed SHA-256`);
        }
        await writeDrivePath(`Reprise/Extensions/${pkg.id}.rvx`, bytes, state.drive);
        updated.push(pkg.id);
        count++;
      }
      return count;
    };
    const officialBase = "https://raw.githubusercontent.com/RepriseOS/extensions/catalog/";
    officialCount = await updateFromCatalog(officialBase, "RepriseOS");
    // vPod/Iridium extensions from the vpod repository packages directory.
    const ownBase = "https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages";
    ownCount = await updateFromCatalog(ownBase, "vPod");
    if (plan.bodyUrl && !bodyFromRecipe) {
      const bodyBytes = await downloadBytes(plan.bodyUrl, "RepriseOS body", 0, { force: true });
      await writeDrivePath("Reprise/Firmware/reprise.bin", bodyBytes, state.drive);
      bodyNote = "reprise.bin updated";
    } else if (bodyFromRecipe) {
      await writeDrivePath("Reprise/Firmware/reprise.bin", bodyFromRecipe, state.drive);
      bodyNote = "reprise.bin rebuilt from the release OS recipe";
    } else {
      bodyNote = "latest release has no reprise.bin asset or OS recipe; kept installed/bundled body";
    }
    const coreText = coreCount ? `${coreCount} core bundle extensions` : "schema-2 release has no core .rvx bundle";
    note.textContent = `RepriseOS ${tag}: ${coreText}, ${officialCount} RepriseOS catalog + ${ownCount} vPod extensions updated; ${bodyNote}.`;
    await refreshShelf();
    logLine(`update: installed ${updated.length} extensions from RepriseOS ${tag} and vPod (${bodyNote})`);
    status(`Updated RepriseOS ${tag} (${updated.length} extensions)`);
  } catch (err) {
    logLine("update failed: " + err.message, true);
    note.textContent = "Update failed: " + err.message + " (browser/CORS or network limit; nothing was faked).";
    status("Update failed");
  } finally {
    state.updating = false;
    $("updateBtn").disabled = false;
  }
}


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
  $("xpNote").textContent = xp === "play"
    ? "vPod Play boots a game straight away — pick one below. The full iPod is the other tab."
    : "vPod boots the whole iPod. Firmware and drive data stream with progress, speed and ETA.";
  for (const el of document.querySelectorAll(".xp-switch button"))
    el.setAttribute("aria-pressed", String(el.dataset.xp === xp));
}

function stopGuest() {
  if (state.worker) { state.worker.terminate(); state.worker = null; }
  state.booted = false;
  state.booting = false;
  state.pendingBoot = null;
  $("lamp").classList.remove("on");
  $("screenOff").classList.remove("dim");
  status("guest stopped");
}

function leaveGame() {
  stopGuest();
  state.play = null;
  showExperience("play");
}

/* ---------- wire up ---------- */

function wire() {
  $("assignDrive").addEventListener("click", assignFolder);
  $("calendarFile").addEventListener("change", (e) => {
    const file = e.target.files[0];
    if (file) importCalendarFile(file);
    e.target.value = "";
  });
  $("diskImage").addEventListener("change", (e) => e.target.files[0] && pickImage(e.target.files[0]));
  $("fwPartition").addEventListener("change", (e) => e.target.files[0] && pickFwPartition(e.target.files[0]));
  $("firmwareFile").addEventListener("change", (e) => {
    const file = e.target.files[0];
    if (file) pickFirmware(file);
    e.target.value = "";
  });
  $("bootBtn").addEventListener("click", () => boot("vpod"));
  $("addMore").addEventListener("click", addMore);
  $("leaveGame").addEventListener("click", leaveGame);
  $("updateBtn").addEventListener("click", updateRepriseAndExtensions);
  $("installGame").addEventListener("click", () => $("gameFile").click());
  $("gameFile").addEventListener("change", (e) => {
    const file = e.target.files[0];
    if (file) installLocalGame(file);
    e.target.value = "";
  });
  $("closeCatalog").addEventListener("click", closeCatalog);
  $("catalogSearch").addEventListener("input", () => { renderCatalogList().catch(() => {}); });
  $("catalogDialog").addEventListener("click", (e) => {
    if (e.target === $("catalogDialog")) closeCatalog();
  });
  if (STORE_BUILD) {
    $("addMore").hidden = true;
    $("updateBtn").disabled = true;
    $("updateNote").textContent = "Store build: online updates and catalog downloads are off. Import firmware and game ZIPs by hand.";
    $("shelfNote").textContent = "Pick a game you imported and it boots straight into it. Store builds use manual ZIP imports only.";
  } else {
    loadCatalog();
    loadPlayLauncher();
  }
  document.querySelectorAll(".xp-switch button").forEach((el) =>
    el.addEventListener("click", () => showExperience(el.dataset.xp)));
  refreshSystemOptions(STORE_BUILD ? "rockbox" : "reprise");
  if (!STORE_BUILD) {
    loadCatalog();
    loadPlayLauncher();
  }
  refreshShelf();
  showExperience(state.experience);
}

wire();
