#!/usr/bin/env python3
"""Headless Classic runner probe for click-wheel games and RepriseOS homebrew.

Boots the production Classic machine (RepriseOS guest on a folder drive) in the
headless runner, installs one title into /Reprise/Games, navigates
Extras > Games with real wheel/button key bytes, launches the title, drives it
and records what the frame stream and the PCM sink actually did:

  * install:   vpod-drive-ctl install-games result for the title's zip
  * launches:  the frame stream leaves the Games list for a game screen
  * gameplay:  frames presented, distinct frames and fps over a driven window
  * audio:     PCM bytes / non-silent share and audio-rate events in the window
  * failure:   the reason a title did not launch or did not advance

Every claim in docs/GAMES-COMPATIBILITY.md comes from this probe's JSON and
its captured PNG frames. Nothing here edits the tree or touches a real player.
"""
from __future__ import annotations

import argparse
import errno
import hashlib
import json
import os
import plistlib
import select
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
from array import array
from pathlib import Path

from PIL import Image

FRAME_MAGIC = 0x31465049  # "IPF1"
EVENT_MAGIC = 0x31455049  # "IPE1"
HEADER = 16

EVENT_NAMES = {
    1: "click",
    2: "volume",
    3: "backlight",
    4: "radio",
    5: "audio_rate",
    6: "game",
}

# The three games every Classic 6G/7G ships with; the Games list sorts all
# titles (built-in and installed) alphabetically, case-insensitive.
BUILTIN_GAMES = ("iPod Quiz", "Klondike", "Vortex")

# Default drive scripts. Each entry is (key, settle seconds after it).
# Buttons: "\n" is a complete Select click; F/B/P/M press with f/b/p/m release;
# e/q are wheel detents. Scripts are sent until the gameplay window is full.
DRIVE_SCRIPTS = {
    # A generic tour: select, turn the wheel both ways, press every button.
    "standard": [
        ("\n", 0.7), ("e", 0.35), ("e", 0.35), ("e", 0.35), ("\n", 0.7),
        ("q", 0.35), ("q", 0.35), ("q", 0.35), ("\n", 0.7),
        ("F", 0.25), ("f", 0.15), ("B", 0.25), ("b", 0.15),
        ("P", 0.25), ("p", 0.15), ("\n", 0.7),
        ("e", 0.35), ("e", 0.35), ("e", 0.35), ("\n", 0.7),
    ],
    # PAC-MAN: NEW USER name entry (three letters, back to the check mark,
    # confirm), PLAY GAME > START GAME, then move in the maze.
    "pacman": [
        ("\n", 0.5), ("\n", 0.5), ("\n", 0.5),
        ("q", 0.3), ("q", 0.3), ("q", 0.3), ("q", 0.3), ("q", 0.3), ("q", 0.3),
        ("\n", 0.7), ("\n", 0.7), ("\n", 1.0),
        ("e", 0.45), ("e", 0.45), ("e", 0.45), ("\n", 0.45),
        ("q", 0.45), ("q", 0.45), ("\n", 0.45),
        ("F", 0.45), ("B", 0.45), ("\n", 0.45),
        ("e", 0.45), ("e", 0.45), ("q", 0.45), ("\n", 0.45),
    ],
    # 2048: NEW GAME, then slide tiles with wheel and buttons.
    "2048": [
        ("\n", 1.0), ("e", 0.4), ("e", 0.4), ("q", 0.4), ("q", 0.4),
        ("\n", 0.5), ("F", 0.4), ("B", 0.4), ("P", 0.4), ("\n", 0.5),
        ("e", 0.4), ("q", 0.4), ("e", 0.4), ("\n", 0.5),
    ],
    # Bejeweled: START CLASSIC GAME, three initials, back to the check mark,
    # confirm, then swap gems on the board.
    "bejeweled": [
        ("\n", 0.9), ("\n", 0.45), ("\n", 0.45), ("\n", 0.45),
        ("q", 0.28), ("q", 0.28), ("q", 0.28), ("q", 0.28), ("q", 0.28), ("q", 0.28),
        ("\n", 0.9),
        ("e", 0.5), ("e", 0.5), ("e", 0.5), ("\n", 0.5),
        ("q", 0.5), ("q", 0.5), ("\n", 0.5), ("F", 0.5), ("B", 0.5), ("\n", 0.5),
    ],
    # Vortex: press the center button, enter initials, start.
    "vortex": [
        ("\n", 1.0), ("\n", 0.6), ("e", 0.4), ("\n", 0.6), ("\n", 0.6),
        ("\n", 0.8), ("e", 0.4), ("e", 0.4), ("q", 0.4), ("\n", 0.6),
    ],
}


