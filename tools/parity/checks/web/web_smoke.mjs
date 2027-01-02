#!/usr/bin/env node
/* vPod web host (WASM) parity check driver.
 *
 * Drives a stable, provenance-verified web build in headless Chrome over CDP
 * and measures, with real input automation and screenshots:
 *   - page/shelf load and vPod boot to first presented frame
 *   - click-wheel input via pointer drag on #wheel: @xx / lift bytes reach the
 *     worker and the guest canvas changes; wheel-driven scroll fps
 *   - vPod Play real-world flow: stage game -> guest boots and auto-launches
 *     the game -> Back To Games returns to the game shelf -> a second game
 *     launches from the shelf -> exit from inside the guest (Menu) when the
 *     game supports it
 *   - non-Games menu item divert back to the Games menu (helper extension)
 *   - download/install progress + ETA text when the build shows it
 * Every number is recorded raw in evidence/metrics.json; fps is compared with
 * the macOS baseline in tools/parity/checks/fps/baseline.json.
 *
 * Pure helpers (provenance parsing/verification, fps stats, baseline compare,
 * progress text classification) are exported for the unit tests.
 */
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { createServer } from "node:net";
import { mkdir, mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, relative, resolve } from "node:path";
import { pathToFileURL } from "node:url";

/* ------------------------------------------------------------------ */
/* pure helpers                                                        */
/* ------------------------------------------------------------------ */

export const REQUIRED_PROVENANCE_FILES = ["index.html", "app.js", "vpod-runner.wasm"];

