#!/usr/bin/env python3
"""A local GUI for building an Iridium package on a desktop computer.

Runs an HTTP server on 127.0.0.1, opens the form in the browser, and starts
`firmware/iridium-build.py` with the fields the user filled in. It is a plain
standard-library server on purpose: it must run on Linux, macOS and Windows
with the Python the builder already needs, and it must not add a toolkit the
release machine has to install.

    python3 firmware/iridium-build-gui.py [--port 8765] [--no-browser]

Nothing leaves the computer: the server binds loopback only, and the build is
the same command line the CLI runs, so a package made here has exactly the
checks and layout documented in docs/EXPERIENCES.md.
"""
from __future__ import annotations

import argparse
import html
import json
import subprocess
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs

HERE = Path(__file__).resolve().parent
BUILDER = HERE / "iridium-build.py"
JOBS: dict[int, dict] = {}
JOBS_LOCK = threading.Lock()
NEXT_JOB = [1]

# One line per form control: (name, label, kind, help). The kind picks the
# input; textareas take one value per line where the CLI takes a repeatable
# flag. Keeping the spec here means the form and the argument mapping cannot
# drift apart.
FIELDS = [
    ("experience", "Experience", "select:iridium,ipod,rockbox,desktop",
     "iridium is the full selector; the others boot one system straight in."),
    ("release", "Y2Linux first-install folder", "text",
     "The unpacked release folder (contains manifest.json)."),
    ("out", "Output folder", "text", "Where the package folder and zip are written."),
    ("ipsw", "iPod .ipsw (optional)", "text", "For an iPod software experience."),
    ("osos", "Unpacked OS image (optional)", "text",
     "A decrypted OS image, for firmware porters."),
    ("firmware", "Unpacked firmware image (optional)", "text",
     "The firmware image that goes with the OS image."),
    ("identity", "Firmware identity (optional)", "text",
     "A name for an unpacked pair; detected when left empty."),
    ("rockbox", "Rockbox zip (optional)", "text", "The stock Rockbox build."),
    ("rockbox_builds", "More Rockbox builds (optional)", "textarea",
     "One per line: ID=ZIP[=LABEL|DESCRIPTION]."),
    ("label", "Restart label", "text", "Shown on the menu's Restart row."),
    ("package_name", "Package name (optional)", "text",
     "Folder and zip name; defaults to the release's name."),
    ("systems", "Allowed systems", "text",
     "Comma list (ipod, rockbox, rockbox:<id>, desktop, linux); empty means all."),
    ("splash", "Splash image (optional)", "text",
     "A 4:3 240p-360p image, shown until the packaged system boots."),
    ("desktop_root", "Desktop root tar (optional)", "text",
     "Staged only when the package includes the desktop."),
    ("radio_firmware", "Radio firmware folder (optional)", "text",
     "The reviewed Wi-Fi/BT/FM files; defaults to firmware/.cache/radiofw."),
    ("remote", "Remote access (SSH, VNC)", "select:preset,sealed,allowed",
     "preset: sealed for ipod and rockbox, allowed for iridium and desktop. "
     "A sealed player can never run SSH or VNC, whatever files are copied to it."),
]
CHECKS = [
    ("ssh_on", "Keep SSH enabled at first boot", False),
    ("wifi_ssh_guest", "Keep Wi-Fi SSH on while a guest owns USB (implied by SSH on)", False),
    ("no_owner_key", "Public package: install no SSH key", False),
    ("no_desktop", "No desktop (also hides VNC settings)", False),
    ("no_reborn", "Hide Reborn", False),
    ("no_packages", "Hide the package keeper", False),
    ("no_youtube", "Hide the YouTube downloader", False),
    ("no_wireless_audio", "Hide AirPlay/DLNA/Cast streaming", False),
    ("no_radio_firmware", "Development: build without radio firmware", False),
    ("no_zip", "Folder only, no zip", False),
    ("dry_run", "Check only (no build)", False),
]


