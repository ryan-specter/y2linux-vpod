// Unit + contract tests for tools/parity/checks/web-smoke.sh and web_smoke.mjs.
// Run: node --test tools/parity/checks/web/tests/test_web_smoke.mjs
import test from "node:test";
import assert from "node:assert/strict";
import { createServer } from "node:http";
import { createHash } from "node:crypto";
import { execFile } from "node:child_process";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

import {
  parseProvenance,
  verifyProvenance,
  statsFromTimestamps,
  compareToBaseline,
  classifyProgressText,
  detectPanic,
  REQUIRED_PROVENANCE_FILES,
} from "../web_smoke.mjs";

const here = dirname(fileURLToPath(import.meta.url));
const repoRoot = resolve(here, "../../../../..");
const shellScript = resolve(here, "../../web-smoke.sh");
const sha = (s) => createHash("sha256").update(s).digest("hex");

function runShell(args, env = {}) {
  return new Promise((res) => {
    execFile("sh", [shellScript, ...args], {
      env: { ...process.env, VPOD_PARITY_ROOT: repoRoot, ...env },
      timeout: 30000,
    }, (err, stdout, stderr) => {
      res({ code: err ? (err.code ?? 1) : 0, stdout, stderr });
    });
  });
}

function startServer(files, opts = {}) {
  const hits = new Map();
  const server = createServer((req, res) => {
    const path = new URL(req.url, "http://x").pathname.replace(/^\//, "");
    const n = (hits.get(path) || 0) + 1;
    hits.set(path, n);
    let body = files[path];
    if (opts.onRequest) body = opts.onRequest(path, n, body);
    if (body === undefined) { res.writeHead(404).end("not found"); return; }
    res.writeHead(200, { "Content-Type": "application/octet-stream" }).end(body);
  });
  return new Promise((res) => {
    server.listen(0, "127.0.0.1", () => {
      const { port } = server.address();
      res({ url: `http://127.0.0.1:${port}/`, port, close: () => new Promise((r) => server.close(r)) });
    });
  });
}

test("parseProvenance accepts files and sha256 maps, strips leading slash, rejects bad hashes", () => {
  const good = { "index.html": sha("a") };
  const p1 = parseProvenance(JSON.stringify({ url: "http://127.0.0.1:1/", built_at: "2027-01-01T00:00:00Z", git_head: "abc", files: { "/index.html": sha("a") } }));
  assert.equal(p1.url, "http://127.0.0.1:1/");
  assert.equal(p1.files["index.html"], sha("a"));
  assert.equal(p1.git_head, "abc");
  const p2 = parseProvenance({ sha256: good });
  assert.equal(p2.files["index.html"], sha("a"));
  assert.throws(() => parseProvenance({ files: { "index.html": "not-a-hash" } }), /not a sha256/);
  assert.throws(() => parseProvenance("not json"), /not valid JSON/);
  assert.throws(() => parseProvenance({}), /files or sha256/);
});

test("verifyProvenance passes when served files match and stay stable", async () => {
  const files = { "index.html": "<html>v1</html>", "app.js": "console.log(1)", "vpod-runner.wasm": "WASM-BYTES" };
  const srv = await startServer(files);
  try {
    const provenance = parseProvenance({
      url: srv.url,
      built_at: "2027-01-01T12:00:00Z",
      git_head: "deadbeef",
      files: Object.fromEntries(Object.entries(files).map(([k, v]) => [k, sha(v)])),
    });
    const r = await verifyProvenance(srv.url, provenance, { settleMs: 20 });
    assert.equal(r.ok, true, JSON.stringify(r.mismatches));
    assert.equal(r.stable, true);
    assert.equal(r.missing.length, 0);
    assert.equal(r.mismatches.length, 0);
    assert.equal(r.git_head, "deadbeef");
  } finally { await srv.close(); }
});

test("verifyProvenance fails on a hash mismatch", async () => {
  const files = { "index.html": "<html>v2</html>", "app.js": "a", "vpod-runner.wasm": "w" };
  const srv = await startServer(files);
  try {
    const provenance = parseProvenance({
      files: {
        "index.html": sha("<html>v1</html>"),
        "app.js": sha("a"),
        "vpod-runner.wasm": sha("w"),
      },
    });
    const r = await verifyProvenance(srv.url, provenance, { settleMs: 0 });
    assert.equal(r.ok, false);
    assert.ok(r.mismatches.some((m) => m.startsWith("index.html:")));
  } finally { await srv.close(); }
});

test("verifyProvenance fails when the build changes during verification", async () => {
  const files = { "index.html": "<html>same</html>", "app.js": "first", "vpod-runner.wasm": "wasm" };
  const srv = await startServer(files, {
    onRequest: (path, n, body) => (path === "app.js" && n > 1 ? "second" : body),
  });
  try {
    const provenance = parseProvenance({
      files: {
        "index.html": sha(files["index.html"]),
        "app.js": sha("first"),
        "vpod-runner.wasm": sha("wasm"),
      },
    });
    const r = await verifyProvenance(srv.url, provenance, { settleMs: 10 });
    assert.equal(r.ok, false);
    assert.equal(r.stable, false);
    assert.ok(r.mismatches.some((m) => /app\.js: changed during verification/.test(m)), r.mismatches.join("; "));
  } finally { await srv.close(); }
});

test("verifyProvenance requires the entry-point files and matching url", async () => {
  const files = { "index.html": "i", "app.js": "a" };
  const srv = await startServer(files);
  try {
    const provenance = parseProvenance({
      url: "http://127.0.0.1:1/",
      files: { "index.html": sha("i"), "app.js": sha("a") },
    });
    const r = await verifyProvenance(srv.url, provenance, { settleMs: 0 });
    assert.equal(r.ok, false);
    assert.ok(r.missing.includes("vpod-runner.wasm"));
    assert.ok(r.mismatches.some((m) => /does not match --url/.test(m)));
    for (const f of REQUIRED_PROVENANCE_FILES) assert.ok(f.length > 0);
  } finally { await srv.close(); }
});

test("statsFromTimestamps computes fps and p95 gaps", () => {
  const ts = Array.from({ length: 11 }, (_, i) => 1000 + i * 40);
  const s = statsFromTimestamps(ts);
  assert.equal(s.frames, 11);
  assert.ok(Math.abs(s.fps - 25) < 1e-6);
  assert.ok(Math.abs(s.p95_ms - 40) < 1e-6);
  assert.equal(statsFromTimestamps([]).fps, 0);
  assert.equal(statsFromTimestamps([5]).frames, 1);
});

test("compareToBaseline applies the fps-gate tolerance", () => {
  const c = compareToBaseline(15.5, 23.56, { relative: 0.3, absolute_fps: 1.0 });
  assert.equal(c.pass, true);
  assert.ok(Math.abs(c.min_fps - (23.56 * 0.7 - 1.0)) < 1e-9);
  assert.equal(compareToBaseline(15.4, 23.56, { relative: 0.3, absolute_fps: 1.0 }).pass, false);
  assert.equal(compareToBaseline(0, 23.56, {}).pass, false);
});

test("classifyProgressText recognises percent, speed, ETA and byte counters", () => {
  const c = classifyProgressText("42% · 1.2 MB / 2.9 MB · 512 KB/s · ETA 3 s");
  assert.ok(c);
  assert.equal(c.pct, true);
  assert.equal(c.speed, true);
  assert.equal(c.eta, true);
  assert.equal(c.bytes, true);
  assert.equal(classifyProgressText("Starting 2048…"), null);
  assert.equal(classifyProgressText(""), null);
  assert.equal(classifyProgressText("ETA 12 s").eta, true);
});

test("detectPanic recognises the shared-core fault lines and extracts DFAR/pc", () => {
  const logs = [
    { text: "st pc=00001d6c ... asleep" },
    { text: "s5l8702: fault state DFAR 0xea00002a DFSR 0x00000005 (read)" },
    { text: "s5l8702: unmapped read 0xea00002a (page 0xea000000) val=0x00000000 pc 0x0817b444" },
  ];
  const p = detectPanic(logs);
  assert.equal(p.detected, true);
  assert.equal(p.dfar, "0xea00002a");
  assert.equal(p.pc, "0x0817b444");
  assert.ok(p.lines.length >= 2);
  assert.equal(detectPanic([{ text: "cpu: host interpreter" }]).detected, false);
  assert.equal(detectPanic([]).detected, false);
});

test("web-smoke.sh skips the 8 native matrix hosts with a reason", async () => {
  const out = await mkdtemp(join(tmpdir(), "web-smoke-test-"));
  try {
    const r = await runShell(["--host", "macos", "--out", out]);
    assert.equal(r.code, 0, r.stderr);
    const data = JSON.parse(await readFile(join(out, "web-smoke-macos.json"), "utf8"));
    assert.equal(data.check, "web-smoke");
    assert.equal(data.host, "macos");
    assert.equal(data.status, "skip");
    assert.match(data.detail, /web host/);
  } finally { await rm(out, { recursive: true, force: true }); }
});

test("web-smoke.sh skips without a URL or verified provenance", async () => {
  const out = await mkdtemp(join(tmpdir(), "web-smoke-test-"));
  try {
    const r1 = await runShell(["--host", "web", "--out", out], { VPOD_WEB_URL: "", VPOD_WEB_PROVENANCE: "" });
    assert.equal(r1.code, 0, r1.stderr);
    const d1 = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(d1.status, "skip");
    assert.match(d1.detail, /stable web build URL/);

    const r2 = await runShell(["--host", "web", "--out", out, "--url", "http://127.0.0.1:1/"], { VPOD_WEB_PROVENANCE: "" });
    assert.equal(r2.code, 0, r2.stderr);
    const d2 = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(d2.status, "skip");
    assert.match(d2.detail, /provenance/);

    const r3 = await runShell(["--host", "web", "--out", out, "--url", "http://127.0.0.1:1/", "--provenance", "/nonexistent/provenance.json"]);
    assert.equal(r3.code, 0, r3.stderr);
    const d3 = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(d3.status, "skip");
    assert.match(d3.detail, /provenance file not found/);
  } finally { await rm(out, { recursive: true, force: true }); }
});

test("web-smoke.sh rejects unknown arguments with exit 2", async () => {
  const r = await runShell(["--bogus"]);
  assert.equal(r.code, 2);
  assert.match(r.stderr, /unknown argument/);
});

test("web-smoke.sh fails (exit 1) on a provenance mismatch without launching Chrome", async () => {
  const files = { "index.html": "served-index", "app.js": "served-app", "vpod-runner.wasm": "served-wasm" };
  const srv = await startServer(files);
  const out = await mkdtemp(join(tmpdir(), "web-smoke-test-"));
  try {
    const prov = JSON.stringify({
      url: srv.url,
      git_head: "test",
      files: {
        "index.html": sha("different-index"),
        "app.js": sha(files["app.js"]),
        "vpod-runner.wasm": sha(files["vpod-runner.wasm"]),
      },
    });
    const r = await runShell(["--host", "web", "--out", out, "--url", srv.url, "--provenance", prov]);
    assert.equal(r.code, 1, r.stderr + r.stdout);
    const data = JSON.parse(await readFile(join(out, "web-smoke-web.json"), "utf8"));
    assert.equal(data.status, "fail");
    assert.match(data.detail, /provenance mismatch/);
    assert.equal(data.rows.boot.status, "fail");
    const pv = JSON.parse(await readFile(join(out, "evidence", "web-smoke-web", "provenance.json"), "utf8"));
    assert.equal(pv.ok, false);
  } finally {
    await srv.close();
    await rm(out, { recursive: true, force: true });
  }
});

test("the module is discovered by the parity harness as a module", async () => {
  const r = await new Promise((res) => {
    execFile(resolve(repoRoot, "tools/parity/run"), ["--list"], { env: process.env }, (err, stdout, stderr) => {
      res({ code: err ? 1 : 0, stdout, stderr });
    });
  });
  assert.equal(r.code, 0, r.stderr);
  assert.match(r.stdout, /web-smoke\s+module\s+all hosts/);
});
