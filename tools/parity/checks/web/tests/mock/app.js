/* Mock vPod web page controller for web-smoke driver tests.
 * Implements the same UI surface and Play launch/stop/return contract as the
 * real shell, with a tiny worker and canvas renderer. */
'use strict';
const $ = (id) => document.getElementById(id);
const state = {
  xp: "play", worker: null, booted: false, playing: false, game: null,
  selection: 0, menu: "games", timer: null, helper: false, catalog: null,
};
const KEY = { menu: [0x4d, 0x6d], select: [0x0a], lift: [0x26] };

function logLine(text) {
  const row = document.createElement("div");
  row.textContent = text;
  $("log").appendChild(row);
}
function status(text) { $("statusText").textContent = text; }

function draw() {
  const c = $("screen");
  const ctx = c.getContext("2d", { alpha: false });
  const img = ctx.createImageData(320, 240);
  const base = state.playing ? 40 : state.menu === "extras" ? 90 : 20;
  for (let i = 0; i < img.data.length; i += 4) {
    const x = (i / 4) % 320;
    const y = Math.floor((i / 4) / 320);
    const sel = (y > 60 + state.selection * 30 && y < 90 + state.selection * 30 && x > 20 && x < 300) ? 1 : 0;
    img.data[i] = sel ? 20 : base;
    img.data[i + 1] = sel ? 120 : base + 10;
    img.data[i + 2] = sel ? 240 : base + 20;
    img.data[i + 3] = 255;
  }
  ctx.putImageData(img, 0, 0);
}
function startFrames() {
  if (state.timer) clearInterval(state.timer);
  state.timer = setInterval(draw, 50);
  draw();
}
function stopFrames() {
  if (state.timer) { clearInterval(state.timer); state.timer = null; }
}
function sendInput(bytes) {
  if (state.worker) state.worker.postMessage({ type: "input", bytes: Array.from(bytes) });
  if (bytes[0] === 0x40) { state.selection = (state.selection + 1) % 3; draw(); }
  else if (bytes.includes(0x0a)) { state.selection = (state.selection + 1) % 3; draw(); }
  else if (bytes[0] === 0x4d) onMenuButton();
}
function onMenuButton() {
  if (state.xp === "play" && state.booted && state.playing) {
    /* the worker answers a Menu byte with GAME_LIFE(0) (exit from inside the game) */
    return;
  }
  if (state.xp === "play" && state.booted && !state.playing) {
    state.menu = "extras";
    draw();
    if (state.helper) {
      setTimeout(() => { state.menu = "games"; state.selection = 0; draw(); }, 500);
    }
  }
}