export function parseProvenance(raw) {
  let obj = raw;
  if (typeof raw === "string") {
    try { obj = JSON.parse(raw); } catch (err) { throw new Error("provenance is not valid JSON: " + err.message); }
  }
  if (!obj || typeof obj !== "object" || Array.isArray(obj)) throw new Error("provenance must be a JSON object");
  const source = obj.files || obj.sha256 || null;
  if (!source || typeof source !== "object" || Array.isArray(source)) {
    throw new Error("provenance needs a files or sha256 map of relative path -> sha256");
  }
  const files = {};
  for (const [k, v] of Object.entries(source)) {
    const key = String(k).replace(/^\.?\//, "");
    const val = String(v || "").trim().toLowerCase();
    if (!/^[0-9a-f]{64}$/.test(val)) throw new Error(`provenance hash for ${key || k} is not a sha256`);
    files[key] = val;
  }
  return {
    url: obj.url || obj.base_url || null,
    built_at: obj.built_at || obj.builtAt || obj.built || null,
    git_head: obj.git_head || obj.commit || obj.head || null,
    dirty: obj.dirty ?? null,
    files,
    raw: obj,
  };
}

function normUrl(u) {
  try {
    const url = new URL(u);
    return (url.origin + url.pathname).replace(/\/+$/, "") + "/";
  } catch { return String(u || ""); }
}

function sha256Hex(buf) {
  return createHash("sha256").update(Buffer.from(buf)).digest("hex");
}

async function fetchBytes(url, fetchFn, nonce) {
  const sep = url.includes("?") ? "&" : "?";
  const res = await fetchFn(`${url}${sep}__vpod_probe=${nonce}`, {
    cache: "no-store",
    headers: { "Cache-Control": "no-cache, no-store", Pragma: "no-cache" },
  });
  if (!res.ok) throw new Error(`HTTP ${res.status}`);
  return new Uint8Array(await res.arrayBuffer());
}

/* Fetch every file named by the provenance, compare its sha256 with the
 * expected value, and re-fetch the required entry points after `settleMs` to
 * catch a build that is still moving. */
export async function verifyProvenance(baseUrl, provenance, opts = {}) {
  const fetchFn = opts.fetch || fetch;
  const settleMs = opts.settleMs ?? 1500;
  const sleepFn = opts.sleep || ((ms) => new Promise((r) => setTimeout(r, ms)));
  const nonce = () => `${Date.now()}-${Math.random().toString(16).slice(2)}`;
  const base = normUrl(baseUrl);
  const result = {
    url: base,
    provenance_url: provenance.url || null,
    built_at: provenance.built_at || null,
    git_head: provenance.git_head || null,
    dirty: provenance.dirty ?? null,
    missing: REQUIRED_PROVENANCE_FILES.filter((f) => !(f in provenance.files)),
    mismatches: [],
    files: [],
    stable: null,
  };
  if (provenance.url && normUrl(provenance.url) !== base) {
    result.mismatches.push(`provenance url ${provenance.url} does not match --url ${baseUrl}`);
  }
  for (const [file, expected] of Object.entries(provenance.files)) {
    if (/^https?:\/\//i.test(file)) continue;
    const url = new URL(file, base).href;
    let actual = null;
    let error = null;
    try {
      const bytes = await fetchBytes(url, fetchFn, nonce());
      actual = sha256Hex(bytes);
    } catch (err) { error = err.message || String(err); }
    const match = actual === expected;
    result.files.push({ file, expected, actual, match, error });
    if (!match) result.mismatches.push(`${file}: served sha256 ${actual || "(fetch failed: " + error + ")"} != expected ${expected}`);
  }
  const stableFiles = REQUIRED_PROVENANCE_FILES.filter((f) => f in provenance.files);
  const stableChecks = [];
  if (stableFiles.length) {
    if (settleMs > 0) await sleepFn(settleMs);
    for (const file of stableFiles) {
      const url = new URL(file, base).href;
      let second = null;
      let error = null;
      try { second = sha256Hex(await fetchBytes(url, fetchFn, nonce())); } catch (err) { error = err.message || String(err); }
      const first = result.files.find((f) => f.file === file);
      const ok = !!first && second === first.actual && second === provenance.files[file];
      stableChecks.push({ file, first: first ? first.actual : null, second, ok, error });
      if (!ok) {
        result.mismatches.push(`${file}: changed during verification (first ${first ? first.actual : "?"}, second ${second || "(fetch failed: " + error + ")"}) — moving build`);
      }
    }
  }
  result.stable = stableChecks.every((c) => c.ok);
  result.stable_files = stableChecks;
  result.ok = result.missing.length === 0 && result.mismatches.length === 0;
  return result;
}

export function statsFromTimestamps(timestamps) {
  const t = (timestamps || []).slice().sort((a, b) => a - b);
  if (t.length < 2) {
    return { frames: t.length, fps: 0, p95_ms: null, max_ms: null, window_s: 0 };
  }
  const gaps = [];
  for (let i = 1; i < t.length; i++) gaps.push(t[i] - t[i - 1]);
  gaps.sort((a, b) => a - b);
  const span = t[t.length - 1] - t[0];
  return {
    frames: t.length,
    fps: span > 0 ? (1000 * (t.length - 1)) / span : 0,
    p95_ms: gaps[Math.min(gaps.length - 1, Math.floor(gaps.length * 0.95))],
    max_ms: gaps[gaps.length - 1],
    window_s: span / 1000,
  };
}

export function compareToBaseline(measuredFps, baselineFps, tolerance = {}) {
  const rel = tolerance.relative ?? 0.3;
  const abs = tolerance.absolute_fps ?? 1.0;
  const min = baselineFps * (1 - rel) - abs;
  return {
    measured_fps: measuredFps,
    baseline_fps: baselineFps,
    min_fps: min,
    tolerance: { relative: rel, absolute_fps: abs },
    pass: Number.isFinite(measuredFps) && measuredFps >= min - 1e-9,
    formula: `measured >= baseline*(1-${rel}) - ${abs}`,
  };
}

export function classifyProgressText(text) {
  const s = String(text || "").replace(/\s+/g, " ").trim();
  if (!s) return null;
  const pct = /\d+\s*%/.test(s);
  const speed = /\b(?:KB|MB|GB)\/s\b|\d+\s*\/s\b/.test(s);
  const eta = /\bETA\b/i.test(s);
  const bytes = /\b\d+(?:\.\d+)?\s*(?:B|KB|MB|GB)\b/.test(s);
  if (!pct && !speed && !eta && !bytes) return null;
  return { text: s.slice(0, 200), pct, speed, eta, bytes };
}

/* Guest panic detection from the runner log lines the page prints. The wasm
 * runner logs `fault state DFAR 0x…` / `unmapped read 0x… pc 0x…` when the
 * guest faults (e.g. the known ~20 s shared-core fault, DFAR 0xea00002a
 * pc 0x0817b444) and the guest then shows the OS PANIC screen. */
export function detectPanic(lines) {
  const out = { detected: false, dfar: null, pc: null, lines: [] };
  for (const item of lines || []) {
    const text = String((item && item.text) || item || "");
    if (/fault state DFAR|unmapped read|OS PANIC|software reset requested/i.test(text)) {
      out.detected = true;
      const dfar = text.match(/DFAR\s+(0x[0-9a-f]+)/i) || text.match(/unmapped read\s+(0x[0-9a-f]+)/i);
      const pc = text.match(/\bpc\s+(0x[0-9a-f]+)/i);
      if (dfar && !out.dfar) out.dfar = dfar[1].toLowerCase();
      if (pc && !out.pc) out.pc = pc[1].toLowerCase();
      if (out.lines.length < 6) out.lines.push(text.slice(0, 240));
    }
  }
  return out;
}

/* ------------------------------------------------------------------ */
/* page telemetry (injected at document start in every navigation)     */
/* ------------------------------------------------------------------ */

function installTelemetry() {
  const t = {
    t0: performance.now(),
    frames: [],
    frameSeq: 0,
    inputs: [],
    bootEvents: [],
    workerEvents: [],
    errors: [],
    logs: [],
    progressTexts: [],
    snaps: {},
  };
  window.__webSmoke = t;
  try {
    const origPut = CanvasRenderingContext2D.prototype.putImageData;
    CanvasRenderingContext2D.prototype.putImageData = function (...args) {
      try {
        if (this && this.canvas && this.canvas.id === "screen") {
          t.frameSeq += 1;
          t.frames.push(performance.now());
          if (t.frames.length > 30000) t.frames.splice(0, 10000);
        }
      } catch { /* ignore */ }
      return origPut.apply(this, args);
    };
  } catch { /* ignore */ }
  try {
    const OrigWorker = window.Worker;
    const wrapWorker = function (...args) {
      const w = new OrigWorker(...args);
      let handler = null;
      let current = null;
      const record = (ev) => {
        try {
          const d = (ev && ev.data) || {};
          const rec = { t: performance.now(), type: d.type || "" };
          if (d.type === "event") { rec.kind = d.kind; rec.value = d.value; }
          else if (d.type === "exited") rec.code = d.code;
          else if (d.type === "status" || d.type === "fail") rec.text = String(d.text || "").slice(0, 200);
          else if (d.type === "log") { rec.text = String(d.text || "").slice(0, 300); rec.error = !!d.error; }
          if (d.type === "log") {
            t.logs.push(rec);
            if (t.logs.length > 1200) t.logs.splice(0, 400);
          } else if (d.type !== "frame" && d.type !== "audio") {
            t.workerEvents.push(rec);
            if (t.workerEvents.length > 4000) t.workerEvents.splice(0, 1000);
          }
        } catch { /* ignore */ }
      };
      const wrapHandler = (fn) => function (ev) { record(ev); return fn.apply(this, arguments); };
      const origAdd = w.addEventListener.bind(w);
      const origRemove = w.removeEventListener.bind(w);
      try {
        Object.defineProperty(w, "onmessage", {
          configurable: true,
          get() { return handler; },
          set(fn) {
            if (current) { try { origRemove("message", current); } catch { /* ignore */ } current = null; }
            handler = fn || null;
            if (fn) {
              current = wrapHandler(fn);
              origAdd("message", current);
            }
          },
        });
      } catch { /* ignore */ }
      try {
        w.addEventListener = function (type, fn, opts) {
          if (type === "message" && typeof fn === "function") return origAdd(type, wrapHandler(fn), opts);
          return origAdd(type, fn, opts);
        };
      } catch { /* ignore */ }
      const origPost = w.postMessage.bind(w);
      w.postMessage = function (msg, ...rest) {
        try {
          if (msg && msg.type === "input") {
            const field = msg.bytes ? "bytes" : (msg.input ? "input" : "none");
            const bytes = msg.bytes || msg.input || [];
            t.inputs.push({ t: performance.now(), field, bytes: Array.from(bytes) });
            if (t.inputs.length > 8000) t.inputs.splice(0, 2000);
          } else if (msg && msg.type === "boot") {
            const disk = msg.disk || {};
            const staged = Array.isArray(disk.staged) ? disk.staged : [];
            t.bootEvents.push({
              t: performance.now(),
              mode: msg.mode || null,
              diskKind: disk.kind || null,
              diskLabel: disk.label || null,
              filesCount: Array.isArray(disk.files) ? disk.files.length : 0,
              firmwareBytes: msg.firmware ? (msg.firmware.length || msg.firmware.byteLength || 0) : 0,
              staged: staged.map((s) => ({
                volume: s && s.volume,
                host: s && s.host,
                url: (s && s.url) || null,
                bytesLen: s && s.bytes ? (s.bytes.length || s.bytes.byteLength || 0) : 0,
              })),
            });
            if (t.bootEvents.length > 50) t.bootEvents.splice(0, 20);
          }
        } catch { /* ignore */ }
        return origPost(msg, ...rest);
      };
      return w;
    };
    wrapWorker.prototype = OrigWorker.prototype;
    window.Worker = wrapWorker;
  } catch { /* ignore */ }
  try {
    window.addEventListener("error", (e) => t.errors.push({ t: performance.now(), msg: String((e && e.message) || e) }));
    window.addEventListener("unhandledrejection", (e) => t.errors.push({ t: performance.now(), msg: String(e && e.reason) }));
  } catch { /* ignore */ }
  try {
    const re = /(\d+\s*%|\/\s*s\b|\bETA\b|(?:KB|MB|GB)\/s)/i;
    const seen = [];
    const note = (text) => {
      const s = String(text || "").replace(/\s+/g, " ").trim();
      if (!s || s.length > 200 || !re.test(s)) return;
      if (seen.length && seen[seen.length - 1].text === s) return;
      seen.push({ t: performance.now(), text: s });
      if (seen.length > 300) seen.shift();
      t.progressTexts = seen;
    };
    const obs = new MutationObserver((muts) => {
      for (const m of muts) {
        if (m.type === "characterData") note(m.target && m.target.nodeValue);
        else if (m.type === "childList") {
          for (const n of m.addedNodes || []) {
            if (n.nodeType === 3) note(n.nodeValue);
            else if (n.nodeType === 1) {
              if (n.id === "bars" || n.id === "transfer" || n.id === "gameLoader" || n.id === "statusText" ||
                  (n.className && /bar|progress|loader|transfer/i.test(String(n.className)))) {
                note(n.textContent);
              }
              if (n.querySelectorAll) {
                for (const e of n.querySelectorAll(".bar-text,.loader-detail,#transferDetail,#loaderPhase,.bar-row")) note(e.textContent);
              }
            }
          }
        }
      }
    });
    const startObs = () => {
      if (!document.documentElement) return;
      obs.observe(document.documentElement, { subtree: true, childList: true, characterData: true });
      setInterval(() => {
        for (const sel of ["#bars .bar-text", ".bar-row .bar-text", "#transferDetail", "#loaderDetail", "#loaderPhase", "#statusText"]) {
          for (const el of document.querySelectorAll(sel)) note(el.textContent);
        }
      }, 120);
    };
    if (document.documentElement) startObs(); else window.addEventListener("DOMContentLoaded", startObs);
  } catch { /* ignore */ }
  const canvasData = () => {
    const c = document.getElementById("screen");
    if (!c) return null;
    try { return c.getContext("2d").getImageData(0, 0, c.width, c.height).data; } catch { return null; }
  };
  t.snap = (name) => {
    const d = canvasData();
    if (!d) return null;
    t.snaps[name] = new Uint8ClampedArray(d);
    return { name, bytes: d.length };
  };
  t.hash = (name) => {
    const d = name && t.snaps[name] ? t.snaps[name] : canvasData();
    if (!d) return null;
    let h = 2166136261 >>> 0;
    let nonblack = 0;
    let samples = 0;
    for (let i = 0; i < d.length; i += 8) {
      h ^= d[i]; h = Math.imul(h, 16777619) >>> 0;
      h ^= d[i + 1]; h = Math.imul(h, 16777619) >>> 0;
      h ^= d[i + 2]; h = Math.imul(h, 16777619) >>> 0;
      if (d[i] > 16 || d[i + 1] > 16 || d[i + 2] > 16) nonblack++;
      samples++;
    }
    return { hash: h.toString(16), nonblack_frac: samples ? nonblack / samples : 0 };
  };
  t.diff = (a, b) => {
    const da = t.snaps[a];
    const db = b && t.snaps[b] ? t.snaps[b] : canvasData();
    if (!da || !db || da.length !== db.length) return null;
    let diff = 0;
    const total = da.length / 4;
    for (let i = 0; i < da.length; i += 4) {
      if (Math.abs(da[i] - db[i]) > 24 || Math.abs(da[i + 1] - db[i + 1]) > 24 || Math.abs(da[i + 2] - db[i + 2]) > 24) diff++;
    }
    return diff / total;
  };
}

/* ------------------------------------------------------------------ */
/* CDP + Chrome plumbing                                               */
/* ------------------------------------------------------------------ */

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function findChrome() {
  const env = process.env.VPOD_WEB_CHROME;
  const candidates = [
    env,
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    "/Applications/Chromium.app/Contents/MacOS/Chromium",
    "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
    "/usr/bin/google-chrome",
    "/usr/bin/chromium",
    "/usr/bin/chromium-browser",
    "google-chrome",
    "chromium",
  ].filter(Boolean);
  for (const c of candidates) {
    if (c.includes("/") ? existsSync(c) : true) return c;
  }
  return null;
}

function freePort() {
  return new Promise((res, rej) => {
    const srv = createServer();
    srv.unref();
    srv.on("error", rej);
    srv.listen(0, "127.0.0.1", () => {
      const { port } = srv.address();
      srv.close(() => res(port));
    });
  });
}

class Cdp {
  constructor(wsUrl) {
    this.wsUrl = wsUrl;
    this.nextId = 1;
    this.pending = new Map();
    this.listeners = new Map();
    this.events = [];
  }
  async connect() {
    this.ws = new WebSocket(this.wsUrl);
    await new Promise((res, rej) => {
      this.ws.onopen = res;
      this.ws.onerror = (e) => rej(new Error("CDP websocket error: " + (e && e.message || e)));
    });
    this.ws.onmessage = (ev) => {
      let msg;
      try { msg = JSON.parse(ev.data); } catch { return; }
      if (msg.id && this.pending.has(msg.id)) {
        const { res, rej, method } = this.pending.get(msg.id);
        this.pending.delete(msg.id);
        if (msg.error) rej(new Error(`${method}: ${msg.error.message || JSON.stringify(msg.error)}`));
        else res(msg.result || {});
      } else if (msg.method) {
        this.events.push(msg);
        if (this.events.length > 4000) this.events.splice(0, 1000);
        for (const fn of this.listeners.get(msg.method) || []) fn(msg.params || {});
      }
    };
    this.ws.onclose = () => {
      for (const { rej } of this.pending.values()) rej(new Error("CDP websocket closed"));
      this.pending.clear();
    };
  }
  on(method, fn) {
    if (!this.listeners.has(method)) this.listeners.set(method, []);
    this.listeners.get(method).push(fn);
  }
  send(method, params = {}) {
    const id = this.nextId++;
    this.ws.send(JSON.stringify({ id, method, params }));
    return new Promise((res, rej) => this.pending.set(id, { res, rej, method }));
  }
  close() {
    try { this.ws.close(); } catch { /* ignore */ }
  }
}

async function launchChrome({ chromePath, headless = true, profileDir }) {
  const port = await freePort();
  const args = [
    `--remote-debugging-port=${port}`,
    `--user-data-dir=${profileDir}`,
    "--no-first-run",
    "--no-default-browser-check",
    "--disable-extensions",
    "--disable-background-networking",
    "--disable-component-update",
    "--disable-sync",
    "--disable-translate",
    "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding",
    "--disable-backgrounding-occluded-windows",
    "--autoplay-policy=no-user-gesture-required",
    "--mute-audio",
    "--window-size=1440,1000",
    "--hide-scrollbars",
    "--force-device-scale-factor=1",
  ];
  if (headless) args.push("--headless=new");
  args.push("about:blank");
  const child = spawn(chromePath, args, { stdio: ["ignore", "ignore", "pipe"] });
  let stderr = "";
  child.stderr.on("data", (d) => { stderr = (stderr + String(d)).slice(-4000); });
  const deadline = Date.now() + 25000;
  let page = null;
  while (Date.now() < deadline) {
    if (child.exitCode !== null) throw new Error(`Chrome exited early (${child.exitCode}): ${stderr.slice(-500)}`);
    try {
      const res = await fetch(`http://127.0.0.1:${port}/json/list`);
      const list = await res.json();
      page = list.find((t) => t.type === "page" && t.webSocketDebuggerUrl);
      if (page) break;
    } catch { /* not ready */ }
    await sleep(200);
  }
  if (!page) {
    try { child.kill("SIGKILL"); } catch { /* ignore */ }
    throw new Error("Chrome DevTools endpoint did not come up: " + stderr.slice(-500));
  }
  return { child, port, page, stderr: () => stderr };
}

/* ------------------------------------------------------------------ */
/* driver                                                              */
/* ------------------------------------------------------------------ */

function parseArgs(argv) {
  const opts = {
    host: "web", out: "", url: "", provenance: "", root: process.cwd(),
    seconds: 4, game: "", game2: "", chrome: "", headless: true, keep: false,
    allowUnverified: false,
    timeoutBoot: 120000, timeoutGame: 180000, timeoutStep: 30000,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const val = () => {
      if (i + 1 >= argv.length) throw new Error(`missing value for ${a}`);
      return argv[++i];
    };
    if (a === "--host") opts.host = val();
    else if (a === "--out") opts.out = val();
    else if (a === "--url") opts.url = val();
    else if (a === "--provenance") opts.provenance = val();
    else if (a === "--root") opts.root = val();
    else if (a === "--seconds") opts.seconds = Number(val());
    else if (a === "--game") opts.game = val();
    else if (a === "--game2") opts.game2 = val();
    else if (a === "--chrome") opts.chrome = val();
    else if (a === "--headed") opts.headless = false;
    else if (a === "--keep") opts.keep = true;
    else if (a === "--allow-unverified") opts.allowUnverified = true;
    else if (a === "--timeout-boot") opts.timeoutBoot = Number(val());
    else if (a === "--timeout-game") opts.timeoutGame = Number(val());
    else if (a === "--timeout-step") opts.timeoutStep = Number(val());
    else throw new Error(`unknown argument: ${a}`);
  }
  if (!opts.out) throw new Error("--out is required");
  if (!opts.host) opts.host = "web";
  if (!Number.isFinite(opts.seconds) || opts.seconds <= 0) opts.seconds = 4;
  return opts;
}

function nowIso() { return new Date().toISOString().replace(/\.\d+Z$/, "Z"); }

function relPath(root, p) {
  const r = relative(resolve(root), resolve(p));
  return r && !r.startsWith("..") ? r : p;
}

async function writeJson(path, obj) {
  await mkdir(dirname(path), { recursive: true });
  await writeFile(path, JSON.stringify(obj, null, 2) + "\n", "utf8");
}

async function main(argv) {
  let opts;
  try { opts = parseArgs(argv); } catch (err) {
    console.error("web-smoke: " + err.message);
    return 2;
  }
  const root = resolve(opts.root);
  const out = resolve(opts.out);
  const check = "web-smoke";
  const host = opts.host;
  const evDir = join(out, "evidence", `${check}-${host}`);
  const shotsDir = join(evDir, "screenshots");
  await mkdir(shotsDir, { recursive: true });
  const logPath = join(evDir, "log.txt");
  const logLines = [];
  const log = async (line) => {
    const s = `[${new Date().toISOString()}] ${line}`;
    logLines.push(s);
    console.log(s);
    await writeFile(logPath, logLines.join("\n") + "\n", "utf8");
  };

  const contractPath = join(out, `${check}-${host}.json`);
  const emit = async (status, detail, evidence, rows) => {
    const data = {
      check, host, status, detail, evidence: relPath(root, evidence), at: nowIso(),
    };
    if (rows) data.rows = rows;
    await writeJson(contractPath, data);
    return status === "fail" ? 1 : 0;
  };
  const skip = async (detail) => {
    await log("skip: " + detail);
    return emit("skip", detail, logPath);
  };

  if (!opts.url) return skip("no stable web build URL (pass --url or set VPOD_WEB_URL; waiting for VPOD-46/47 stable build URL/port)");
  let provenanceRaw = opts.provenance;
  if (!provenanceRaw && process.env.VPOD_WEB_PROVENANCE) provenanceRaw = process.env.VPOD_WEB_PROVENANCE;
  if (!provenanceRaw && !opts.allowUnverified) {
    return skip("no verified build provenance (pass --provenance <file|json> or set VPOD_WEB_PROVENANCE; refusing to measure an unverified or moving web build)");
  }
  if (provenanceRaw && existsSync(provenanceRaw)) {
    try { provenanceRaw = await readFile(provenanceRaw, "utf8"); }
    catch (err) { return skip(`provenance file unreadable: ${err.message}`); }
  } else if (provenanceRaw && !provenanceRaw.trim().startsWith("{")) {
    return skip(`provenance file not found: ${provenanceRaw}`);
  }
  const chromePath = opts.chrome || findChrome();
  if (!chromePath) return skip("no Chrome/Chromium executable found (set VPOD_WEB_CHROME)");

  /* ---- 1. provenance ---- */
  let provenance = null;
  if (provenanceRaw) {
    try {
      provenance = parseProvenance(provenanceRaw);
    } catch (err) {
      await log("provenance parse failed: " + err.message);
      return emit("fail", `invalid provenance: ${err.message}`, logPath, null);
    }
    const pv = await verifyProvenance(opts.url, provenance, { settleMs: 1500 });
    await writeJson(join(evDir, "provenance.json"), pv);
    for (const f of pv.files) await log(`provenance ${f.match ? "OK  " : "FAIL"} ${f.file} ${f.actual || f.error || ""}`);
    if (!pv.ok) {
      const detail = pv.missing.length
        ? `provenance does not cover required files: ${pv.missing.join(", ")}`
        : `build provenance mismatch: ${pv.mismatches.slice(0, 4).join("; ")}`;
      await log(detail);
      const rows = Object.fromEntries(["boot", "wheel", "fps", "games", "homebrew"].map((r) => [r, { status: "fail", detail, evidence: relPath(root, join(evDir, "provenance.json")) }]));
      return emit("fail", detail, join(evDir, "provenance.json"), rows);
    }
    await log(`provenance verified: ${Object.keys(provenance.files).length} files, stable over 1.5s, git_head ${pv.git_head || "?"} built_at ${pv.built_at || "?"}`);
  } else {
    await log("WARNING: --allow-unverified set; provenance not checked");
  }

  /* ---- 2. fetch manifest + helper extension probe ---- */
  const baseUrl = opts.url.endsWith("/") ? opts.url : opts.url + "/";
  let manifest = null;
  let helperProbe = { candidates: [], strings: {}, baseline: null };
  try {
    const res = await fetch(new URL("assets/manifest.json", baseUrl), { cache: "no-store" });
    if (res.ok) manifest = await res.json();
  } catch (err) { await log("manifest fetch failed: " + err.message); }
  {
    if (manifest) await writeJson(join(evDir, "served-manifest.json"), manifest);
    const baseline = new Set([
      "album-artists", "appearance", "better-keyboard", "clicker-modes", "dsp", "equalizer",
      "eu-volume-limit", "extension-info", "file-info", "folder-sync", "homebrew",
      "iridium-credits-help", "playback-queue", "voice-memos", "play-launcher", "play-usb-debug",
    ]);
    const exts = manifest ? (manifest.extensions || []).map(String) : [];
    const forced = String(process.env.VPOD_WEB_HELPER_EXT || "").split(",").map((s) => s.trim()).filter(Boolean);
    const scan = Array.from(new Set([...exts.filter((e) => /play|menu|guard|divert|helper/i.test(e)), "play-launcher", ...forced]));
    for (const id of scan) {
      try {
        const res = await fetch(new URL(`assets/extensions/${id}.rvx`, baseUrl), { cache: "no-store" });
        if (!res.ok) { helperProbe.strings[id] = { error: `HTTP ${res.status}` }; continue; }
        const bytes = new Uint8Array(await res.arrayBuffer());
        const ascii = Buffer.from(bytes).toString("latin1");
        const strings = ascii.match(/[ -~]{4,}/g) || [];
        const hits = Array.from(new Set(strings.filter((s) => /divert|non-games|games menu|menu_guard|menu guard|redirect.*games|games.*redirect/i.test(s)))).slice(0, 40);
        const hooks = Array.from(new Set(strings.filter((s) => /GamesService|ResetAfterGame|BuildList/i.test(s)))).slice(0, 20);
        helperProbe.strings[id] = { divert_hits: hits, game_hooks: hooks };
        if (hits.length && id !== "play-usb-debug") helperProbe.candidates.push({ id, hits });
      } catch (err) { helperProbe.strings[id] = { error: String(err.message) }; }
    }
    const novel = exts.filter((e) => !baseline.has(e) && /play|menu|guard|divert|helper/i.test(e));
    for (const id of novel) {
      if (!helperProbe.candidates.some((c) => c.id === id)) helperProbe.candidates.push({ id, hits: ["novel extension id"] });
    }
    for (const id of forced) {
      if (!helperProbe.candidates.some((c) => c.id === id)) helperProbe.candidates.push({ id, hits: ["VPOD_WEB_HELPER_EXT"] });
    }
    await log(`served extensions: ${exts.length ? exts.join(", ") : "(no assets/manifest.json)"}; playLauncher=${manifest ? (manifest.playLauncher || "(none)") : "n/a"}; helper candidates: ${helperProbe.candidates.map((c) => c.id).join(", ") || "(none)"}`);
  }

  /* ---- 3. baseline ---- */
  let baseline = null;
  try {
    baseline = JSON.parse(await readFile(join(root, "tools/parity/checks/fps/baseline.json"), "utf8"));
  } catch { /* use fallback */ }
  const macWheelBaseline = baseline?.hosts?.macos?.phases?.wheel_scroll?.fps ?? 23.56;
  const tolerance = baseline?.tolerance || { relative: 0.3, absolute_fps: 1.0 };
  const macVideoBaseline = baseline?.hosts?.macos?.phases?.video_playback?.fps ?? 25.03;
  const videoFloor = baseline?.video_floor?.fps ?? 25.0;

  /* ---- 4. browser ---- */
  const profileDir = await mkdtemp(join(tmpdir(), "vpod-web-smoke-"));
  let chrome = null;
  let cdp = null;
  const metrics = {
    url: baseUrl,
    provenance: provenance ? { git_head: provenance.git_head, built_at: provenance.built_at, files: Object.keys(provenance.files).length } : "unverified",
    helper_probe: helperProbe,
    baseline: { macos_wheel_scroll_fps: macWheelBaseline, tolerance, macos_video_fps: macVideoBaseline, video_floor: videoFloor },
    steps: [],
    timings_ms: {},
    fps: {},
    wheel: {},
    progress: {},
    play: {},
    screenshots: [],
    console_errors: [],
    page_errors: [],
  };
  const steps = [];
  const recordStep = async (name, status, detail, extra = {}) => {
    steps.push({ name, status, detail, ...extra });
    metrics.steps = steps;
    await log(`step ${name}: ${status} — ${detail}`);
  };
  const shot = async (name) => {
    try {
      const r = await cdp.send("Page.captureScreenshot", { format: "png" });
      const p = join(shotsDir, name);
      await writeFile(p, Buffer.from(r.data, "base64"));
      metrics.screenshots.push(relative(evDir, p));
      return p;
    } catch (err) { await log(`screenshot ${name} failed: ${err.message}`); return null; }
  };
  const canvasPng = async (name) => {
    try {
      const data = await evalJs(cdp, `(() => { const c = document.getElementById("screen"); return c ? c.toDataURL("image/png") : null; })()`);
      if (typeof data === "string" && data.startsWith("data:image/png;base64,")) {
        const p = join(shotsDir, name);
        await writeFile(p, Buffer.from(data.slice("data:image/png;base64,".length), "base64"));
        metrics.screenshots.push(relative(evDir, p));
        return p;
      }
    } catch (err) { await log(`canvas ${name} failed: ${err.message}`); }
    return null;
  };
  const evalJs = async (client, expr) => {
    const r = await client.send("Runtime.evaluate", { expression: expr, awaitPromise: true, returnByValue: true, userGesture: true });
    if (r.exceptionDetails) {
      return { __error: r.exceptionDetails.exception?.description || r.exceptionDetails.text || "evaluation error" };
    }
    return r.result ? r.result.value : undefined;
  };
  const waitFor = async (expr, timeoutMs, label, intervalMs = 250) => {
    const t0 = Date.now();
    let last;
    while (Date.now() - t0 < timeoutMs) {
      last = await evalJs(cdp, expr);
      if (last && typeof last === "object" && last.__error) throw new Error(`${label}: ${last.__error}`);
      if (last) return { ok: true, value: last, ms: Date.now() - t0 };
      await sleep(intervalMs);
    }
    return { ok: false, value: last, ms: Date.now() - t0 };
  };
  const pageNow = () => evalJs(cdp, "performance.now()");
  const uiState = () => evalJs(cdp, `(() => {
    const t = window.__webSmoke || {};
    const $ = (id) => document.getElementById(id);
    const txt = (id) => ($(id) ? ($(id).textContent || "").trim() : "");
    const cards = Array.from(document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game"));
    const leave = $("leaveGame");
    const loader = $("gameLoader");
    return {
      ready: document.readyState,
      status: txt("statusText"),
      bodyClass: document.body ? document.body.className : "",
      deviceClass: $("device") ? $("device").className : "",
      xpPlay: !!document.querySelector('.xp-switch button[data-xp="play"][aria-pressed="true"]'),
      xpVpod: !!document.querySelector('.xp-switch button[data-xp="vpod"][aria-pressed="true"]'),
      shelfCards: cards.length,
      shelfNames: cards.map((c) => ((c.querySelector("strong") || c).textContent || "").trim()).filter(Boolean).slice(0, 90),
      leaveHidden: !leave || !!leave.hidden || leave.offsetParent === null,
      leaveText: leave ? (leave.textContent || "").trim() : "",
      loaderHidden: !loader || !!loader.hidden || getComputedStyle(loader).display === "none",
      loaderPhase: txt("loaderPhase"),
      loaderDetail: txt("loaderDetail"),
      transferDetail: txt("transferDetail"),
      barsText: Array.from(document.querySelectorAll("#bars .bar-text, .bar-row .bar-text")).map((e) => (e.textContent || "").trim()).filter(Boolean),
      gameTitle: txt("gameTitle"),
      logTail: $("log") ? $("log").innerText.split("\\n").slice(-10) : [],
      frames: t.frameSeq || 0,
      inputs: (t.inputs || []).length,
      bootEvents: (t.bootEvents || []).slice(-4),
      workerEvents: (t.workerEvents || []).slice(-30),
      progressTexts: (t.progressTexts || []).slice(-12),
      errors: t.errors || [],
    };
  })()`);
  const clickAt = async (x, y, holdMs = 40) => {
    await cdp.send("Input.dispatchMouseEvent", { type: "mouseMoved", x, y, button: "none" });
    await cdp.send("Input.dispatchMouseEvent", { type: "mousePressed", x, y, button: "left", buttons: 1, clickCount: 1 });
    if (holdMs > 0) await sleep(holdMs);
    await cdp.send("Input.dispatchMouseEvent", { type: "mouseReleased", x, y, button: "left", buttons: 0, clickCount: 1 });
  };
  const rectOf = (selectorExpr) => evalJs(cdp, `(() => {
    const el = ${selectorExpr};
    if (!el) return null;
    const r = el.getBoundingClientRect();
    if (!r.width || !r.height) return null;
    return { x: r.left + r.width / 2, y: r.top + r.height / 2, left: r.left, top: r.top, width: r.width, height: r.height };
  })()`);
  const clickSelector = async (selector, label) => {
    const rect = await rectOf(`document.querySelector(${JSON.stringify(selector)})`);
    if (rect) {
      await clickAt(rect.x, rect.y);
      return { method: "mouse", rect };
    }
    const clicked = await evalJs(cdp, `(() => { const el = document.querySelector(${JSON.stringify(selector)}); if (!el) return false; el.click(); return true; })()`);
    return { method: clicked ? "dom-click" : "missing", rect: null };
  };
  const clickGameCard = async (nameOrId) => {
    const target = JSON.stringify(String(nameOrId).toLowerCase());
    const rect = await evalJs(cdp, `(() => {
      const cards = Array.from(document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game"));
      const want = ${target};
      const card = cards.find((c) => ((c.querySelector("strong") || c).textContent || "").trim().toLowerCase() === want)
        || cards.find((c) => ((c.querySelector("strong") || c).textContent || "").trim().toLowerCase().includes(want))
        || cards.find((c) => ((c.title || "") + " " + (c.textContent || "")).toLowerCase().includes(want));
      if (!card) return null;
      card.scrollIntoView({ block: "center" });
      const r = card.getBoundingClientRect();
      const name = ((card.querySelector("strong") || card).textContent || "").trim();
      if (!r.width || !r.height) return { name, x: 0, y: 0, missing: true };
      return { name, x: r.left + r.width / 2, y: r.top + r.height / 2 };
    })()`);
    if (!rect || rect.missing) return { clicked: false, name: rect ? rect.name : null };
    await clickAt(rect.x, rect.y);
    return { clicked: true, name: rect.name };
  };
  const wheelGeometry = () => evalJs(cdp, `(() => {
    const el = document.getElementById("wheel");
    if (!el) return null;
    const r = el.getBoundingClientRect();
    return { cx: r.left + r.width / 2, cy: r.top + r.height / 2, radius: Math.min(r.width, r.height) / 2 };
  })()`);
  const dragWheel = async (detents = 6) => {
    const g = await wheelGeometry();
    if (!g) throw new Error("no #wheel element");
    const ring = g.radius * 0.78;
    const pt = (deg) => ({ x: g.cx + ring * Math.sin(deg * Math.PI / 180), y: g.cy - ring * Math.cos(deg * Math.PI / 180) });
    const start = pt(0);
    await cdp.send("Input.dispatchMouseEvent", { type: "mouseMoved", x: start.x, y: start.y, button: "none" });
    await cdp.send("Input.dispatchMouseEvent", { type: "mousePressed", x: start.x, y: start.y, button: "left", buttons: 1, clickCount: 1 });
    const stepDeg = 4.5;
    for (let i = 1; i <= detents; i++) {
      const p = pt(i * stepDeg);
      await cdp.send("Input.dispatchMouseEvent", { type: "mouseMoved", x: p.x, y: p.y, button: "left", buttons: 1 });
      await sleep(55);
    }
    const end = pt(detents * stepDeg);
    await cdp.send("Input.dispatchMouseEvent", { type: "mouseReleased", x: end.x, y: end.y, button: "left", buttons: 0, clickCount: 1 });
  };
  const pressMenu = async () => {
    const g = await wheelGeometry();
    if (!g) throw new Error("no #wheel element");
    const ring = g.radius * 0.78;
    await clickAt(g.cx, g.cy - ring, 70);
  };
  const clickSelect = async () => {
    const g = await wheelGeometry();
    if (!g) throw new Error("no #wheel element");
    await clickAt(g.cx, g.cy, 40);
  };
  const framesIn = (a, b) => evalJs(cdp, `(() => { const t = window.__webSmoke; if (!t) return []; return t.frames.filter((x) => x >= ${Number(a)} && x <= ${Number(b)}); })()`);
  const inputsIn = (a, b) => evalJs(cdp, `(() => { const t = window.__webSmoke; if (!t) return []; return t.inputs.filter((x) => x.t >= ${Number(a)} && x.t <= ${Number(b)}); })()`);
  const workerEventsSince = (tMin) => evalJs(cdp, `(() => { const t = window.__webSmoke; if (!t) return []; return t.workerEvents.filter((e) => e.t >= ${Number(tMin)}); })()`);
  const progressSince = (tMin) => evalJs(cdp, `(() => { const t = window.__webSmoke; if (!t) return []; return t.progressTexts.filter((e) => e.t >= ${Number(tMin)}); })()`);
  const snap = (name) => evalJs(cdp, `window.__webSmoke && window.__webSmoke.snap(${JSON.stringify(name)})`);
  const hashNow = (name) => evalJs(cdp, `window.__webSmoke && window.__webSmoke.hash(${JSON.stringify(name || "")})`);
  const diffSnap = (a, b) => evalJs(cdp, `window.__webSmoke && window.__webSmoke.diff(${JSON.stringify(a)}, ${JSON.stringify(b || "")})`);
  const navigate = async (url) => {
    await cdp.send("Page.navigate", { url });
    const t0 = Date.now();
    while (Date.now() - t0 < 45000) {
      const ready = await evalJs(cdp, "document.readyState === 'complete'");
      if (ready === true) return Date.now() - t0;
      await sleep(200);
    }
    return -1;
  };
  const ensureShelf = async (label) => {
    const r = await waitFor(`(() => { const cards = document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game"); return cards.length > 0 ? cards.length : 0; })()`, opts.timeoutStep, label);
    return r;
  };

  try {
    chrome = await launchChrome({ chromePath, headless: opts.headless, profileDir });
    cdp = new Cdp(chrome.page.webSocketDebuggerUrl);
    await cdp.connect();
    cdp.on("Runtime.consoleAPICalled", (p) => {
      if (p.type === "error" || p.type === "assert") {
        metrics.console_errors.push(p.args.map((a) => a.value ?? a.description ?? "").join(" ").slice(0, 300));
      }
    });
    cdp.on("Runtime.exceptionThrown", (p) => {
      metrics.console_errors.push("EXCEPTION: " + (p.exceptionDetails?.exception?.description || p.exceptionDetails?.text || "").slice(0, 300));
    });
    await cdp.send("Page.enable");
    await cdp.send("Runtime.enable");
    await cdp.send("Log.enable");
    await cdp.send("Emulation.setDeviceMetricsOverride", { width: 1440, height: 1000, deviceScaleFactor: 1, mobile: false });
    await cdp.send("Page.addScriptToEvaluateOnNewDocument", { source: `(${installTelemetry.toString()})();` });

    /* ================= PHASE A: vPod boot + wheel + fps ================= */
    const navMs = await navigate(baseUrl);
    metrics.timings_ms.navigate_load = navMs;
    let shelf = await ensureShelf("shelf did not render");
    if (!shelf.ok) {
      await shot("01-shelf-failed.png");
      await recordStep("shelf", "fail", "game shelf did not render any cards within timeout");
      throw new Error("game shelf did not render any cards — aborting run before boot/Play phases");
    } else {
      await log(`shelf ready: ${shelf.value} cards in ${shelf.ms} ms`);
      await recordStep("shelf", "pass", `${shelf.value} game cards rendered`);
    }
    await sleep(500);
    await shot("01-shelf.png");
    const initialUi = await uiState();
    metrics.shelf = { cards: initialUi.shelfCards, names: initialUi.shelfNames.slice(0, 12) };

    const clickVpod = await clickSelector('.xp-switch button[data-xp="vpod"]', "vpod tab");
    await log(`clicked vPod tab via ${clickVpod.method}`);
    let vpodBootStarted = null;
    {
      const t0 = Date.now();
      let fallbackClicked = false;
      while (Date.now() - t0 < 20000) {
        const ui = await uiState();
        const bootEvent = ui.bootEvents.length > 0 || ui.workerEvents.some((e) => e.type === "up" || e.type === "status") || ui.frames > 0;
        if (bootEvent) { vpodBootStarted = Date.now() - t0; break; }
        if (!ui.xpVpod) await clickSelector('.xp-switch button[data-xp="vpod"]', "vpod tab");
        const busy = /fetch|load|compil|start|stag|boot|power|prepar/i.test(ui.status) ||
          (ui.progressTexts && ui.progressTexts.length > 0);
        /* The page auto-boots on load (OPFS demo store); only fall back to
         * clicking the buttons when nothing has started after 6 s, so we never
         * race a second demo-store/firmware fetch against the auto boot. */
        if (ui.xpVpod && !busy && !fallbackClicked && Date.now() - t0 > 6000) {
          fallbackClicked = true;
          const demoBtn = await rectOf(`document.getElementById("demoStore")`);
          if (demoBtn) await clickSelector("#demoStore", "demo store button");
          const bootBtn = await rectOf(`document.getElementById("bootBtn")`);
          if (bootBtn) await clickSelector("#bootBtn", "boot button");
        }
        await sleep(500);
      }
    }
    const bootFirstFrame = await waitFor(`(() => { const t = window.__webSmoke; return t && t.frameSeq > 0 ? t.frames[0] : 0; })()`, opts.timeoutBoot, "vPod first frame", 250);
    let vpodBootOk = false;
    if (bootFirstFrame.ok) {
      vpodBootOk = true;
      const firstFramePageMs = bootFirstFrame.value;
      metrics.timings_ms.vpod_first_frame_page = firstFramePageMs;
      metrics.timings_ms.vpod_first_frame_from_click = firstFramePageMs - (await evalJs(cdp, `(() => { const t = window.__webSmoke; return t && t.bootEvents.length ? t.bootEvents[0].t : 0; })()`));
      metrics.timings_ms.vpod_boot_started = vpodBootStarted;
      await recordStep("vpod_boot", "pass", `first frame presented at page t=${firstFramePageMs.toFixed(0)} ms (boot event found after ${vpodBootStarted ?? "?"} ms)`);
    } else {
      await shot("02-vpod-boot-failed.png");
      await recordStep("vpod_boot", "fail", `no frame presented within ${opts.timeoutBoot} ms`);
    }
    await sleep(1200);
    await shot("02-vpod-boot.png");
    await canvasPng("canvas-vpod-menu.png");
    await snap("menu");

    /* menu idle fps */
    {
      const a = await pageNow();
      await sleep(opts.seconds * 1000);
      const b = await pageNow();
      const ts = await framesIn(a, b);
      metrics.fps.menu_idle = statsFromTimestamps(ts);
      await log(`menu_idle fps: ${metrics.fps.menu_idle.fps.toFixed(2)} (${metrics.fps.menu_idle.frames} frames)`);
    }
    /* present cadence of the boot-to-menu burst (all frames presented so far) */
    {
      const ts = await framesIn(0, (await pageNow()) + 50);
      metrics.fps.boot_burst = statsFromTimestamps(ts);
      await log(`boot burst: ${metrics.fps.boot_burst.frames} frames, ${metrics.fps.boot_burst.fps.toFixed(2)} fps over ${metrics.fps.boot_burst.window_s.toFixed(2)} s`);
    }

    /* wheel input + wheel-scroll fps */
    if (vpodBootOk) {
      const before = await hashNow("");
      await snap("wheel_before");
      await shot("03-vpod-wheel-before.png");
      const tDragA = await pageNow();
      const inputsBefore = await evalJs(cdp, "window.__webSmoke.inputs.length");
      await dragWheel(6);
      const tDragB = await pageNow();
      const inputWait = await waitFor(`(() => { const t = window.__webSmoke; return t && t.frames.some((x) => x > ${Number(tDragA)}) ? t.frames.filter((x) => x > ${Number(tDragA)}).length : 0; })()`, 4000, "wheel frame", 150);
      await sleep(600);
      const after = await hashNow("");
      await snap("wheel_after");
      const diff = await diffSnap("wheel_before", "");
      await shot("04-vpod-wheel-after.png");
      await canvasPng("canvas-vpod-wheel-after.png");
      const inputs = await inputsIn(tDragA, (await pageNow()) + 50);
      const allInputs = await evalJs(cdp, `(() => { const t = window.__webSmoke; return t.inputs.slice(${inputsBefore}).map((x) => ({ t: x.t, field: x.field, bytes: x.bytes })); })()`);
      const flat = (allInputs || []).map((x) => x.bytes || []);
      const atxx = flat.filter((b) => b[0] === 0x40).length;
      const lifts = flat.filter((b) => b.includes(0x26)).length;
      const selects = flat.filter((b) => b.includes(0x0a)).length;
      const allByteValues = flat.flat();
      const numericBytes = allByteValues.filter((b) => typeof b === "number" && b >= 0 && b <= 255).length;
      const inputField = (allInputs || []).length ? allInputs[0].field : null;
      const lastInput = (allInputs || []).reduce((m, x) => Math.max(m, x.t), 0);
      const framesAfter = await framesIn(tDragA, (await pageNow()) + 50);
      const firstFrameAfter = framesAfter.length ? framesAfter[0] : null;
      const latency = firstFrameAfter && lastInput ? Math.max(0, firstFrameAfter - lastInput) : null;
      const scrollStats = statsFromTimestamps(framesAfter);
      metrics.wheel = {
        detents_requested: 6,
        inputs_sent: flat.length,
        atxx_bytes: atxx,
        lift_bytes: lifts,
        select_bytes: selects,
        input_field: inputField,
        bytes_total: allByteValues.length,
        bytes_numeric: numericBytes,
        bytes_non_numeric: allByteValues.length - numericBytes,
        sample_payloads: (allInputs || []).slice(0, 4).map((x) => ({ field: x.field, bytes: x.bytes })),
        canvas_before: before,
        canvas_after: after,
        canvas_diff: diff,
        canvas_changed: typeof diff === "number" ? diff > 0.0005 : before?.hash !== after?.hash,
        first_frame_latency_ms: latency,
        frames_after_input: framesAfter.length,
      };
      metrics.fps.wheel_scroll = scrollStats;
      await log(`wheel: ${flat.length} input messages, ${atxx} @xx, ${lifts} lift, canvas diff ${diff}, latency ${latency} ms, scroll fps ${scrollStats.fps.toFixed(2)}`);
      await recordStep("wheel", atxx >= 4 && lifts >= 1 && metrics.wheel.canvas_changed ? "pass" : "fail",
        `pointer drag: ${flat.length} messages (${atxx} @xx, ${lifts} lift, field '${inputField}', ${allByteValues.length - numericBytes} non-numeric bytes), canvas diff ${diff === null ? "n/a" : diff.toFixed(4)}, first-frame latency ${latency === null ? "n/a" : latency.toFixed(0) + " ms"}`);
      /* select click */
      await snap("sel_before");
      await clickSelect();
      await sleep(1200);
      const selDiff = await diffSnap("sel_before", "");
      const selInputs = await evalJs(cdp, `(() => { const t = window.__webSmoke; return t.inputs.slice(-6).map((x) => x.bytes); })()`);
      metrics.wheel.select = { canvas_diff: selDiff, recent_inputs: selInputs };
      await log(`select click: canvas diff ${selDiff}, recent inputs ${JSON.stringify(selInputs)}`);
    } else {
      await recordStep("wheel", "fail", "skipped: vPod guest never presented a frame");
    }

    /* collect Phase A runner logs (they reset on the next navigation) */
    const phaseALogs = await evalJs(cdp, "window.__webSmoke ? window.__webSmoke.logs : []");
    const phaseAPanic = detectPanic(phaseALogs);

    /* ================= PHASE B: vPod Play full flow ================= */
    const navMs2 = await navigate(baseUrl);
    metrics.timings_ms.play_reload = navMs2;
    await log(`reloaded page for Play flow in ${navMs2} ms`);
    {
      const ui = await uiState();
      if (!ui.xpPlay) { await clickSelector('.xp-switch button[data-xp="play"]', "play tab"); await sleep(200); }
    }
    await ensureShelf("play shelf did not render");
    await sleep(400);
    await shot("05-play-shelf.png");
    let playUi = await uiState();
    const shelfNames = playUi.shelfNames || [];
    const preferred = ["2048", "dice", "invadrox", "spacerocks", "gravity-defied", "bounce", "doom"];
    const pick = (wanted, exclude) => {
      if (wanted) {
        const w = wanted.toLowerCase();
        return shelfNames.find((n) => n.toLowerCase() === w) || shelfNames.find((n) => n.toLowerCase().includes(w)) || null;
      }
      const candidates = preferred.map((p) => shelfNames.find((n) => n.toLowerCase().includes(p))).filter(Boolean);
      return candidates.find((n) => n !== exclude) || shelfNames.find((n) => n !== exclude) || null;
    };
    const game1 = pick(opts.game, null);
    const game2 = pick(opts.game2, game1);
    metrics.play.games = { game1, game2, shelf_count: shelfNames.length };
    if (!game1) {
      await recordStep("play_launch", "fail", "no game card found on the shelf to launch");
    } else {
      const tClickPage = await pageNow();
      const clickRes = await clickGameCard(game1);
      await log(`clicked game card '${game1}' -> ${clickRes.clicked ? "ok" : "not found"} (matched '${clickRes.name}')`);
      const tClickWall = Date.now();
      const framesAtClick = await evalJs(cdp, "window.__webSmoke.frameSeq");
      const bootEventsBefore = await evalJs(cdp, "window.__webSmoke.bootEvents.length");
      const progressShot = { taken: false };
      let playing = null;
      let lastUi = null;
      const deadline = Date.now() + opts.timeoutGame;
      while (Date.now() < deadline) {
        lastUi = await uiState();
        const events = await workerEventsSince(tClickPage);
        const life1 = events.some((e) => e.type === "event" && Number(e.kind) === 7 && Number(e.value) === 1);
        const statusPlaying = /playing/i.test(lastUi.status);
        if (!progressShot.taken) {
          const prog = (lastUi.barsText || []).concat([lastUi.loaderDetail, lastUi.loaderPhase, lastUi.transferDetail]).filter(Boolean);
          if (prog.some((s) => /%|ETA|\/s/i.test(s))) {
            progressShot.taken = true;
            await shot("06-play-progress.png");
            progressShot.at_ms = Date.now() - tClickWall;
            progressShot.texts = prog.slice(0, 6);
          }
        }
        if (life1 || statusPlaying) {
          playing = { signal: life1 ? "GAME_LIFE(1)" : "status Playing", status: lastUi.status, inGame: /in-game/.test(lastUi.deviceClass), leaveHidden: lastUi.leaveHidden, loaderHidden: lastUi.loaderHidden };
          break;
        }
        await sleep(200);
      }
      /* progress/ETA + staging probe are collected whether or not the launch succeeds */
      const progEvents = await progressSince(tClickPage);
      const classified = progEvents.map((e) => classifyProgressText(e.text)).filter(Boolean);
      metrics.progress = {
        observed: classified.length > 0,
        pct: classified.some((c) => c.pct),
        speed: classified.some((c) => c.speed),
        eta: classified.some((c) => c.eta),
        samples: classified.slice(0, 8).map((c) => c.text),
        raw_texts: progEvents.slice(0, 12).map((e) => e.text),
        count: classified.length,
        screenshot: progressShot.taken ? "06-play-progress.png" : null,
        screenshot_texts: progressShot.texts || null,
      };
      const bootEventsAfterClick = await evalJs(cdp, `window.__webSmoke.bootEvents.slice(${bootEventsBefore})`);
      metrics.play.boot_events_after_click = (bootEventsAfterClick || []).map((b) => ({
        mode: b.mode, disk_kind: b.diskKind, files_count: b.filesCount,
        staged: (b.staged || []).map((s) => s.volume),
      }));
      if (!playing) {
        await shot("07-game-running-failed.png");
        await canvasPng("canvas-game1-failed.png");
        const stagedAfter = (bootEventsAfterClick || []).flatMap((b) => (b.staged || []).map((s) => String(s.volume || "")));
        await recordStep("play_launch", "fail",
          `game '${game1}' did not reach GAME_LIFE(1)/Playing within ${opts.timeoutGame} ms (status '${lastUi?.status}', in-game=${lastUi ? /in-game/.test(lastUi.deviceClass) : "?"}, frames ${lastUi?.frames}); boot events after click ${(bootEventsAfterClick || []).length}${stagedAfter.length ? " (staged: " + stagedAfter.filter((v) => /play-launcher|Reprise\/Games/.test(v)).slice(0, 4).join(", ") + ")" : ""}; progress ${metrics.progress.observed ? "observed" : "not observed"}`);
      } else {
        const launchMs = Date.now() - tClickWall;
        metrics.timings_ms.game1_launch = launchMs;
        const firstFrameAfter = await evalJs(cdp, `(() => { const t = window.__webSmoke; const f = t.frames.find((x) => x > ${Number(tClickPage)}); return f || null; })()`);
        metrics.timings_ms.game1_first_frame_after_click = firstFrameAfter ? Math.max(0, firstFrameAfter - tClickPage) : null;
        await sleep(600);
        await shot("07-game-running.png");
        await canvasPng("canvas-game1.png");
        const canvasHash = await hashNow("");
        /* staging evidence from boot event(s) after the click */
        const bootEvents = await evalJs(cdp, `window.__webSmoke.bootEvents.slice(${bootEventsBefore})`);
        const lastBoot = bootEvents.length ? bootEvents[bootEvents.length - 1] : null;
        const staged = lastBoot ? lastBoot.staged || [] : [];
        const volumes = staged.map((s) => String(s.volume || ""));
        const stage = {
          boot_events: bootEvents.length,
          mode: lastBoot ? lastBoot.mode : null,
          disk_kind: lastBoot ? lastBoot.diskKind : null,
          files_count: lastBoot ? lastBoot.filesCount : 0,
          staged_volumes: volumes.slice(0, 30),
          request: volumes.find((v) => /play-launcher\/(request|active)$/.test(v)) || null,
          launcher: volumes.find((v) => /play-launcher\.rvx$/.test(v)) || null,
          extensions: volumes.filter((v) => /\/Extensions\/.+\.rvx$/.test(v)),
          game_entries: volumes.filter((v) => /^Reprise\/Games\//.test(v)).length,
        };
        stage.ok = !!stage.request && (!!stage.launcher || stage.extensions.some((v) => /play-launcher/.test(v))) && (stage.game_entries > 0 || stage.files_count > 0);
        metrics.play.stage = stage;
        await recordStep("play_stage", stage.ok ? "pass" : "fail",
          `boot ${stage.mode}: ${stage.staged_volumes.length} staged entries (signal ${stage.request || "none"}, launcher ${stage.launcher || "none"}, game files ${stage.game_entries} staged / ${stage.files_count} drive files)`);
        await recordStep("play_launch", "pass", `game '${game1}' auto-launched in ${launchMs} ms via ${playing.signal}; status '${playing.status}'`);
        /* gameplay fps window */
        await sleep(800);
        {
          const a = await pageNow();
          await sleep(opts.seconds * 1000);
          const b = await pageNow();
          const ts = await framesIn(a, b);
          metrics.fps.gameplay = statsFromTimestamps(ts);
          metrics.fps.gameplay_canvas = canvasHash;
          await log(`gameplay fps: ${metrics.fps.gameplay.fps.toFixed(2)} (${metrics.fps.gameplay.frames} frames), canvas ${JSON.stringify(canvasHash)}`);
        }
        /* Back To Games / Change game */
        const leaveUi = await uiState();
        const leaveLabel = leaveUi.leaveText || "";
        const leaveRect = await rectOf(`document.getElementById("leaveGame")`);
        let backOk = false;
        if (leaveRect) {
          await clickAt(leaveRect.x, leaveRect.y);
          const back = await waitFor(`(() => {
            const dev = document.getElementById("device");
            const leave = document.getElementById("leaveGame");
            const cards = document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game");
            const leaveHidden = !leave || !!leave.hidden || leave.offsetParent === null;
            return (cards.length > 0 && leaveHidden && !(dev && /in-game/.test(dev.className))) ? cards.length : 0;
          })()`, opts.timeoutStep, "back to games", 250);
          backOk = back.ok;
        } else {
          const clicked = await evalJs(cdp, `(() => { const el = document.getElementById("leaveGame"); if (!el) return false; el.click(); return true; })()`);
          if (clicked) {
            const back = await waitFor(`(() => {
              const dev = document.getElementById("device");
              const leave = document.getElementById("leaveGame");
              const cards = document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game");
              const leaveHidden = !leave || !!leave.hidden || leave.offsetParent === null;
              return (cards.length > 0 && leaveHidden && !(dev && /in-game/.test(dev.className))) ? cards.length : 0;
            })()`, opts.timeoutStep, "back to games", 250);
            backOk = back.ok;
          }
        }
        await sleep(400);
        await shot("08-back-to-games.png");
        const backUi = await uiState();
        metrics.play.back_to_games = { ok: backOk, label: leaveLabel, shelf_cards: backUi.shelfCards, status: backUi.status, in_game: /in-game/.test(backUi.deviceClass), leave_hidden: backUi.leaveHidden };
        await recordStep("back_to_games", backOk ? "pass" : "fail",
          backOk ? `'${leaveLabel || "leave"}' returned to shelf (${backUi.shelfCards} cards, status '${backUi.status}')` : `'${leaveLabel || "leave"}' did not return to shelf (status '${backUi.status}', in-game=${/in-game/.test(backUi.deviceClass)})`);

        /* second game launch from shelf */
        if (backOk && game2) {
          await sleep(500);
          const t2 = await pageNow();
          const t2Wall = Date.now();
          const click2 = await clickGameCard(game2);
          await log(`clicked second game card '${game2}' -> ${click2.clicked ? "ok" : "not found"}`);
          let second = null;
          const deadline2 = Date.now() + opts.timeoutGame;
          let ui2 = null;
          while (Date.now() < deadline2) {
            ui2 = await uiState();
            const events = await workerEventsSince(t2);
            const life1 = events.some((e) => e.type === "event" && Number(e.kind) === 7 && Number(e.value) === 1);
            if (life1 || /playing/i.test(ui2.status)) { second = { signal: life1 ? "GAME_LIFE(1)" : "status Playing", status: ui2.status }; break; }
            await sleep(200);
          }
          if (second) {
            const ms2 = Date.now() - t2Wall;
            await sleep(600);
            await shot("09-second-game.png");
            await canvasPng("canvas-game2.png");
            metrics.play.second_launch = { ok: true, game: game2, signal: second.signal, status: second.status, launch_ms: ms2 };
            metrics.timings_ms.game2_launch_from_back = ms2;
            await recordStep("second_launch", "pass", `second game '${game2}' launched from shelf via ${second.signal}; status '${second.status}'`);
            /* guest exit via Menu */
            const tExit = await pageNow();
            let exited = false;
            for (let attempt = 1; attempt <= 2 && !exited; attempt++) {
              await pressMenu();
              const wait = await waitFor(`(() => {
                const t = window.__webSmoke;
                const ev = (t.workerEvents || []).filter((e) => e.t >= ${Number(tExit)} && e.type === "event" && Number(e.kind) === 7 && Number(e.value) === 0);
                const dev = document.getElementById("device");
                const leave = document.getElementById("leaveGame");
                const cards = document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game");
                const leaveHidden = !leave || !!leave.hidden || leave.offsetParent === null;
                const backToShelf = cards.length > 0 && leaveHidden && !(dev && /in-game/.test(dev.className));
                return (ev.length > 0 || backToShelf) ? (ev.length > 0 ? "GAME_LIFE(0)" : "shelf") : 0;
              })()`, 8000, "guest exit", 250);
              if (wait.ok) { exited = true; metrics.play.guest_exit = { ok: true, via: wait.value, attempt }; }
              await sleep(500);
            }
            await shot("10-guest-exit.png");
            if (exited) {
              await recordStep("guest_exit", "pass", `exiting from inside the guest returned to shelf (${metrics.play.guest_exit.via})`);
            } else {
              metrics.play.guest_exit = { ok: false };
              await recordStep("guest_exit", "skip", "guest Menu press did not end the game within 2 attempts; Back To Games path passed");
            }
          } else {
            await shot("09-second-game-failed.png");
            metrics.play.second_launch = { ok: false, game: game2 };
            await recordStep("second_launch", "fail", `second game '${game2}' did not launch from the shelf (status '${ui2?.status}')`);
          }
        } else if (backOk) {
          await recordStep("second_launch", "fail", "no second game card available on the shelf");
        }
      }
    }

    /* ---- non-Games menu divert (helper extension) ---- */
    {
      /* Also treat any novel play/menu/guard .rvx staged by the app as a helper candidate. */
      try {
        const stagedExts = await evalJs(cdp, `(() => {
          const t = window.__webSmoke || {};
          const out = new Set();
          for (const b of t.bootEvents || []) for (const s of b.staged || []) {
            const m = String((s && s.volume) || "").match(/\\/Extensions\\/([^/]+)\\.rvx$/);
            if (m && /play|menu|guard|divert|helper/i.test(m[1]) && m[1] !== "play-launcher" && m[1] !== "play-usb-debug") out.add(m[1]);
          }
          return Array.from(out);
        })()`);
        for (const id of stagedExts || []) {
          if (!helperProbe.candidates.some((c) => c.id === id)) helperProbe.candidates.push({ id, hits: ["staged by app"] });
        }
      } catch { /* ignore */ }
      const candidates = helperProbe.candidates || [];
      if (!candidates.length) {
        metrics.play.menu_divert = { helper_present: false, candidates: [] };
        await recordStep("menu_divert", "skip", "helper extension for non-Games menu divert not present in the served build");
      } else {
        /* bring the Play guest up (no game running) and compare the menu before/after Menu */
        await sleep(1200);
        let ui = await uiState();
        if (!ui.xpPlay) { await clickSelector('.xp-switch button[data-xp="play"]', "play tab"); await sleep(400); ui = await uiState(); }
        if (!ui.leaveHidden || /in-game/.test(ui.deviceClass)) {
          const leaveRect = await rectOf(`document.getElementById("leaveGame")`);
          if (leaveRect) await clickAt(leaveRect.x, leaveRect.y);
          else await evalJs(cdp, `(() => { const el = document.getElementById("leaveGame"); if (el) el.click(); })()`);
          await waitFor(`(() => {
            const dev = document.getElementById("device");
            const leave = document.getElementById("leaveGame");
            const cards = document.querySelectorAll("#shelf .game, .shelf .game, #shelf button.game");
            const leaveHidden = !leave || !!leave.hidden || leave.offsetParent === null;
            return (cards.length > 0 && leaveHidden && !(dev && /in-game/.test(dev.className))) ? 1 : 0;
          })()`, opts.timeoutStep, "leave game before divert test", 250);
          await sleep(1500);
        }
        let tDivertStart = await pageNow();
        let booted = await waitFor(`(() => { const t = window.__webSmoke; return t && t.frames.some((x) => x > ${Number(tDivertStart)}) ? 1 : 0; })()`, 20000, "play guest boot", 300);
        if (!booted.ok) {
          await clickSelector("#bootBtn", "boot");
          tDivertStart = await pageNow();
          booted = await waitFor(`(() => { const t = window.__webSmoke; return t && t.frames.some((x) => x > ${Number(tDivertStart)}) ? 1 : 0; })()`, 30000, "play guest boot retry", 300);
        }
        if (!booted.ok) {
          await shot("11-play-menu-unavailable.png");
          metrics.play.menu_divert = { helper_present: true, candidates: candidates.map((c) => c.id), ok: null, reason: "guest did not boot in Play mode without a game" };
          await recordStep("menu_divert", "skip", "helper present but the Play guest did not come up to test the menu divert");
        } else {
          await sleep(2500);
          await snap("play_menu_before");
          await shot("11-play-games-menu.png");
          await canvasPng("canvas-play-games-menu.png");
          await pressMenu();
          await sleep(2800);
          await snap("play_menu_after");
          const diff = await diffSnap("play_menu_before", "");
          const afterHash = await hashNow("");
          await shot("12-after-menu.png");
          await canvasPng("canvas-after-menu.png");
          const diverted = typeof diff === "number" && diff <= 0.06;
          metrics.play.menu_divert = { helper_present: true, candidates: candidates.map((c) => c.id), ok: diverted, canvas_diff: diff, after_hash: afterHash };
          await recordStep("menu_divert", diverted ? "pass" : "fail",
            diverted ? `Menu press returned to the Games menu (canvas diff ${diff.toFixed(4)}); helper ${candidates.map((c) => c.id).join(",")}`
                     : `Menu press left the Games menu and did not return (canvas diff ${diff === null ? "n/a" : diff.toFixed(4)}); helper ${candidates.map((c) => c.id).join(",")}`);
        }
      }
    }

    /* ---- collect page errors/logs ---- */
    const finalErrors = await evalJs(cdp, "window.__webSmoke ? window.__webSmoke.errors : []");
    const pageLogs = await evalJs(cdp, "window.__webSmoke ? window.__webSmoke.logs : []");
    const exits = await evalJs(cdp, "(() => { const t = window.__webSmoke; return t ? t.workerEvents.filter((e) => e.type === 'exited') : []; })()");
    metrics.guest_exits = Array.isArray(exits) ? exits : [];
    if (metrics.guest_exits.length) await log(`guest exited ${metrics.guest_exits.length} time(s): codes ${metrics.guest_exits.map((e) => e.code).join(", ")}`);
    const phaseBPanic = detectPanic(pageLogs);
    const panic = {
      detected: phaseAPanic.detected || phaseBPanic.detected,
      dfar: phaseAPanic.dfar || phaseBPanic.dfar,
      pc: phaseAPanic.pc || phaseBPanic.pc,
      lines: [...phaseAPanic.lines, ...phaseBPanic.lines].slice(0, 8),
      phase_a: phaseAPanic.detected,
      phase_b: phaseBPanic.detected,
    };
    metrics.guest_panic = panic;
    if (panic.detected) await log(`guest panic detected: DFAR ${panic.dfar || "?"} pc ${panic.pc || "?"} (phase A ${phaseAPanic.detected}, phase B ${phaseBPanic.detected})`);
    metrics.page_errors = Array.isArray(finalErrors) ? finalErrors : [];
    const logText = (list, tag) => (list || []).map((l) => `[${tag} ${(l.t / 1000).toFixed(2)}s]${l.error ? " ERR" : ""} ${l.text}`).join("\n");
    await writeFile(join(evDir, "runner-log.txt"),
      "## Phase A (vPod boot / wheel)\n" + logText(phaseALogs, "A") + "\n## Phase B (vPod Play)\n" + logText(pageLogs, "B") + "\n", "utf8");
    if (metrics.console_errors.length) await log(`console errors: ${metrics.console_errors.slice(0, 6).join(" | ")}`);
    if (metrics.page_errors.length) await log(`page errors: ${JSON.stringify(metrics.page_errors.slice(0, 6))}`);
  } catch (err) {
    await log("driver error: " + (err && err.stack || err));
    await recordStep("driver", "fail", String(err && err.message || err));
    metrics.error = String(err && err.stack || err);
  } finally {
    try { if (cdp) cdp.close(); } catch { /* ignore */ }
    try { if (chrome && chrome.child) chrome.child.kill("SIGTERM"); } catch { /* ignore */ }
    await sleep(300);
    if (!opts.keep) { try { await rm(profileDir, { recursive: true, force: true }); } catch { /* ignore */ } }
  }

  /* ---- 5. evaluate rows + contract ---- */
  const stepOf = (name) => steps.find((s) => s.name === name);
  const fpsWheel = metrics.fps.wheel_scroll || { fps: 0, frames: 0 };
  const fpsCompare = compareToBaseline(fpsWheel.fps, macWheelBaseline, tolerance);
  const fpsGameCompare = compareToBaseline((metrics.fps.gameplay || { fps: 0 }).fps, macVideoBaseline, tolerance);
  const bootStep = stepOf("vpod_boot");
  const wheelStep = stepOf("wheel");
  const stageStep = stepOf("play_stage");
  const launchStep = stepOf("play_launch");
  const backStep = stepOf("back_to_games");
  const secondStep = stepOf("second_launch");
  const exitStep = stepOf("guest_exit");
  const divertStep = stepOf("menu_divert");
  const progressObserved = !!(metrics.progress && metrics.progress.observed);

  const panicDetected = !!(metrics.guest_panic && metrics.guest_panic.detected);
  const panicNote = panicDetected
    ? `; guest panic in runner log: DFAR ${metrics.guest_panic.dfar || "?"} pc ${metrics.guest_panic.pc || "?"} (first frames are the OS PANIC screen)`
    : "";
  const bootRow = {
    status: bootStep && bootStep.status === "pass" && !panicDetected ? "pass" : "fail",
    detail: (bootStep ? bootStep.detail : "vPod boot not measured") + panicNote,
  };
  const wheelRow = {
    status: wheelStep && wheelStep.status === "pass" ? "pass" : "fail",
    detail: wheelStep ? `${wheelStep.detail}; scroll fps ${fpsWheel.fps.toFixed(2)}` : "wheel input not measured",
  };
  const fpsRow = {
    status: fpsCompare.pass ? "pass" : "fail",
    detail: `wheel_scroll ${fpsWheel.fps.toFixed(2)} fps (macOS baseline ${macWheelBaseline} fps, min ${fpsCompare.min_fps.toFixed(2)}) ${fpsCompare.pass ? "pass" : "FAIL"}; menu_idle ${(metrics.fps.menu_idle?.fps ?? 0).toFixed(2)}; boot_burst ${(metrics.fps.boot_burst?.fps ?? 0).toFixed(2)} fps (${metrics.fps.boot_burst?.frames ?? 0} frames); gameplay ${(metrics.fps.gameplay?.fps ?? 0).toFixed(2)} fps (macOS video ${macVideoBaseline}, min ${fpsGameCompare.min_fps.toFixed(2)} ${fpsGameCompare.pass ? "pass" : "below"})`,
  };
  const flowPass = !!(stageStep && stageStep.status === "pass" && launchStep && launchStep.status === "pass" && backStep && backStep.status === "pass" && secondStep && secondStep.status === "pass");
  const divertFail = divertStep && divertStep.status === "fail";
  const gamesRow = {
    status: flowPass && !divertFail ? "pass" : "fail",
    detail: `stage ${stageStep?.status || "missing"} (${stageStep?.detail || "n/a"}); launch ${launchStep?.status || "missing"}; Back To Games ${backStep?.status || "missing"}; second launch ${secondStep?.status || "missing"}; guest exit ${exitStep?.status || "missing"}; menu divert ${divertStep?.status || "missing"}; progress/ETA ${progressObserved ? `observed (pct=${!!metrics.progress.pct}, speed=${!!metrics.progress.speed}, eta=${!!metrics.progress.eta})` : "not observed"}`,
  };
  const g1Lower = String(metrics.play?.games?.game1 || "").toLowerCase();
  const homebrewTitles = ["2048", "bounce", "dice", "doom", "gravity-defied", "invadrox", "spacerocks"];
  const isHomebrew = homebrewTitles.some((t) => g1Lower.includes(t)) || /homebrew/i.test(String(metrics.play?.stage?.source || ""));
  const homebrewRow = isHomebrew
    ? { status: launchStep && launchStep.status === "pass" ? "pass" : "fail", detail: `RepriseOS homebrew '${metrics.play?.games?.game1 || "?"}': ${launchStep ? launchStep.detail : "not launched"}` }
    : { status: "skip", detail: `no RepriseOS homebrew title launched in this run (game '${metrics.play?.games?.game1 || "?"}')` };

  const rows = { boot: bootRow, wheel: wheelRow, fps: fpsRow, games: gamesRow, homebrew: homebrewRow };
  for (const r of Object.values(rows)) r.evidence = relPath(root, join(evDir, "summary.json"));

  const anyFail = Object.values(rows).some((r) => r.status === "fail");
  const status = anyFail ? "fail" : "pass";
  const summary = {
    check, host, status, at: nowIso(),
    url: baseUrl,
    provenance: metrics.provenance,
    rows,
    steps,
    metrics,
  };
  await writeJson(join(evDir, "metrics.json"), metrics);
  await writeJson(join(evDir, "summary.json"), summary);
  const detail = [
    `boot ${metrics.timings_ms.vpod_first_frame_page ? Math.round(metrics.timings_ms.vpod_first_frame_page) + "ms" : "FAIL"}`,
    `wheel ${metrics.wheel.atxx_bytes || 0} @xx/${metrics.wheel.lift_bytes || 0} lift`,
    `fps scroll ${fpsWheel.fps.toFixed(2)} vs macOS ${macWheelBaseline} (min ${fpsCompare.min_fps.toFixed(2)}) ${fpsCompare.pass ? "pass" : "FAIL"}`,
    `boot burst ${(metrics.fps.boot_burst?.fps ?? 0).toFixed(2)} fps/${metrics.fps.boot_burst?.frames ?? 0} frames`,
    `gameplay ${(metrics.fps.gameplay?.fps ?? 0).toFixed(2)} fps`,
    `Play flow ${flowPass ? "PASS" : "FAIL"} (launch ${metrics.timings_ms.game1_launch ? Math.round(metrics.timings_ms.game1_launch) + "ms" : "n/a"})`,
    `progress/ETA ${progressObserved ? `observed (pct=${!!metrics.progress.pct}, speed=${!!metrics.progress.speed}, eta=${!!metrics.progress.eta})` : "not observed"}`,
    `divert ${divertStep?.status || "missing"}`,
    ...(metrics.guest_exits && metrics.guest_exits.length ? [`guest exits ${metrics.guest_exits.length} (codes ${metrics.guest_exits.map((e) => e.code).join(",")})`] : []),
    ...(panicDetected ? [`guest panic DFAR ${metrics.guest_panic.dfar || "?"} pc ${metrics.guest_panic.pc || "?"}`] : []),
    `provenance ${metrics.provenance === "unverified" ? "UNVERIFIED" : "verified"}`,
  ].join("; ");
  await log(`RESULT ${status}: ${detail}`);
  await writeFile(logPath, logLines.join("\n") + "\n", "utf8");
  return emit(status, detail, join(evDir, "summary.json"), rows);
}

const isMain = process.argv[1] && pathToFileURL(resolve(process.argv[1])).href === import.meta.url;
if (isMain) {
  main(process.argv.slice(2)).then((code) => process.exit(code)).catch((err) => {
    console.error("web-smoke fatal: " + (err && err.stack || err));
    process.exit(2);
  });
}

export { main };
