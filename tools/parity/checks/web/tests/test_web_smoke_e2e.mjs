// End-to-end test of tools/parity/checks/web-smoke.sh against a mock web app
// in real headless Chrome. Validates provenance verification, CDP automation,
// boot/wheel/fps measurement, the full vPod Play flow, progress/ETA capture,
// the menu-divert helper step, screenshots and the contract JSON.
// Run: node --test tools/parity/checks/web/tests/test_web_smoke_e2e.mjs
import test from "node:test";
import assert from "node:assert/strict";
import { createServer } from "node:http";
import { createHash } from "node:crypto";
import { execFile } from "node:child_process";
import { mkdtemp, readFile, readdir, rm } from "node:fs/promises";
import { existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const repoRoot = resolve(here, "../../../../..");
const shellScript = resolve(here, "../../web-smoke.sh");
const mockDir = join(here, "mock");
const sha = (s) => createHash("sha256").update(s).digest("hex");

function findChrome() {
  const c = [
    process.env.VPOD_WEB_CHROME,
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    "/Applications/Chromium.app/Contents/MacOS/Chromium",
    "/usr/bin/google-chrome",
    "/usr/bin/chromium",
  ].filter(Boolean);
  return c.find((p) => existsSync(p)) || null;
}

function startMock(helper) {
  const staticFiles = {};
  const catalog = {
    games: [
      { id: "2048", name: "2048", source: "RepriseOS homebrew", url: "games/2048.zip" },
      { id: "dice", name: "dice", source: "RepriseOS homebrew", url: "games/dice.zip" },
    ],
    packages: [], metadata: {},
  };
  const manifest = {
    store: false,
    extensions: helper ? ["play-launcher", "play-menu-guard"] : ["play-launcher"],
    playLauncher: "assets/extensions/play-launcher.rvx",
  };
  const server = createServer(async (req, res) => {
    let path = new URL(req.url, "http://x").pathname.replace(/^\//, "");
    if (!path) path = "index.html";
    try {
      let body;
      if (path === "games/catalog.json") body = JSON.stringify(catalog);
      else if (path === "assets/manifest.json") body = JSON.stringify(manifest);
      else if (path === "assets/extensions/play-launcher.rvx") body = await readFile(join(mockDir, "assets/extensions/play-launcher.rvx"));
      else if (path === "assets/extensions/play-menu-guard.rvx" && helper) body = await readFile(join(mockDir, "assets/extensions/play-menu-guard.rvx"));
      else if (staticFiles[path]) body = staticFiles[path];
      else body = await readFile(join(mockDir, path));
      res.writeHead(200, { "Content-Type": path.endsWith(".html") ? "text/html" : "application/octet-stream" }).end(body);
    } catch {
      res.writeHead(404).end("not found");
    }
  });
  return new Promise((res) => {
    server.listen(0, "127.0.0.1", async () => {
      const { port } = server.address();
      const url = `http://127.0.0.1:${port}/`;
      const files = {
        "index.html": await readFile(join(mockDir, "index.html")),
        "app.js": await readFile(join(mockDir, "app.js")),
        "worker.js": await readFile(join(mockDir, "worker.js")),
        "vpod-runner.wasm": await readFile(join(mockDir, "vpod-runner.wasm")),
        "assets/manifest.json": Buffer.from(JSON.stringify(manifest)),
        "assets/extensions/play-launcher.rvx": await readFile(join(mockDir, "assets/extensions/play-launcher.rvx")),
      };
      if (helper) files["assets/extensions/play-menu-guard.rvx"] = await readFile(join(mockDir, "assets/extensions/play-menu-guard.rvx"));
      const provenance = {
        url,
        built_at: "2027-01-01T21:00:00Z",
        git_head: "mock-e2e",
        files: Object.fromEntries(Object.entries(files).map(([k, v]) => [k, sha(v)])),
      };
      res({ url, provenance, close: () => new Promise((r) => server.close(r)) });
    });
  });
}

function runCheck(url, provenance, out) {
  return new Promise((res) => {
    execFile("sh", [shellScript, "--host", "web", "--out", out, "--url", url, "--provenance", JSON.stringify(provenance), "--seconds", "1"], {
      env: { ...process.env, VPOD_PARITY_ROOT: repoRoot },
      timeout: 120000,
      maxBuffer: 4 * 1024 * 1024,
    }, (err, stdout, stderr) => {
      res({ code: err ? (err.code ?? 1) : 0, stdout, stderr });
    });
  });
}

test("web-smoke end-to-end on the mock web app (helper extension present)", { timeout: 150000 }, async () => {
  if (!findChrome()) { console.log("skipping e2e: no Chrome found"); return; }
  const mock = await startMock(true);
  const out = await mkdtemp(join(tmpdir(), "web-smoke-e2e-"));
  try {
    const r = await runCheck(mock.url, mock.provenance, out);
    assert.equal(r.code, 0, "exit code\n" + r.stdout + "\n" + r.stderr);
    const data = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(data.check, "web-smoke");
    assert.equal(data.host, "web");
    assert.equal(data.status, "pass", data.detail);
    for (const row of ["boot", "wheel", "fps", "games", "homebrew"]) {
      assert.equal(data.rows[row].status, "pass", `${row}: ${data.rows[row].detail}`);
    }
    const evDir = join(out, "evidence", "web-smoke-web");
    const summary = JSON.parse(await readFile(join(evDir, "summary.json"), "utf8"));
    assert.equal(summary.status, "pass");
    assert.ok(summary.metrics.wheel.atxx_bytes >= 4, "atxx bytes: " + summary.metrics.wheel.atxx_bytes);
    assert.ok(summary.metrics.wheel.lift_bytes >= 1);
    assert.equal(summary.metrics.wheel.canvas_changed, true);
    assert.ok(summary.metrics.fps.wheel_scroll.fps > 10, "wheel scroll fps " + summary.metrics.fps.wheel_scroll.fps);
    assert.ok(summary.metrics.timings_ms.game1_launch > 0);
    assert.equal(summary.metrics.progress.observed, true);
    assert.equal(summary.metrics.progress.pct, true);
    assert.equal(summary.metrics.progress.eta, true);
    assert.equal(summary.metrics.play.stage.ok, true);
    assert.equal(summary.metrics.play.back_to_games.ok, true);
    assert.equal(summary.metrics.play.second_launch.ok, true);
    assert.equal(summary.metrics.play.menu_divert.ok, true);
    const shots = await readdir(join(evDir, "screenshots"));
    for (const name of ["01-shelf.png", "07-game-running.png", "08-back-to-games.png", "09-second-game.png", "10-guest-exit.png", "11-play-games-menu.png", "12-after-menu.png"]) {
      assert.ok(shots.includes(name), `missing screenshot ${name}; have ${shots.join(", ")}`);
    }
    assert.ok(existsSync(join(evDir, "provenance.json")));
    assert.ok(existsSync(join(evDir, "metrics.json")));
    assert.ok(existsSync(join(evDir, "runner-log.txt")));
  } finally {
    await mock.close();
    await rm(out, { recursive: true, force: true });
  }
});

test("web-smoke end-to-end without the helper extension skips the menu-divert step", { timeout: 150000 }, async () => {
  if (!findChrome()) { console.log("skipping e2e: no Chrome found"); return; }
  const mock = await startMock(false);
  const out = await mkdtemp(join(tmpdir(), "web-smoke-e2e-"));
  try {
    const r = await runCheck(mock.url, mock.provenance, out);
    assert.equal(r.code, 0, "exit code\n" + r.stdout + "\n" + r.stderr);
    const data = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(data.status, "pass", data.detail);
    const summary = JSON.parse(await readFile(join(out, "evidence", "web-smoke-web", "summary.json"), "utf8"));
    const divert = summary.steps.find((s) => s.name === "menu_divert");
    assert.ok(divert, "menu_divert step recorded");
    assert.equal(divert.status, "skip");
    assert.equal(summary.metrics.play.menu_divert.helper_present, false);
    assert.equal(summary.metrics.play.menu_divert.candidates.length, 0);
  } finally {
    await mock.close();
    await rm(out, { recursive: true, force: true });
  }
});