class WheelGesture {
  constructor(el) {
    this.el = el; this.finger = null; this.lastAngle = 0; this.accum = 0; this.down = false; this.moved = false; this.start = null;
    el.addEventListener("pointerdown", (e) => { e.preventDefault(); this.begin(e); });
    el.addEventListener("pointermove", (e) => this.move(e));
    el.addEventListener("pointerup", (e) => this.end(e));
    el.addEventListener("pointercancel", (e) => this.end(e));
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
  button(p) {
    const g = this.geometry();
    const d = Math.hypot(p.clientX - g.cx, p.clientY - g.cy);
    if (d <= g.radius * 0.45) return "select";
    const a = (this.angle(p) + 45) % 360;
    return ["menu", "next", "play", "prev"][Math.floor(a / 90) % 4];
  }
  begin(e) {
    this.finger = e.pointerId;
    this.start = { x: e.clientX, y: e.clientY };
    this.moved = false;
    this.lastAngle = this.angle(e);
    this.accum = 0;
    if (this.button(e) !== "select") {
      this.down = true;
      sendInput([0x40, 0x30, 0x30]);
    }
  }
  move(e) {
    if (e.pointerId !== this.finger) return;
    if (Math.hypot(e.clientX - this.start.x, e.clientY - this.start.y) > 10) this.moved = true;
    const a = this.angle(e);
    let d = a - this.lastAngle;
    if (d > 180) d -= 360; else if (d < -180) d += 360;
    this.accum += d;
    this.lastAngle = a;
    while (Math.abs(this.accum) >= 3.75) {
      const dir = this.accum > 0 ? 1 : -1;
      this.accum -= dir * 3.75;
      sendInput([0x40, dir > 0 ? 0x31 : 0x32, 0x30]);
    }
  }
  end(e) {
    if (e.pointerId !== this.finger) return;
    this.finger = null;
    if (this.down) { this.down = false; sendInput(KEY.lift); }
    if (!this.moved) {
      const b = this.button(e);
      if (b === "select") sendInput(KEY.select);
      else if (b === "menu") sendInput(KEY.menu);
    }
  }
}
new WheelGesture($("wheel"));

async function loadCatalog() {
  if (state.catalog) return state.catalog;
  const res = await fetch("games/catalog.json");
  state.catalog = await res.json();
  return state.catalog;
}
async function renderShelf() {
  const shelf = $("shelf");
  shelf.textContent = "";
  const cat = await loadCatalog();
  for (const g of cat.games) {
    const card = document.createElement("button");
    card.className = "game";
    card.type = "button";
    card.title = "Play " + g.name;
    const strong = document.createElement("strong");
    strong.textContent = g.name;
    card.append(strong);
    card.addEventListener("click", () => launch(g));
    shelf.append(card);
  }
}
function showProgressRow(text) {
  const bars = $("bars");
  bars.textContent = "";
  const row = document.createElement("div");
  row.className = "bar-row";
  const span = document.createElement("span");
  span.className = "bar-text";
  span.textContent = text;
  row.append(span);
  bars.append(row);
}
function launch(g) {
  state.game = g;
  state.playing = false;
  state.menu = "games";
  $("gameLoader").hidden = false;
  $("loaderPhase").textContent = "Downloading " + g.name + "…";
  $("loaderDetail").textContent = "";
  showProgressRow("42% · 1.2 MB / 2.9 MB · 512 KB/s · ETA 3 s");
  status("Staging " + g.name + "…");
  logLine("play: downloading " + g.name);
  setTimeout(() => {
    $("loaderDetail").textContent = "42% · 1.2 MB / 2.9 MB · 512 KB/s · ETA 3 s";
  }, 150);
  setTimeout(() => {
    $("gameLoader").hidden = true;
    $("bars").textContent = "";
    status("Starting " + g.name + "…");
    $("leaveGame").hidden = false;
    startFrames();
    if (state.worker) state.worker.terminate();
    const worker = new Worker("worker.js");
    state.worker = worker;
    worker.onmessage = (ev) => {
      const m = ev.data || {};
      if (m.type === "up") { state.booted = true; }
      if (m.type === "event" && m.kind === 7 && m.value === 1) {
        state.playing = true;
        state.booted = true;
        status("Playing " + g.name);
        $("gameTitle").textContent = g.name;
        $("leaveGame").hidden = false;
        $("device").classList.add("in-game");
        logLine("play: " + g.name + " started in the guest");
      }
    };
    worker.postMessage({
      type: "boot", mode: "play", firmware: new Uint8Array(16),
      disk: {
        kind: "tree", label: "vPod Play",
        files: [{ path: "Reprise/Games/" + g.id + "/Manifest.plist" }],
        staged: [
          { volume: "Reprise/Extensions/play-launcher.rvx", host: "extensions/play-launcher.rvx", bytes: new Uint8Array(8) },
          { volume: "Reprise/Data/Extensions/play-launcher/request", host: "signals/request", bytes: new Uint8Array(4) },
          { volume: "Reprise/Games/" + g.id + "/Manifest.plist", host: "games/Manifest.plist", bytes: new Uint8Array(4) },
        ],
      },
    });
  }, 450);
}
function backToShelf() {
  stopFrames();
  if (state.worker) { state.worker.terminate(); state.worker = null; }
  state.game = null;
  state.playing = false;
  state.booted = false;
  status("game shelf");
  $("device").classList.remove("in-game");
  $("leaveGame").hidden = true;
  $("gameTitle").textContent = "";
  renderShelf();
  setTimeout(autoBootPlayMenu, 300);
}
function autoBootPlayMenu() {
  if (state.xp !== "play" || state.playing || state.game) return;
  stopFrames();
  if (state.worker) state.worker.terminate();
  const worker = new Worker("worker.js");
  state.worker = worker;
  state.menu = "games";
  state.selection = 0;
  worker.onmessage = (ev) => {
    const m = ev.data || {};
    if (m.type === "up") { state.booted = true; status("guest running"); startFrames(); }
  };
  worker.postMessage({
    type: "boot", mode: "play", firmware: new Uint8Array(16),
    disk: {
      kind: "tree", label: "vPod Play", files: [],
      staged: [{ volume: "Reprise/Extensions/play-launcher.rvx", host: "extensions/play-launcher.rvx", bytes: new Uint8Array(8) }],
    },
  });
}
function showXp(xp) {
  state.xp = xp;
  document.body.classList.toggle("play", xp === "play");
  for (const el of document.querySelectorAll(".xp-switch button")) {
    el.setAttribute("aria-pressed", String(el.dataset.xp === xp));
  }
  stopFrames();
  if (state.worker) { state.worker.terminate(); state.worker = null; }
  state.booted = false;
  state.playing = false;
  state.game = null;
  $("device").classList.remove("in-game");
  $("leaveGame").hidden = true;
  if (xp === "play") {
    renderShelf();
    autoBootPlayMenu();
  } else {
    state.menu = "games";
    status("compiling the runner…");
    const worker = new Worker("worker.js");
    state.worker = worker;
    worker.onmessage = (ev) => {
      const m = ev.data || {};
      if (m.type === "up") { state.booted = true; status("guest running"); startFrames(); }
    };
    worker.postMessage({
      type: "boot", mode: "vpod", firmware: new Uint8Array(16),
      disk: { kind: "tree", label: "demo store", files: [], staged: [] },
    });
  }
}
$("leaveGame").addEventListener("click", backToShelf);
for (const el of document.querySelectorAll(".xp-switch button")) {
  el.addEventListener("click", () => showXp(el.dataset.xp));
}
fetch("assets/manifest.json").then((r) => r.json()).then((m) => {
  state.helper = (m.extensions || []).includes("play-menu-guard");
}).catch(() => {}).finally(() => {
  renderShelf();
  if (state.xp === "play") autoBootPlayMenu();
});
