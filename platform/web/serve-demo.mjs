/* Local demo server for the vPod web build.
 *   node platform/web/serve-demo.mjs [port]
 * Serves the static build, the firmware bodies and the game packages, with
 * HTTP range support so big files stream. No build step, no dependencies. */
import { createServer } from "node:http";
import { stat, createReadStream, existsSync } from "node:fs";
import { join, dirname, normalize, extname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const repo = resolve(here, "..", "..");
const out = process.env.VPOD_WEB_OUT || join(here, "build");
const port = Number(process.argv[2] || process.env.VPOD_WEB_PORT || 8470);

const types = {
  ".html": "text/html; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".mjs": "text/javascript; charset=utf-8",
  ".json": "application/json",
  ".wasm": "application/wasm",
  ".bin": "application/octet-stream",
  ".png": "image/png", ".jpg": "image/jpeg", ".svg": "image/svg+xml",
  ".zip": "application/zip",
};

const server = createServer((req, res) => {
  const url = new URL(req.url, "http://local");
  const path = normalize(decodeURIComponent(url.pathname)).replace(/^(\.\.[/\\])+/, "");
  let root = out;
  if (path.startsWith("/assets/firmware/")) {
    const body = path.replace("/assets/firmware/", "");
    const map = { "reprise.bin": "firmware/guest/classic-2.0.5/reprise.bin", "osos.bin": "firmware/guest/classic-2.0.5/osos.bin" };
    if (map[body]) return send(join(repo, map[body]));
    /* Other firmware bodies (Rockbox forks, Classic firmware partition) live
     * in the build output or in the local caches when the copy was skipped. */
    if (body === "Firmware-38.9.0.5") {
      const candidates = [
        join(out, "assets", "firmware", body),
        join(repo, "firmware", ".cache", "classic", "qemu", body),
        join(repo, "platform", "macos", ".build", "staged-firmware", body),
      ];
      const found = candidates.find((c) => existsSync(c));
      if (found) return send(found);
    }
  }
  if (path.startsWith("/games/")) {
    const rel = path.replace("/games/", "");
    const candidates = [
      join(out, "games", rel),
      join(repo, "install-cache", "clickwheel-games", rel),
      join(repo, "games", "clickwheel-games", rel),
    ];
    const found = candidates.find((c) => existsSync(c));
    if (found) return send(found);
    res.writeHead(404).end(); return;
  }
  const rel = path === "/" ? "index.html" : path.slice(1);
  const file = join(root, rel);
  return send(file);

  function send(file, code = 200) {
    stat(file, (err, st) => {
      if (err || !st.isFile()) { res.writeHead(404).end("not found"); return; }
      const type = types[extname(file)] || "application/octet-stream";
      const range = req.headers.range;
      const headers = { "Content-Type": type, "Accept-Ranges": "bytes", "Cache-Control": "no-cache" };
      if (range) {
        const m = /bytes=(\d*)-(\d*)/.exec(range);
        let start = m[1] ? Number(m[1]) : 0;
        let end = m[2] ? Number(m[2]) : st.size - 1;
        if (start > end || start >= st.size) { res.writeHead(416, { "Content-Range": `bytes */${st.size}` }).end(); return; }
        end = Math.min(end, st.size - 1);
        res.writeHead(206, { ...headers, "Content-Range": `bytes ${start}-${end}/${st.size}`, "Content-Length": end - start + 1 });
        createReadStream(file, { start, end }).pipe(res);
      } else {
        res.writeHead(code, { ...headers, "Content-Length": st.size });
        createReadStream(file).pipe(res);
      }
    });
  }
});
server.listen(port, "127.0.0.1", () => {
  console.log(`vpod web demo: http://127.0.0.1:${port}/  (build: ${out})`);
});