def form_page(message: str = "") -> str:
    """The one page: every field, the warnings, and the Build button."""
    rows = []
    for name, label, kind, help_text in FIELDS:
        if kind.startswith("select:"):
            options = "".join(
                f'<option value="{html.escape(o)}">{html.escape(o)}</option>'
                for o in kind.split(":", 1)[1].split(","))
            control = f'<select name="{name}">{options}</select>'
        elif kind == "textarea":
            control = f'<textarea name="{name}" rows="3"></textarea>'
        else:
            control = f'<input name="{name}" type="text" autocomplete="off">'
        rows.append(
            f'<label class="row"><span class="name">{html.escape(label)}</span>'
            f'{control}<small>{html.escape(help_text)}</small></label>')
    checks = "".join(
        f'<label class="check"><input type="checkbox" name="{name}"'
        f'{" checked" if default else ""}> {html.escape(label)}</label>'
        for name, label, default in CHECKS)
    note = f'<p class="note">{html.escape(message)}</p>' if message else ""
    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<title>Build an Iridium package</title>
<style>
:root {{ color-scheme: light dark; }}
body {{ font: 15px/1.45 system-ui, sans-serif; max-width: 820px; margin: 2rem auto;
       padding: 0 1rem; }}
h1 {{ font-size: 1.45rem; margin-bottom: .2rem; }}
p.lede {{ color: #777; margin-top: .2rem; }}
form {{ margin-top: 1.2rem; }}
label.row {{ display: grid; grid-template-columns: 220px 1fr; gap: .35rem .8rem;
            align-items: start; margin: .55rem 0; }}
label.row small {{ grid-column: 2; color: #777; }}
label.row > span.name {{ padding-top: .35rem; font-weight: 600; }}
input[type=text], select, textarea {{ width: 100%; padding: .4rem .5rem;
  border: 1px solid #9995; border-radius: 6px; font: inherit; background: #8881; }}
textarea {{ font-family: ui-monospace, monospace; font-size: .9em; }}
.checks {{ display: grid; grid-template-columns: 1fr 1fr; gap: .25rem .8rem;
           margin: 1rem 0; }}
button {{ padding: .6rem 1.1rem; font: inherit; font-weight: 600;
         border-radius: 8px; border: 1px solid #2b6cb0; background: #2b6cb0;
         color: white; cursor: pointer; }}
.note {{ color: #b45309; }}
</style></head><body>
<h1>Build an Iridium package</h1>
<p class="lede">The radio firmware is embedded, the player boots into the
experience you choose, and the Iridium menu stays for radio, networking and
USB. Features you switch off here are gone from the finished player.</p>
{note}
<form method="post" action="/build">
{chr(10).join(rows)}
<div class="checks">{checks}</div>
<button type="submit">Build package</button>
</form>
<p><small>Everything runs on this computer; nothing is uploaded.</small></p>
</body></html>"""


def log_page(job_id: int) -> str:
    """A page that shows one build's log as it grows."""
    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<title>Building package</title>
<style>
body {{ font: 14px/1.4 system-ui, sans-serif; margin: 1.5rem; }}
pre {{ background: #111; color: #eee; padding: 1rem; border-radius: 8px;
      white-space: pre-wrap; word-break: break-word; min-height: 12rem; }}
.status {{ font-weight: 700; }}
a {{ color: #2b6cb0; }}
</style></head><body>
<h1>Build log</h1>
<p>Status: <span class="status" id="status">starting…</span>
&middot; <a href="/">back to the form</a></p>
<pre id="log"></pre>
<script>
const id = {job_id};
async function poll() {{
  const r = await fetch('/log.json?id=' + id);
  const j = await r.json();
  document.getElementById('log').textContent = j.log;
  const s = document.getElementById('status');
  s.textContent = j.status;
  if (j.status === 'building') setTimeout(poll, 700);
}}
poll();
</script></body></html>"""


def cli_args(values: dict, checks: dict) -> list[str]:
    """Turn the submitted form into iridium-build.py arguments.

    Empty fields are omitted, so the CLI and the package builder keep their
    own defaults. A repeatable Rockbox build is one line per value, exactly as
    the CLI documents it.
    """
    args = [sys.executable, str(BUILDER)]
    for name in ("experience", "release", "out", "ipsw", "identity", "rockbox",
                 "label", "package_name", "systems", "splash", "desktop_root",
                 "radio_firmware"):
        value = (values.get(name) or "").strip()
        if value:
            args += [f"--{name.replace('_', '-')}", value]
    osos = (values.get("osos") or "").strip()
    firmware = (values.get("firmware") or "").strip()
    if osos and firmware:
        args += ["--unpacked", osos, firmware]
    for line in (values.get("rockbox_builds") or "").splitlines():
        line = line.strip()
        if line:
            args += ["--rockbox-build", line]
    remote = (values.get("remote") or "preset").strip()
    if remote == "sealed":
        args.append("--no-remote")
    elif remote == "allowed":
        args.append("--remote")
    for name, _, _ in CHECKS:
        if checks.get(name):
            args.append(f"--{name.replace('_', '-')}")
    return args


def run_job(job_id: int, cmd: list[str]) -> None:
    """Run the builder and append its output to the job until it exits."""
    job = JOBS[job_id]
    job["cmd"] = cmd
    try:
        proc = subprocess.Popen(cmd, cwd=str(HERE.parent), stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, bufsize=1)
    except OSError as exc:
        with JOBS_LOCK:
            job["lines"].append(f"cannot start the builder: {exc}")
            job["status"] = "failed"
        return
    assert proc.stdout is not None
    for line in proc.stdout:
        with JOBS_LOCK:
            job["lines"].append(line.rstrip("\n"))
    code = proc.wait()
    with JOBS_LOCK:
        job["status"] = "done" if code == 0 else f"failed (exit {code})"


class Handler(BaseHTTPRequestHandler):
    """Serve the form, start one build, and stream that build's log."""

    def log_message(self, fmt: str, *args) -> None:
        """Keep the console quiet: the page is the log."""
        return

    def send(self, body: str, status: int = 200) -> None:
        """Send an HTML or JSON body with the right type and length."""
        raw = body.encode()
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self) -> None:  # noqa: N802 - the stdlib's spelling
        if self.path.startswith("/log.json"):
            query = parse_qs(self.path.split("?", 1)[1] if "?" in self.path else "")
            try:
                job_id = int(query.get("id", ["0"])[0])
            except ValueError:
                job_id = 0
            with JOBS_LOCK:
                job = JOBS.get(job_id)
                body = json.dumps({"log": "\n".join(job["lines"]) if job else "",
                                   "status": job["status"] if job else "unknown"})
            self.send(body, 200 if job else 404)
            return
        if self.path.startswith("/log"):
            query = parse_qs(self.path.split("?", 1)[1] if "?" in self.path else "")
            try:
                job_id = int(query.get("id", ["0"])[0])
            except ValueError:
                job_id = 0
            self.send(log_page(job_id))
            return
        self.send(form_page())

    def do_POST(self) -> None:  # noqa: N802 - the stdlib's spelling
        if not self.path.startswith("/build"):
            self.send("not found", 404)
            return
        length = int(self.headers.get("Content-Length", "0"))
        form = parse_qs(self.rfile.read(length).decode(), keep_blank_values=True)
        values = {k: v[0] for k, v in form.items()}
        checks: dict = {}
        for name, _, _ in CHECKS:
            checks[name] = name in form
        if not (values.get("release") or "").strip() or not (values.get("out") or "").strip():
            self.send(form_page("A release folder and an output folder are required."), 400)
            return
        cmd = cli_args(values, checks)
        with JOBS_LOCK:
            job_id = NEXT_JOB[0]
            NEXT_JOB[0] += 1
            JOBS[job_id] = {"lines": ["$ " + " ".join(cmd)], "status": "building",
                            "cmd": cmd}
        threading.Thread(target=run_job, args=(job_id, cmd), daemon=True).start()
        self.send_response(303)
        self.send_header("Location", f"/log?id={job_id}")
        self.send_header("Content-Length", "0")
        self.end_headers()


def main() -> int:
    """Serve the form on loopback and, unless asked not to, open the browser."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()
    if not BUILDER.is_file():
        print(f"iridium-build-gui: {BUILDER} is missing", file=sys.stderr)
        return 1
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://127.0.0.1:{args.port}/"
    print(f"iridium package builder: {url}  (Ctrl+C stops it)")
    if not args.no_browser:
        threading.Timer(0.4, webbrowser.open, args=(url,)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