def script_for(title_id: str, title_name: str, explicit: str) -> str:
    if explicit and explicit != "auto":
        return explicit
    low = (title_id + " " + title_name).lower()
    if "pac-man" in low and "ms." not in low:
        return "pacman"
    if title_id == "2048" or "2048" in low:
        return "2048"
    if "bejeweled" in low:
        return "bejeweled"
    if "vortex" in low:
        return "vortex"
    return "standard"


def rgb565_to_image(data: bytes, w: int, h: int) -> Image.Image:
    img = Image.new("RGB", (w, h))
    px = img.load()
    for i in range(w * h):
        v = data[2 * i] | (data[2 * i + 1] << 8)
        px[i % w, i // w] = (((v >> 11) & 0x1F) * 255 // 31,
                             ((v >> 5) & 0x3F) * 255 // 63,
                             (v & 0x1F) * 255 // 31)
    return img


class AudioMeter(threading.Thread):
    """Count PCM bytes and non-silent samples the runner writes to stdout."""

    def __init__(self, pipe):
        super().__init__(daemon=True)
        self.pipe = pipe
        self.lock = threading.Lock()
        self.bytes = 0
        self.nonzero = 0
        self.samples = 0
        self.stop = threading.Event()

    def run(self):
        while not self.stop.is_set():
            try:
                r, _, _ = select.select([self.pipe], [], [], 0.1)
            except (OSError, ValueError):
                break
            if not r:
                continue
            try:
                chunk = os.read(self.pipe.fileno(), 1 << 16)
            except OSError:
                break
            if not chunk:
                break
            n = len(chunk) - (len(chunk) & 1)
            a = array("h")
            a.frombytes(chunk[:n])
            nz = sum(1 for v in a if v > 24 or v < -24)
            with self.lock:
                self.bytes += n
                self.samples += len(a)
                self.nonzero += nz

    def read(self):
        with self.lock:
            return self.bytes, self.samples, self.nonzero


class FrameStore:
    def __init__(self):
        self.lock = threading.Lock()
        self.frames = []
        self.events = []
        self.latest = None

    def add_frame(self, t, seq, w, h, data):
        hsh = hashlib.sha1(data).hexdigest()
        n = len(data) // 2
        step = max(1, n // 20000)
        colors = len({data[2 * i] | (data[2 * i + 1] << 8) for i in range(0, n, step)})
        rec = {"t": t, "seq": seq, "hash": hsh, "colors": colors, "w": w, "h": h}
        with self.lock:
            self.frames.append(rec)
            self.latest = (w, h, data)
        return rec

    def add_event(self, t, kind, value):
        with self.lock:
            self.events.append({"t": t, "kind": kind, "name": EVENT_NAMES.get(kind, str(kind)), "value": value})

    def count(self):
        with self.lock:
            return len(self.frames)

    def last(self):
        with self.lock:
            return self.frames[-1] if self.frames else None

    def image(self):
        with self.lock:
            if not self.latest:
                return None
            w, h, data = self.latest
        return rgb565_to_image(data, w, h)

    def window(self, t0, t1):
        with self.lock:
            return [f for f in self.frames if t0 <= f["t"] <= t1]

    def events_between(self, t0, t1):
        with self.lock:
            return [e for e in self.events if t0 <= e["t"] <= t1]


class Runner:
    def __init__(self, runner_bin: Path, body: Path, drive: Path, work: Path,
                 firmware: Path, root: Path, data_dir: Path, extra_env=None,
                 audio: bool = True, guid: str = "000A270012345678"):
        self.runner_bin = Path(runner_bin)
        self.body = Path(body)
        self.drive = Path(drive)
        self.work = Path(work)
        self.firmware = Path(firmware)
        self.root = Path(root)
        self.data_dir = Path(data_dir)
        self.extra_env = extra_env or {}
        self.audio = audio
        self.guid = guid
        self.proc = None
        self.store = FrameStore()
        self.meter = None
        self.log_path = self.work / "runner.log"
        self._thread = None
        self._stop = threading.Event()
        self._logf = None

    def start(self):
        self.work.mkdir(parents=True, exist_ok=True)
        fifo = self.work / "frames.fifo"
        if fifo.exists():
            fifo.unlink()
        env = dict(os.environ)
        env.update({
            "RUNNER_TMP": str(self.work) + "/",
            "FRAMES_FIFO": str(fifo),
            "AUDIO_OUT": "-" if self.audio else "/dev/null",
            "HIBERNATE_ON_EOF": "0",
            "CLICKER": "0",
            "VPOD_MACHINE": "classic",
            "VPOD_ROOT": str(self.root),
            "VPOD_DATA_DIR": str(self.data_dir),
            "VPOD_DISK": str(self.drive),
            "VDISK": str(self.drive),
            "VDISK_SECTOR_SIZE": "4096",
            "VDISK_FIRMWARE": str(self.firmware),
            "PODIUM_MEDIA": str(self.drive),
            "PODIUM_GUID": self.guid,
            "VPOD_USB_VBUS": "0",
            "VPOD_EMU_MODE": "performance",
            "VPOD_CLASSIC_RAM_MB": "96",
            "VPOD_VPU": "0",
            "PATH": "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + env.get("PATH", ""),
        })
        env.update(self.extra_env)
        self._logf = open(self.log_path, "wb")
        self.proc = subprocess.Popen(
            [str(self.runner_bin), str(self.body)],
            cwd=str(self.root), env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE if self.audio else subprocess.DEVNULL,
            stderr=self._logf,
        )
        if self.audio:
            self.meter = AudioMeter(self.proc.stdout)
            self.meter.start()
        self._thread = threading.Thread(target=self._reader, args=(fifo,), daemon=True)
        self._thread.start()
        return self

    def _reader(self, fifo: Path):
        fd = -1
        buf = bytearray()
        while not self._stop.is_set():
            if fd < 0:
                try:
                    fd = os.open(str(fifo), os.O_RDONLY | os.O_NONBLOCK)
                except OSError as e:
                    if e.errno in (errno.ENOENT, errno.ENXIO):
                        time.sleep(0.02)
                        continue
                    raise
            r, _, _ = select.select([fd], [], [], 0.05)
            if not r:
                if self.proc and self.proc.poll() is not None and self._stop.is_set():
                    break
                continue
            try:
                chunk = os.read(fd, 1 << 20)
            except OSError:
                continue
            if not chunk:
                time.sleep(0.01)
                continue
            buf += chunk
            while len(buf) >= HEADER:
                magic, w, h, seq = struct.unpack_from("<IHHI", buf, 0)
                if magic == FRAME_MAGIC:
                    need = HEADER + w * h * 2
                    if len(buf) < need:
                        break
                    data = bytes(buf[HEADER:need])
                    del buf[:need]
                    self.store.add_frame(time.monotonic(), seq, w, h, data)
                elif magic == EVENT_MAGIC:
                    kind = struct.unpack_from("<H", buf, 4)[0]
                    value = struct.unpack_from("<I", buf, 8)[0]
                    del buf[:HEADER]
                    self.store.add_event(time.monotonic(), kind, value)
                else:
                    del buf[:1]
        if fd >= 0:
            os.close(fd)

    # ---- input -----------------------------------------------------------
    def send(self, data: str):
        try:
            self.proc.stdin.write(data.encode("latin-1"))
            self.proc.stdin.flush()
        except (BrokenPipeError, OSError):
            pass

    def click_select(self, settle: float = 0.4):
        self.send("\n")
        time.sleep(settle)

    # ---- observation -----------------------------------------------------
    def wait_frames(self, n=1, timeout=60.0):
        t0 = time.monotonic()
        start = self.store.count()
        while time.monotonic() - t0 < timeout:
            if self.store.count() >= start + n:
                return True
            if self.proc.poll() is not None:
                return self.store.count() >= start + n
            time.sleep(0.03)
        return False

    def wait_quiet(self, quiet=0.8, timeout=15.0):
        t0 = time.monotonic()
        last_n = self.store.count()
        last_t = time.monotonic()
        while time.monotonic() - t0 < timeout:
            n = self.store.count()
            if n != last_n:
                last_n = n
                last_t = time.monotonic()
            elif time.monotonic() - last_t >= quiet:
                return True
            time.sleep(0.04)
        return False

    def snapshot(self, path: Path):
        img = self.store.image()
        if img is None:
            return None
        path.parent.mkdir(parents=True, exist_ok=True)
        img.save(path)
        return img

    def stop(self):
        self._stop.set()
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.send_signal(signal.SIGTERM)
                self.proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                try:
                    self.proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pass
        if self._thread:
            self._thread.join(timeout=2)
        if self.meter:
            self.meter.stop.set()
            self.meter.join(timeout=1)
        if self._logf:
            try:
                self._logf.close()
            except OSError:
                pass


# ---- screen geometry (320x240 Classic UI) ----------------------------------

def blue_bands(img: Image.Image, x0: int = 4, x1: int = 140):
    """Vertical runs of the blue selection highlight in the left list pane."""
    px = img.load()
    w, h = img.size
    runs = []
    cur = None
    for y in range(h):
        n = 0
        for x in range(x0, x1, 2):
            r, g, b = px[x, y]
            if b > r + 30 and b > 100:
                n += 1
        on = n > 20
        if on and cur is None:
            cur = y
        if not on and cur is not None:
            runs.append((cur, y - 1))
            cur = None
    if cur is not None:
        runs.append((cur, h - 1))
    return [r for r in runs if r[1] - r[0] >= 12]


def menu_row(img: Image.Image, wide: bool = False):
    """(selected row, band height) for a Classic menu or the Games list.

    Classic menus use 25 px rows from y=20; the Games list uses 55 px two-line
    rows across the full pane width (x 60..300).
    """
    bands = blue_bands(img, 60 if wide else 4, 300 if wide else 140)
    if not bands:
        return None, 0
    top, bot = bands[0]
    height = bot - top + 1
    row = round((top - 20) / (55.0 if height > 35 else 25.0))
    return row, height


def on_games_list(img: Image.Image) -> bool:
    bands = blue_bands(img, 60, 300)
    return any((b - a + 1) >= 40 for a, b in bands)


# ---- probe steps ------------------------------------------------------------

def install_title(drive_ctl: Path, drive: Path, zip_path: Path, env: dict):
    r = subprocess.run(
        [sys.executable, str(drive_ctl), "install-games", str(zip_path), str(drive)],
        capture_output=True, text=True, env=env, timeout=180,
    )
    out = (r.stdout or "").strip()
    try:
        data = json.loads(out.splitlines()[-1]) if out else {}
    except ValueError:
        data = {"ok": False, "message": out[-300:]}
    if r.returncode != 0:
        data.setdefault("ok", False)
        data["message"] = (data.get("message") or (r.stderr or out)[-300:])
    return data


def list_name(drive: Path, installed_id: str) -> str:
    manifest = drive / "Reprise" / "Games" / installed_id / "Manifest.plist"
    try:
        p = plistlib.loads(manifest.read_bytes())
        return str(p.get("Name") or p.get("GUID") or installed_id)
    except (OSError, ValueError):
        return installed_id


def target_row(name: str) -> int:
    key = name.casefold()
    return sum(1 for b in BUILTIN_GAMES if b.casefold() < key)


def goto_row(r: Runner, target: int, wide: bool, tall: bool, max_steps: int = 30) -> bool:
    for _ in range(max_steps):
        img = r.store.image()
        if img is None:
            time.sleep(0.1)
            continue
        row, h = menu_row(img, wide)
        if row == target and ((h > 35) == tall):
            return True
        r.send("e" if (row is None or row < target) else "q")
        time.sleep(0.5)
        r.wait_quiet(0.35, 3.0)
    return False


def frame_stats(frames):
    n = len(frames)
    distinct = len({f["hash"] for f in frames})
    gaps = [b["t"] - a["t"] for a, b in zip(frames, frames[1:])]
    ordered = sorted(gaps)
    p95 = ordered[int(0.95 * (len(ordered) - 1))] if ordered else 0.0
    span = (frames[-1]["t"] - frames[0]["t"]) if n >= 2 else 0.0
    colors = [f["colors"] for f in frames] or [0]
    return {
        "frames": n,
        "distinct": distinct,
        "fps": round((n - 1) / span, 2) if span > 0 else 0.0,
        "distinct_fps": round(distinct / (span + 1e-9), 2) if span > 0 else 0.0,
        "p95_gap_ms": round(p95 * 1000.0, 1),
        "max_gap_ms": round((max(gaps) if gaps else 0.0) * 1000.0, 1),
        "colors_min": min(colors),
        "colors_max": max(colors),
        "first_hash": frames[0]["hash"] if frames else "",
        "last_hash": frames[-1]["hash"] if frames else "",
    }


def probe(args) -> dict:
    out_dir = Path(args.out) / args.title_id
    out_dir.mkdir(parents=True, exist_ok=True)
    result = {
        "id": args.title_id,
        "name": args.title_name,
        "kind": args.kind,
        "zip": args.zip,
        "at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "install": None,
        "list_name": "",
        "list_row": None,
        "launched": False,
        "launch_s": None,
        "gameplay": None,
        "audio": None,
        "responsive_inputs": "",
        "failure": "",
        "frames": {},
    }

    work = Path(args.work) / args.title_id
    drive = work / "drive"
    if drive.exists():
        shutil.rmtree(drive)
    work.mkdir(parents=True, exist_ok=True)
    # APFS clone when possible (cheap, copy-on-write); copy otherwise.
    cp = subprocess.run(["cp", "-cR", str(args.drive_template), str(drive)],
                        capture_output=True, text=True)
    if cp.returncode != 0:
        shutil.copytree(args.drive_template, drive)

    env = dict(os.environ)
    env.update({"VPOD_DATA_DIR": str(args.data_dir), "VPOD_ROOT": str(args.root),
                "VPOD_DRIVE_MODE": "folder"})
    inst = install_title(Path(args.drive_ctl), drive, Path(args.zip), env)
    result["install"] = {"ok": bool(inst.get("ok")), "games": inst.get("games", []),
                         "message": inst.get("message", "")}
    if not inst.get("ok"):
        result["failure"] = f"install failed: {inst.get('message', 'unknown')}"
        return result
    installed_id = (inst.get("games") or [args.title_id])[0]
    result["list_name"] = list_name(drive, installed_id)
    result["list_row"] = target_row(result["list_name"])

    body = drive / "Reprise" / "Firmware" / "reprise.bin"
    r = Runner(args.runner, body, drive, work / "run", args.firmware, args.root,
               args.data_dir, audio=not args.no_audio)
    r.start()
    try:
        if not r.wait_frames(1, timeout=args.boot_timeout):
            result["failure"] = "runner produced no frame (boot timeout)"
            return result
        r.wait_quiet(1.0, 10.0)
        r.snapshot(out_dir / "00-main-menu.png")
        result["frames"]["main_menu"] = str(out_dir / "00-main-menu.png")

        # Main menu -> Extras (row 4) -> Games (row 4) -> Games list.
        if not goto_row(r, 4, False, False):
            result["failure"] = "could not select Extras on the main menu"
            r.snapshot(out_dir / "01-nav-fail.png")
            return result
        r.click_select(0.7)
        r.wait_quiet(0.7, 6.0)
        r.snapshot(out_dir / "01-extras-menu.png")
        if not goto_row(r, 4, False, False):
            result["failure"] = "could not select Games in Extras"
            r.snapshot(out_dir / "01-nav-fail.png")
            return result
        r.click_select(0.9)
        r.wait_quiet(0.8, 8.0)
        img = r.store.image()
        if img is None or not on_games_list(img):
            result["failure"] = "Games list did not open from Extras > Games"
            r.snapshot(out_dir / "01-nav-fail.png")
            return result
        if not goto_row(r, result["list_row"], True, True):
            result["failure"] = f"could not select list row {result['list_row']} ({result['list_name']})"
            r.snapshot(out_dir / "01-nav-fail.png")
            return result
        r.snapshot(out_dir / "02-list-selected.png")
        result["frames"]["list_selected"] = str(out_dir / "02-list-selected.png")

        # Launch.
        t_launch_start = time.monotonic()
        r.send("\n")
        launch_seen = None
        while time.monotonic() - t_launch_start < args.launch_timeout:
            time.sleep(0.15)
            if r.proc.poll() is not None:
                result["failure"] = f"runner exited ({r.proc.returncode}) while launching"
                break
            img = r.store.image()
            if img is not None and not on_games_list(img):
                launch_seen = time.monotonic()
                break
        if launch_seen is None:
            if not result["failure"]:
                result["failure"] = f"still on the Games list after {args.launch_timeout:.0f}s"
            r.snapshot(out_dir / "03-launch-stuck.png")
            result["frames"]["launch_stuck"] = str(out_dir / "03-launch-stuck.png")
            return result
        result["launched"] = True
        result["launch_s"] = round(launch_seen - t_launch_start, 2)
        time.sleep(0.5)
        r.snapshot(out_dir / "03-launch.png")
        result["frames"]["launch"] = str(out_dir / "03-launch.png")
        # Let the title finish loading to its first interactive screen.
        r.wait_quiet(1.0, args.settle_timeout)
        r.snapshot(out_dir / "04-ready.png")
        result["frames"]["ready"] = str(out_dir / "04-ready.png")

        # Drive it: send the script until the gameplay window is full.
        script = DRIVE_SCRIPTS[script_for(args.title_id, result["list_name"], args.drive_script)]
        t0 = time.monotonic()
        t_end = t0 + args.gameplay_seconds
        a0 = r.meter.read() if r.meter else (0, 0, 0)
        i = 0
        responsive = 0
        sent = 0
        mid_shot = False
        while time.monotonic() < t_end:
            key, settle = script[i % len(script)]
            i += 1
            before = r.store.count()
            r.send(key)
            sent += 1
            time.sleep(min(settle, max(0.05, t_end - time.monotonic())))
            if r.store.count() > before:
                responsive += 1
            if not mid_shot and time.monotonic() - t0 >= args.gameplay_seconds * 0.5:
                r.snapshot(out_dir / "05-gameplay-mid.png")
                result["frames"]["gameplay_mid"] = str(out_dir / "05-gameplay-mid.png")
                mid_shot = True
        t1 = time.monotonic()
        r.snapshot(out_dir / "06-gameplay-end.png")
        result["frames"]["gameplay_end"] = str(out_dir / "06-gameplay-end.png")
        a1 = r.meter.read() if r.meter else (0, 0, 0)
        fr = r.store.window(t0, t1)
        stats = frame_stats(fr)
        stats["seconds"] = round(t1 - t0, 2)
        buckets = []
        bt = t0
        while bt < t1 - 0.05:
            b1 = min(bt + 2.0, t1)
            bfr = r.store.window(bt, b1)
            bs = frame_stats(bfr)
            bs["at"] = round(bt - t0, 1)
            bs["seconds"] = round(b1 - bt, 2)
            buckets.append({k: bs[k] for k in ("at", "seconds", "frames", "distinct", "fps", "colors_max")})
            bt = b1
        stats["buckets"] = buckets
        result["gameplay"] = stats
        result["responsive_inputs"] = f"{responsive}/{sent}"
        abytes = a1[0] - a0[0]
        asamples = a1[1] - a0[1]
        anz = a1[2] - a0[2]
        rates = sorted({e["value"] for e in r.store.events_between(t0, t1) if e["kind"] == 5})
        result["audio"] = {
            "bytes": abytes,
            "samples": asamples,
            "nonzero_pct": round(100.0 * anz / asamples, 1) if asamples else 0.0,
            "rates": rates,
        }
        if stats["distinct"] < 2:
            result["failure"] = "launched but no distinct gameplay frames in the window"
        elif stats["frames"] < 2:
            result["failure"] = "launched but fewer than two frames presented in the window"
        result["runner_exit"] = r.proc.poll()
    finally:
        r.stop()
        log = ""
        try:
            log = Path(r.log_path).read_text(errors="replace")
        except OSError:
            pass
        notable = [l for l in log.splitlines()
                   if any(w in l.lower() for w in ("panic", "reboot", "crash", "abort",
                                                    "unsupported", "no longer supported",
                                                    "error", "failed"))]
        result["notable_log"] = notable[-6:]
        result["log_tail"] = log[-400:]
        try:
            shutil.rmtree(work)
        except OSError:
            pass
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--runner", required=True)
    ap.add_argument("--drive-template", required=True)
    ap.add_argument("--drive-ctl", required=True)
    ap.add_argument("--firmware", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--data-dir", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--title-id", required=True)
    ap.add_argument("--title-name", required=True)
    ap.add_argument("--kind", choices=("clickwheel", "reprise"), default="clickwheel")
    ap.add_argument("--zip", required=True)
    ap.add_argument("--result", required=True)
    ap.add_argument("--drive-script", default="auto")
    ap.add_argument("--gameplay-seconds", type=float, default=6.0)
    ap.add_argument("--launch-timeout", type=float, default=20.0)
    ap.add_argument("--settle-timeout", type=float, default=14.0)
    ap.add_argument("--boot-timeout", type=float, default=60.0)
    ap.add_argument("--no-audio", action="store_true")
    args = ap.parse_args()
    res = probe(args)
    Path(args.result).parent.mkdir(parents=True, exist_ok=True)
    Path(args.result).write_text(json.dumps(res, indent=2) + "\n")
    print(f"{res['id']}: launched={res['launched']} "
          f"distinct={(res['gameplay'] or {}).get('distinct', 0)} "
          f"fps={(res['gameplay'] or {}).get('fps', 0)} "
          f"audio_pct={(res['audio'] or {}).get('nonzero_pct', 0)} "
          f"failure={res['failure'] or '-'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
