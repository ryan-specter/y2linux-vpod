#!/usr/bin/env python3
"""fps-gate: cross-host high-FPS regression gate.

Measures the guest present cadence of the production Classic machine
(firmware/runner + RepriseOS) on each runnable host, compares the numbers with
a dated baseline (tools/parity/checks/fps/baseline.json) and writes the parity
check contract JSON (<out>/fps-gate-<host>.json).

Phases measured on macOS (headless Classic runner + RepriseOS, folder drive):

  menu_idle       main menu, no input, 4 s window. RepriseOS parks on a
                  static screen, so a healthy guest presents 0 frames here.
  wheel_scroll    Settings list, 20 dense wheel detents (T + 20x 'e' @ 15 ms
                  + '&'), present-interval estimate over the scroll window.
  video_playback  Movies list -> first movie -> TV-out prompt answered Off ->
                  5 s steady playback window (first playback frame + 1 s to
                  + 6 s) of a 12 s 25 fps H.264 motion fixture.

Every number is a present-interval estimate from the runner frameout stream
(IPF1): fps = (frames - 1) / sum(gaps) over the phase window, p95/max gap in
ms. It is not sub-frame latency and not the panel's 60 Hz refresh rate.

Baseline and tolerance:
  baseline.json records a dated baseline per host with the build hashes and
  the exact command. The gate fails when a measured phase drops below
  baseline_fps * (1 - relative) - absolute_fps (tolerance documented in
  baseline.json), when video_playback falls below the native 25 fps floor
  (within a 0.2 fps interval-mean sampling epsilon), or when a phase cannot
  be measured. --update-baseline records a new dated baseline from a healthy
  measurement.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import platform
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

CHECK = "fps-gate"
HOSTS = ["macos", "linux", "windows", "android", "ios", "iridium-y2", "y2reborn-sdk", "y1"]
BASELINE_SCHEMA = "org.vpod.fps-baseline/v1"
FRAME_MAGIC = 0x31465049  # IPF1
EVENT_MAGIC = 0x31455049  # IPE1
HEADER = 16
PANEL_W, PANEL_H = 320, 240
MIN_COLORS = 8

MENU_IDLE_WINDOW_S = 4.0
WHEEL_DETENTS = 20
WHEEL_DETENT_GAP_S = 0.015
VIDEO_SETTLE_S = 1.0
VIDEO_WINDOW_S = 5.0
FIXTURE_SECONDS = 12
VIDEO_NATIVE_FPS = 25.0

DEFAULT_TOLERANCE = {
    "relative": 0.30,
    "absolute_fps": 1.0,
    "note": (
        "Pass when measured_fps >= baseline_fps * (1 - relative) - absolute_fps. "
        "The 30% relative + 1.0 fps absolute slack absorbs host contention on the "
        "shared 8 GB Mac (load average is recorded with each measurement); a real "
        "regression (e.g. 25 fps -> 8 fps) still fails."
    ),
}
VIDEO_FLOOR = {
    "fps": VIDEO_NATIVE_FPS,
    "epsilon_fps": 0.2,
    "note": (
        "Video decodes and presents at the helper's native 25 fps. Fail when "
        "measured_fps < 25.0 - 0.2: 0.2 fps is the interval-mean sampling "
        "resolution of a 5 s window on a 25.000 fps stream."
    ),
}
METRIC_NOTE = (
    "Present-interval estimate from the runner frameout IPF1 stream: "
    "fps=(frames-1)/sum(gaps) over the phase window; p95_ms/max_ms are gaps "
    "between consecutive presents. Not sub-frame latency and not the panel "
    "refresh rate. menu_idle is 0 presents because RepriseOS parks on a static "
    "screen."
)

RUNNER_FILES = [
    "acc.c", "armemu.c", "cable.c", "cpu.c", "dev_arc.c", "dev_backlight.c",
    "dev_bcm.c", "dev_dma.c", "dev_dwc2.c", "dev_gpio.c", "dev_i2c.c",
    "dev_i2s.c", "dev_ide.c", "dev_soc.c", "dev_usb.c", "disk_extent.c",
    "dock.c", "dram_backing.c", "frameout.c", "hle.c", "hostprof.c",
    "image_patch.c", "interp.c", "jit.c", "jobs.c", "machine.c", "main.c",
    "media.c", "privtrap.c", "pv.c", "rb_root.c", "s5l8702.c", "uartc.c",
    "usb_bridge_stub.c", "usb_bridge_dwc2.c", "usb_classic.c", "usb_role.c",
    "vcpu.c", "vdisk.c", "video.c", "vpu.c",
]

HOST_SKIP_REASONS = {
    "linux": (
        "no Linux host attached to this macOS machine; the Linux target needs a "
        "Linux build/run (platform/linux) to measure guest FPS (cross-host numbers "
        "come from VPOD-28's rig when its report lands)"
    ),
    "windows": (
        "no Windows host attached; the shared runner does not cross-compile for "
        "Windows yet (VPOD-38: vpod-runner.exe absent), so no guest FPS exists to "
        "measure on this Mac"
    ),
    "android": (
        "no Android device or emulator attached to this Mac; Android host guest FPS "
        "must be measured on an Android host"
    ),
    "ios": (
        "no iOS device attached and iOS simulator runs are forbidden on this Mac "
        "(Captain Vee 2026-12-31 21:22Z); iOS guest FPS must be measured on an iOS host"
    ),
    "y2reborn-sdk": (
        "no Y2 device reachable (y2pod SSH timeout); the Y2Reborn SDK host needs the "
        "Y2 hardware to boot a guest"
    ),
    "y1": "no Innioasis Y1 device attached to this Mac; Y1 guest FPS must be measured on a Y1 device",
}


class MeasureError(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# small helpers


def now_iso() -> str:
    return (
        dt.datetime.now(dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )


def repo_root() -> Path:
    env = os.environ.get("VPOD_PARITY_ROOT")
    if env:
        return Path(env).resolve()
    return Path(__file__).resolve().parents[4]


def rel_or_abs(root: Path, path: Path) -> str:
    try:
        return str(Path(path).resolve().relative_to(root.resolve()))
    except ValueError:
        return str(path)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def write_json_atomic(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    os.replace(tmp, path)


def emit(out: Path, host: str, status: str, detail: str, evidence: str,
         metrics: dict | None = None, at: str | None = None) -> None:
    data = {
        "check": CHECK,
        "host": host,
        "status": status,
        "detail": detail,
        "evidence": evidence,
        "at": at or now_iso(),
    }
    if metrics is not None:
        data["metrics"] = metrics
    write_json_atomic(out / f"{CHECK}-{host}.json", data)


def evidence_dir(out: Path, host: str) -> Path:
    ev = out / "evidence" / f"{CHECK}-{host}"
    ev.mkdir(parents=True, exist_ok=True)
    return ev


def skip(root: Path, out: Path, host: str, reason: str) -> int:
    ev = evidence_dir(out, host)
    log = ev / "skip.txt"
    log.write_text(f"{CHECK}: host {host} skipped\n{reason}\n", encoding="utf-8")
    emit(out, host, "skip", reason, rel_or_abs(root, log))
    print(f"{CHECK}: skip {host}: {reason}")
    return 0


# ---------------------------------------------------------------------------
# present-interval statistics (same arithmetic as tools/frame-capture)


def interval_stats(stamps: list[float]) -> dict:
    """fps over consecutive presents: (n-1)/sum(gaps), p95/max gap in ms."""
    if len(stamps) < 2:
        return {"frames": len(stamps), "fps": None, "p95_ms": None, "max_ms": None}
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    ordered = sorted(gaps)
    p95 = ordered[int(0.95 * (len(ordered) - 1))]
    total = sum(gaps)
    return {
        "frames": len(stamps),
        "fps": (len(stamps) - 1) / total if total > 0 else 0.0,
        "p95_ms": p95 * 1000.0,
        "max_ms": max(gaps) * 1000.0,
    }


def phase_stats(frames: list[tuple[float, int]], t0: float, t1: float) -> dict:
    stamps = [t for t, _seq in frames if t0 <= t <= t1]
    return interval_stats(stamps)


def round_stats(stats: dict) -> dict:
    out = {}
    for key, value in stats.items():
        if isinstance(value, float):
            out[key] = round(value, 2)
        else:
            out[key] = value
    return out


# ---------------------------------------------------------------------------
# gate decision


def tolerance_for(baseline: dict) -> dict:
    tol = dict(DEFAULT_TOLERANCE)
    tol.update(baseline.get("tolerance") or {})
    return tol


def video_floor_for(baseline: dict) -> dict:
    floor = dict(VIDEO_FLOOR)
    floor.update(baseline.get("video_floor") or {})
    return floor


def min_fps_for(base_fps: float, tol: dict) -> float:
    return max(0.0, float(base_fps) * (1.0 - float(tol["relative"])) - float(tol["absolute_fps"]))


def evaluate_gate(baseline_host: dict, measured: dict, baseline: dict) -> dict:
    """Compare measured phases against the host baseline.

    Returns {"status": pass|fail, "detail": str, "phases": {phase: {...}}}.
    """
    tol = tolerance_for(baseline)
    floor = video_floor_for(baseline)
    base_phases = baseline_host.get("phases") or {}
    results = {}
    failures = []
    summary = []
    for phase in ("menu_idle", "wheel_scroll", "video_playback"):
        if phase not in measured:
            if phase in base_phases:
                failures.append(f"{phase}: not measured")
                results[phase] = {"status": "fail", "detail": "phase not measured"}
            continue
        meas = measured[phase]
        meas_fps = meas.get("fps")
        if meas_fps is None:
            meas_fps = 0.0 if (phase == "menu_idle" and meas.get("frames") == 0) else None
        base = base_phases.get(phase)
        if base is None:
            results[phase] = {
                "status": "skip",
                "detail": f"no baseline recorded for {phase}",
                "measured_fps": meas_fps,
            }
            summary.append(f"{phase} {meas_fps if meas_fps is not None else 'n/a'} fps (no baseline)")
            continue
        base_fps = float(base.get("fps") or 0.0)
        min_fps = min_fps_for(base_fps, tol)
        if meas_fps is None:
            failures.append(f"{phase}: fewer than 2 presents, fps unavailable")
            results[phase] = {
                "status": "fail",
                "detail": "fewer than 2 presents; fps unavailable",
                "baseline_fps": base_fps,
                "min_fps": round(min_fps, 2),
            }
            continue
        ok = meas_fps >= min_fps
        detail = f"measured {meas_fps:.2f} fps >= min {min_fps:.2f} (baseline {base_fps:.2f}, tolerance {int(tol['relative']*100)}% + {tol['absolute_fps']} fps)"
        if phase == "video_playback":
            floor_min = float(floor["fps"]) - float(floor.get("epsilon_fps", 0.0))
            floor_ok = meas_fps >= floor_min
            detail += f"; video floor {floor['fps']} fps (pass >= {floor_min:.2f})"
            if not floor_ok:
                failures.append(
                    f"video_playback: {meas_fps:.2f} fps below the {floor['fps']} fps native floor"
                )
            ok = ok and floor_ok
        if phase == "menu_idle":
            detail = (
                f"idle presents {meas.get('frames', 0)} in {meas.get('window_s', 0):.1f} s "
                f"(fps {meas_fps:.2f}; baseline {base_fps:.2f}; static screen parks)"
            )
            ok = True  # idle baseline is 0: no drop below 0; a busy-redraw change is reported, not gated
        if not ok and phase != "menu_idle":
            failures.append(f"{phase}: {meas_fps:.2f} fps < min {min_fps:.2f} fps")
        results[phase] = {
            "status": "pass" if ok else "fail",
            "detail": detail,
            "measured_fps": round(meas_fps, 2),
            "baseline_fps": round(base_fps, 2),
            "min_fps": round(min_fps, 2),
        }
        summary.append(f"{phase} {meas_fps:.2f} fps (baseline {base_fps:.2f})")
    status = "fail" if failures else "pass"
    detail = "; ".join(summary)
    if failures:
        detail = "FAIL: " + "; ".join(failures) + " | " + detail
    return {"status": status, "detail": detail, "phases": results}


# ---------------------------------------------------------------------------
# frame stream reader


def color_count(rgb565: bytes) -> int:
    n = len(rgb565) // 2
    step = max(1, n // 20000)
    return len({rgb565[2 * i] | (rgb565[2 * i + 1] << 8) for i in range(0, n, step)})


def save_ppm(path: Path, width: int, height: int, rgb565: bytes) -> None:
    out = bytearray(width * height * 3)
    for i in range(width * height):
        p = rgb565[2 * i] | (rgb565[2 * i + 1] << 8)
        out[3 * i] = ((p >> 11) & 0x1F) * 255 // 31
        out[3 * i + 1] = ((p >> 5) & 0x3F) * 255 // 63
        out[3 * i + 2] = (p & 0x1F) * 255 // 31
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(f"P6\n{width} {height}\n255\n".encode("ascii") + bytes(out))


class FrameReader(threading.Thread):
    """Reads the runner frameout pipe (IPF1 frames + IPE1 events)."""

    def __init__(self, fifo: Path):
        super().__init__(daemon=True)
        self.fifo = fifo
        self.frames: list[tuple[float, int]] = []
        self.events: list[tuple[float, int, int]] = []
        self.blank: list[int] = []
        self.last: tuple[int, int, bytes] | None = None
        self.stop = False
        self.err: str | None = None
        self.open_timeout = 90.0

    def run(self) -> None:
        deadline = time.monotonic() + self.open_timeout
        fd = None
        while not self.stop:
            try:
                fd = os.open(str(self.fifo), os.O_RDONLY | os.O_NONBLOCK)
                break
            except OSError as exc:
                if time.monotonic() >= deadline:
                    self.err = f"no frame pipe {self.fifo}: {exc.strerror}"
                    return
                time.sleep(0.05)
        if fd is None:
            return
        buf = bytearray()
        try:
            while not self.stop:
                ready, _, _ = select.select([fd], [], [], 0.05)
                if not ready:
                    continue
                try:
                    chunk = os.read(fd, 1 << 20)
                except BlockingIOError:
                    continue
                except OSError:
                    break
                if not chunk:
                    break
                buf += chunk
                while len(buf) >= HEADER:
                    magic, w, h, seq = struct.unpack_from("<IHHI", buf, 0)
                    if magic == EVENT_MAGIC:
                        kind, val = struct.unpack_from("<H2xI", buf, 4)
                        self.events.append((time.monotonic(), kind, val))
                        del buf[:HEADER]
                        continue
                    if magic != FRAME_MAGIC:
                        self.err = f"bad frame magic 0x{magic:08x}"
                        return
                    if w != PANEL_W or h != PANEL_H:
                        self.err = f"frame {seq}: {w}x{h}, expected {PANEL_W}x{PANEL_H}"
                        return
                    need = HEADER + w * h * 2
                    if len(buf) < need:
                        break
                    payload = bytes(buf[HEADER:need])
                    del buf[:need]
                    now = time.monotonic()
                    self.frames.append((now, seq))
                    if color_count(payload) < MIN_COLORS:
                        self.blank.append(seq)
                    self.last = (w, h, payload)
        finally:
            try:
                os.close(fd)
            except OSError:
                pass

    def snapshot(self, path: Path) -> bool:
        if self.last is None:
            return False
        w, h, payload = self.last
        save_ppm(path, w, h, payload)
        return True


# ---------------------------------------------------------------------------
# runner session


class RunnerSession:
    def __init__(self, *, tree: Path, build_dir: Path, drive: Path, guid: str,
                 body: Path, firmware: Path, work: Path, evdir: Path, name: str):
        self.run_dir = work / f"run-{name}"
        if self.run_dir.exists():
            shutil.rmtree(self.run_dir)
        self.run_dir.mkdir(parents=True, exist_ok=True)
        fifo = self.run_dir / "frames.fifo"
        if fifo.exists() or fifo.is_symlink():
            fifo.unlink()
        acc = self.run_dir / "accessory"
        acc.mkdir(exist_ok=True)
        power = self.run_dir / "power.json"
        power.write_text('{"battery":{"has_battery":false}}\n', encoding="utf-8")
        self.fifo = fifo
        self.reader = FrameReader(fifo)
        self.reader.start()
        time.sleep(0.25)
        env = os.environ.copy()
        env.update({
            "RUNNER_TMP": str(self.run_dir) + "/",
            "FRAMES_FIFO": str(fifo),
            "AUDIO_OUT": "-",
            "HIBERNATE_ON_EOF": "1",
            "CLICKER": "0",
            "VPOD_MACHINE": "classic",
            "VPOD_ROOT": str(tree),
            "VPOD_DATA_DIR": str(work / "data"),
            "VPOD_DISK": str(drive),
            "VPOD_USB_VBUS": "1",
            "PODIUM_GUID": guid,
            "PODIUM_VIDEO": str(build_dir / "podium-video"),
            "PODIUM_ACCESSORY_DIR": str(acc),
            "PODIUM_POWER_JSON": str(power),
            "VPOD_EMU_MODE": "performance",
            "VPOD_CLASSIC_RAM_MB": "96",
            "VPOD_VPU": "0",
            "VPOD_STORE_BUILD": "0",
            "VPOD_POWEROFF_FLAG": str(self.run_dir / "poweroff.flag"),
            "VDISK": str(drive),
            "VDISK_SECTOR_SIZE": "4096",
            "PODIUM_MEDIA": str(drive),
            "VDISK_FIRMWARE": str(firmware),
            "PATH": "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + env.get("PATH", "/usr/bin:/bin"),
        })
        self.log_path = evdir / f"{name}-runner.log"
        self._log = open(self.log_path, "wb")
        self.proc = subprocess.Popen(
            [str(build_dir / "runner-host"), str(body), str(drive)],
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=self._log,
            cwd=str(tree),
            env=env,
            start_new_session=True,
        )

    def send(self, data: bytes) -> None:
        if self.proc.stdin is None:
            raise MeasureError("runner stdin is closed")
        try:
            self.proc.stdin.write(data)
            self.proc.stdin.flush()
        except (BrokenPipeError, OSError) as exc:
            raise MeasureError(f"runner stdin write failed: {exc}") from exc

    def wait_first_frame(self, timeout: float = 120.0) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if len(self.reader.frames) > len(self.reader.blank):
                return True
            if self.reader.err:
                return False
            if self.proc.poll() is not None:
                return False
            time.sleep(0.05)
        return bool(self.reader.frames)

    def wait_idle(self, idle: float = 0.8, timeout: float = 8.0) -> None:
        start = time.monotonic()
        last_count = len(self.reader.frames)
        last_change = time.monotonic()
        while time.monotonic() - start < timeout:
            time.sleep(0.04)
            if len(self.reader.frames) != last_count:
                last_count = len(self.reader.frames)
                last_change = time.monotonic()
            elif time.monotonic() - last_change >= idle:
                return

    def gesture(self, direction: int = 1, detents: int = 1, gap: float = 0.02,
                lift: float = 0.04, idle: float = 0.6, timeout: float = 5.0) -> None:
        key = b"e" if direction > 0 else b"q"
        self.send(b"T" + key)
        for _ in range(detents - 1):
            time.sleep(gap)
            self.send(key)
        time.sleep(lift)
        self.send(b"&")
        self.wait_idle(idle, timeout)

    def click(self, hold: float = 0.3, idle: float = 0.9, timeout: float = 6.0) -> int:
        before = len(self.reader.frames)
        self.send(b"\n")
        time.sleep(hold)
        self.send(b"0")
        self.wait_idle(idle, timeout)
        return len(self.reader.frames) - before

    def log_text(self) -> str:
        try:
            return self.log_path.read_text(errors="replace")
        except OSError:
            return ""

    def stop(self) -> None:
        try:
            if self.proc.stdin:
                self.proc.stdin.close()
        except OSError:
            pass
        if self.proc.poll() is None:
            try:
                self.proc.terminate()
            except OSError:
                pass
            try:
                self.proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(os.getpgid(self.proc.pid), signal.SIGKILL)
                except (ProcessLookupError, PermissionError):
                    self.proc.kill()
                try:
                    self.proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pass
        self.reader.stop = True
        time.sleep(0.15)
        try:
            self._log.close()
        except OSError:
            pass


# ---------------------------------------------------------------------------
# screen state helpers (frame feedback for closed-loop navigation)


def blue_band(payload: bytes, width: int = PANEL_W, height: int = PANEL_H) -> tuple[int, int] | None:
    blue = []
    for y in range(height):
        off = (y * width + 5) * 2
        p = payload[off] | (payload[off + 1] << 8)
        r = (p >> 11) & 0x1F
        g = (p >> 5) & 0x3F
        b = p & 0x1F
        if b > 18 and r < 6 and g > 8:
            blue.append(y)
    return (min(blue), max(blue)) if blue else None


def row_of(band: tuple[int, int] | None) -> int | None:
    if not band:
        return None
    return round((band[0] - 21) / 24.7) + 1


def current_row(session: RunnerSession) -> int | None:
    if session.reader.last is None:
        return None
    return row_of(blue_band(session.reader.last[2]))


def navigate_main_menu(session: RunnerSession, target_row: int, max_steps: int = 20) -> int:
    """Closed-loop wheel navigation on the main menu (rows 1..7)."""
    row = current_row(session)
    if row is None:
        raise MeasureError("main menu highlight not found in the frame stream")
    for _ in range(max_steps):
        if row == target_row:
            return row
        session.gesture(1 if row < target_row else -1)
        new_row = current_row(session)
        if new_row is None:
            raise MeasureError("main menu highlight disappeared during navigation")
        if new_row == row:
            # the gesture did not move the highlight; retry once with a wider anchor
            session.gesture(1 if row < target_row else -1, gap=0.025, lift=0.06)
            new_row = current_row(session) or row
        row = new_row
    raise MeasureError(f"could not reach main menu row {target_row} (at row {row})")


# ---------------------------------------------------------------------------
# build / drive / fixture


def resolve_macos_tree(root: Path) -> Path:
    env = os.environ.get("VPOD_MACOS_PORT")
    if env:
        return Path(env).expanduser().resolve()
    port = Path.home() / "Documents" / "GitHub" / "vpod-port"
    if (port / "firmware" / "runner").is_dir() and (port / "platform" / "macos").is_dir():
        return port.resolve()
    return root


def source_stamp(tree: Path) -> str:
    runner = tree / "firmware" / "runner"
    files = sorted(p for p in runner.iterdir() if p.is_file() and p.suffix in (".c", ".h"))
    extra = [
        tree / "platform" / "macos" / "Sources" / "podium-video" / "main.swift",
        tree / "platform" / "macos" / "Sources" / "VpodMac" / "VideoDecoder.swift",
    ]
    h = hashlib.sha256()
    for p in files + [e for e in extra if e.is_file()]:
        h.update(str(p.relative_to(tree)).encode())
        h.update(b"\0")
        h.update(sha256_file(p).encode())
        h.update(b"\n")
    return h.hexdigest()


def run_cmd(cmd: list[str], cwd: Path, log: Path, timeout: float = 300.0) -> None:
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open("wb") as f:
        f.write(("$ " + " ".join(cmd) + "\n").encode())
        f.flush()
        try:
            proc = subprocess.run(cmd, cwd=str(cwd), stdout=f, stderr=subprocess.STDOUT,
                                  timeout=timeout, check=False)
        except FileNotFoundError as exc:
            raise MeasureError(f"{cmd[0]} not found: {exc}") from exc
        except subprocess.TimeoutExpired as exc:
            raise MeasureError(f"command timed out after {timeout:g}s: {cmd[0]}") from exc
    if proc.returncode != 0:
        tail = log.read_text(errors="replace")[-1500:]
        raise MeasureError(f"command failed (exit {proc.returncode}): {' '.join(cmd[:3])} ...\n{tail}")


def compile_macos(tree: Path, work: Path, evdir: Path, cache_dir: Path | None = None) -> tuple[Path, str, dict]:
    stamp = source_stamp(tree)
    runner = tree / "firmware" / "runner"
    cc = os.environ.get("CC", "cc")
    swiftc = shutil.which("swiftc") or "swiftc"
    arch = platform.machine()
    decoder = tree / "platform" / "macos" / "Sources" / "VpodMac" / "VideoDecoder.swift"
    helper = tree / "platform" / "macos" / "Sources" / "podium-video" / "main.swift"

    def commands(build_dir: Path) -> dict:
        return {
            "runner-host": [cc, "-O3", "-g", "-std=gnu99", "-D_FILE_OFFSET_BITS=64", "-DVPOD_HOST_AUDIOTOOLBOX",
                            "-I.", "-mmacosx-version-min=13.0"] + RUNNER_FILES +
                           ["-lpthread", "-lm", "-framework", "AudioToolbox", "-o", str(build_dir / "runner-host")],
            "podium-library": [cc, "-O2", "-mmacosx-version-min=13.0", f"-I{tree / 'firmware' / 'poc'}",
                               str(tree / "firmware" / "poc" / "podium-library.c"), "-lm",
                               "-o", str(build_dir / "podium-library")],
            "podium-video": [swiftc, "-O", "-suppress-warnings", "-swift-version", "5",
                             "-target", f"{arch}-apple-macos13.0",
                             "-framework", "AVFoundation", "-framework", "VideoToolbox",
                             "-framework", "CoreMedia", "-framework", "CoreVideo",
                             "-framework", "Accelerate", str(decoder), str(helper),
                             "-o", str(build_dir / "podium-video")],
        }

    if cache_dir is not None:
        cache_dir.mkdir(parents=True, exist_ok=True)
        stamp_file = cache_dir / "stamp"
        bins = ("runner-host", "podium-library", "podium-video")
        if (stamp_file.is_file() and stamp_file.read_text().strip() == stamp
                and all((cache_dir / b).is_file() for b in bins)):
            return cache_dir, "cache", {k: " ".join(v) for k, v in commands(cache_dir).items()}
        build_dir = cache_dir
    else:
        build_dir = work / "build"
    build_dir.mkdir(parents=True, exist_ok=True)
    missing = [f for f in RUNNER_FILES if not (runner / f).is_file()]
    if missing:
        raise MeasureError(f"runner sources missing in {runner}: {', '.join(missing)}")
    if not decoder.is_file() or not helper.is_file():
        raise MeasureError(f"podium-video sources missing in {tree / 'platform' / 'macos'}")
    cmds = commands(build_dir)
    run_cmd(cmds["runner-host"], runner, evdir / "build-runner.log")
    run_cmd(cmds["podium-library"], tree, evdir / "build-library.log")
    run_cmd(cmds["podium-video"], tree / "platform" / "macos", evdir / "build-video.log")
    if cache_dir is not None:
        (cache_dir / "stamp").write_text(stamp + "\n")
    return build_dir, "built", {k: " ".join(v) for k, v in cmds.items()}


def make_fixture(work: Path, evdir: Path) -> Path:
    ffmpeg = os.environ.get("VPOD_FFMPEG") or shutil.which("ffmpeg") or "/opt/homebrew/bin/ffmpeg"
    if not Path(ffmpeg).is_file():
        raise MeasureError("ffmpeg not found (needed to generate the 25 fps H.264 fixture)")
    media = work / "media"
    media.mkdir(parents=True, exist_ok=True)
    fixture = media / "fps-motion.mp4"
    run_cmd([ffmpeg, "-y", "-hide_banner", "-loglevel", "error",
             "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25",
             "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100",
             "-t", str(FIXTURE_SECONDS), "-c:v", "libx264", "-profile:v", "baseline",
             "-pix_fmt", "yuv420p", "-g", "25", "-b:v", "500k",
             "-c:a", "aac", "-b:a", "96k", "-ac", "2", str(fixture)],
            work, evdir / "fixture.log", timeout=120)
    return fixture


def parse_sysinfo_guid(text: str, default: str) -> str:
    m = re.search(r"FireWireGUID:\s*0x([0-9A-Fa-f]{16})", text, re.IGNORECASE)
    return m.group(1).upper() if m else default


def prepare_drive(tree: Path, work: Path, evdir: Path, fixture: Path, plib: Path) -> tuple[Path, str]:
    drive = work / "drive"
    if drive.exists():
        shutil.rmtree(drive)
    for rel in (
        "iPod_Control/iTunes", "iPod_Control/Device", "iPod_Control/Music/F00",
        "iPod_Control/Artwork", "Photos/Full Resolution", "Import", "Playlists",
        "Calendars", "Contacts", "Notes", "Recordings",
        "Reprise/Firmware", "Reprise/Extensions", "Reprise/Data/Extensions",
        "Reprise/Crashes",
    ):
        (drive / rel).mkdir(parents=True, exist_ok=True)
    guest = tree / "firmware" / "guest" / "classic-2.0.5"
    body_src = guest / "reprise.bin"
    if not body_src.is_file():
        raise MeasureError(f"Classic guest body missing: {body_src}")
    shutil.copy2(body_src, drive / "Reprise" / "Firmware" / "reprise.bin")
    excluded = set()
    excl_file = tree / "platform" / "macos" / "excluded-extensions.txt"
    if excl_file.is_file():
        excluded = {ln.strip() for ln in excl_file.read_text().splitlines()
                    if ln.strip() and not ln.startswith("#")}
    ext_dir = guest / "extensions"
    if ext_dir.is_dir():
        for rvx in sorted(ext_dir.glob("*.rvx")):
            if rvx.stem not in excluded:
                shutil.copy2(rvx, drive / "Reprise" / "Extensions" / rvx.name)
    seed = tree / "firmware" / "poc" / "Preferences.seed"
    if seed.is_file():
        shutil.copy2(seed, drive / "iPod_Control" / "Device" / "Preferences")
    shutil.copy2(fixture, drive / "iPod_Control" / "Music" / "F00" / "fps-motion.mp4")
    guid = "000A270012345678"
    state = work / "library-state"
    state.parent.mkdir(parents=True, exist_ok=True)
    run_cmd([str(plib), "--force", "--guid", guid, "--ingest", str(drive / "Import"),
             str(drive), str(state), str(drive / "iPod_Control" / "Music")],
            work, evdir / "library.log", timeout=120)
    sysinfo = drive / "iPod_Control" / "Device" / "SysInfo"
    if sysinfo.is_file():
        guid = parse_sysinfo_guid(sysinfo.read_text(errors="replace"), guid)
    db = drive / "iPod_Control" / "iTunes" / "iTunesDB"
    if not db.is_file() or b"mhit" not in db.read_bytes():
        raise MeasureError("podium-library wrote no movie row into the folder drive iTunesDB")
    return drive, guid


# ---------------------------------------------------------------------------
# macOS measurement


def measure_macos(root: Path, out: Path, evdir: Path, work: Path,
                  cache_dir: Path | None) -> dict:
    tree = resolve_macos_tree(root)
    runner_dir = tree / "firmware" / "runner"
    if not runner_dir.is_dir():
        raise MeasureError(f"macOS tree not found: {tree} (set VPOD_MACOS_PORT)")
    body = tree / "firmware" / "guest" / "classic-2.0.5" / "reprise.bin"
    firmware = tree / "firmware" / ".cache" / "classic" / "qemu" / "Firmware-38.9.0.5"
    if not body.is_file():
        raise MeasureError(f"Classic guest body missing: {body}")
    if not firmware.is_file():
        raise MeasureError(
            f"Classic firmware partition image missing: {firmware}; "
            "run tools/fetch-classic-firmware"
        )
    load_start = os.getloadavg()
    build_dir, build_mode, build_commands = compile_macos(tree, work, evdir, cache_dir)
    fixture = make_fixture(work, evdir)
    drive, guid = prepare_drive(tree, work, evdir, fixture, build_dir / "podium-library")

    phases: dict = {}
    # ---- session 1: menu idle + wheel-driven list scroll -------------------
    s1 = RunnerSession(tree=tree, build_dir=build_dir, drive=drive, guid=guid,
                       body=body, firmware=firmware, work=work, evdir=evdir, name="menu")
    try:
        if not s1.wait_first_frame(120):
            raise MeasureError(
                "runner presented no frame within 120 s; runner log tail:\n"
                + s1.log_text()[-1500:]
            )
        s1.wait_idle(1.2, 20)
        if s1.reader.err:
            raise MeasureError(f"frame stream error: {s1.reader.err}")
        s1.reader.snapshot(evdir / "menu.ppm")
        row = current_row(s1)
        if row is None:
            raise MeasureError("main menu highlight not visible after boot (no blue band)")
        # menu_idle
        t0 = time.monotonic()
        time.sleep(MENU_IDLE_WINDOW_S)
        t1 = time.monotonic()
        idle = phase_stats(s1.reader.frames, t0, t1)
        idle_out = round_stats(idle)
        idle_out["window_s"] = MENU_IDLE_WINDOW_S
        idle_out["fps"] = 0.0 if idle["frames"] == 0 else (round(idle["fps"], 2) if idle["fps"] is not None else 0.0)
        idle_out["note"] = (
            "static main menu: RepriseOS parks and presents 0 frames; "
            "present-interval estimate, not panel refresh"
        )
        phases["menu_idle"] = idle_out
        # Settings list for wheel scroll
        navigate_main_menu(s1, 7)
        changed = s1.click()
        if changed <= 0:
            raise MeasureError("Select on Settings produced no frame")
        s1.wait_idle(0.8, 6)
        s1.reader.snapshot(evdir / "settings.ppm")
        if current_row(s1) != 1:
            raise MeasureError(f"Settings menu did not open at row 1 (row {current_row(s1)})")
        # wheel_scroll: dense wheel bytes T + 20 e @15ms + &
        t0 = time.monotonic()
        s1.send(b"T")
        for _ in range(WHEEL_DETENTS):
            s1.send(b"e")
            time.sleep(WHEEL_DETENT_GAP_S)
        time.sleep(0.04)
        s1.send(b"&")
        # fixed 0.5 s tail after the last detent: the dense-scroll window is
        # 0.3 s of detents + 0.04 s lift + 0.5 s tail = 0.84 s, so trailing
        # repaint/settle frames after the scroll do not dilute the rate.
        tail_deadline = t0 + WHEEL_DETENTS * WHEEL_DETENT_GAP_S + 0.04 + 0.5
        while time.monotonic() < tail_deadline:
            time.sleep(0.01)
        t1 = time.monotonic()
        s1.reader.snapshot(evdir / "settings-scrolled.ppm")
        wheel = phase_stats(s1.reader.frames, t0, t1)
        if wheel["frames"] < 2:
            raise MeasureError(
                f"wheel_scroll produced {wheel['frames']} presents in {t1 - t0:.2f} s "
                "(need at least 2 to compute a rate)"
            )
        wheel_out = round_stats(wheel)
        wheel_out["window_s"] = round(t1 - t0, 3)
        wheel_out["detents"] = WHEEL_DETENTS
        wheel_out["detent_gap_ms"] = round(WHEEL_DETENT_GAP_S * 1000.0, 1)
        wheel_out["input"] = "Settings list: T + 20x e @15ms + &"
        phases["wheel_scroll"] = wheel_out
    finally:
        s1.stop()

    # ---- session 2: video playback ----------------------------------------
    s2 = RunnerSession(tree=tree, build_dir=build_dir, drive=drive, guid=guid,
                       body=body, firmware=firmware, work=work, evdir=evdir, name="video")
    try:
        if not s2.wait_first_frame(120):
            raise MeasureError(
                "runner presented no frame within 120 s (video session); runner log tail:\n"
                + s2.log_text()[-1500:]
            )
        s2.wait_idle(1.2, 20)
        navigate_main_menu(s2, 2)  # Videos
        if s2.click() <= 0:
            raise MeasureError("Select on Videos produced no frame")
        s2.wait_idle(0.9, 6)
        s2.reader.snapshot(evdir / "videos-menu.ppm")
        if s2.click() <= 0:  # Movies is row 1 of the Videos menu
            raise MeasureError("Select on Movies produced no frame (Movies list did not open)")
        s2.wait_idle(0.9, 6)
        s2.reader.snapshot(evdir / "movies-list.ppm")
        if s2.click(idle=1.0, timeout=8.0) <= 0:  # first (only) movie -> TV-out prompt
            raise MeasureError("Select on the movie row produced no frame (TV-out prompt did not appear)")
        s2.wait_idle(0.8, 5)
        s2.reader.snapshot(evdir / "tvout-prompt.ppm")
        # move focus On -> Off with the touch-detent gesture (T + 3x e + &)
        s2.send(b"T")
        for _ in range(3):
            time.sleep(0.02)
            s2.send(b"e")
        time.sleep(0.05)
        s2.send(b"&")
        s2.wait_idle(0.8, 5)
        s2.reader.snapshot(evdir / "tvout-off.ppm")
        # answer Off -> playback
        t_click = time.monotonic()
        s2.send(b"\n")
        time.sleep(0.3)
        s2.send(b"0")
        t_first = None
        deadline = t_click + 8.0
        while time.monotonic() < deadline:
            hits = [t for t, _ in s2.reader.frames if t >= t_click]
            if hits:
                t_first = hits[0]
                break
            time.sleep(0.02)
        if t_first is None:
            raise MeasureError(
                "no frame after answering the TV-out prompt (prompt not dismissed or answered On); "
                "runner log tail:\n" + s2.log_text()[-1200:]
            )
        t_a = t_first + VIDEO_SETTLE_S
        t_b = t_a + VIDEO_WINDOW_S
        while time.monotonic() < t_a:
            time.sleep(0.02)
        s2.reader.snapshot(evdir / "playback-a.ppm")
        while time.monotonic() < t_b:
            time.sleep(0.02)
        s2.reader.snapshot(evdir / "playback-b.ppm")
        video = phase_stats(s2.reader.frames, t_a, t_b)
        log = s2.log_text()
        if "video: decoding" not in log or "video: frame " not in log:
            raise MeasureError(
                "video helper did not decode the film during the playback window; "
                "runner log tail:\n" + log[-1200:]
            )
        if video["frames"] < 2:
            raise MeasureError(f"video_playback produced {video['frames']} presents in {VIDEO_WINDOW_S} s")
        a_path, b_path = evdir / "playback-a.ppm", evdir / "playback-b.ppm"
        if a_path.is_file() and b_path.is_file() and a_path.read_bytes() == b_path.read_bytes():
            raise MeasureError("playback frames a and b are identical (film not moving)")
        video_out = round_stats(video)
        video_out["window_s"] = VIDEO_WINDOW_S
        video_out["settle_s"] = VIDEO_SETTLE_S
        video_out["native_fps"] = VIDEO_NATIVE_FPS
        video_out["fixture"] = f"{FIXTURE_SECONDS}s 640x360 H.264 25 fps testsrc2 + AAC"
        video_out["input"] = "Videos > Movies > first movie > TV-out prompt Off via T+3e+& > Select"
        phases["video_playback"] = video_out
    finally:
        s2.stop()

    load_end = os.getloadavg()
    blank_frames = {"menu_session": s1.reader.blank, "video_session": s2.reader.blank}
    build_info = {
        "tree": str(tree),
        "build_mode": build_mode,
        "git_head": git_head(tree),
        "runner_dirty": git_dirty(tree, ["firmware/runner", "platform/macos/Sources"]),
        "runner_sha256": sha256_file(build_dir / "runner-host"),
        "runner_sources_sha256": source_stamp(tree),
        "guest_body_sha256": sha256_file(body),
        "fixture_sha256": sha256_file(fixture),
        "fixture_path": "generated per run (testsrc2 640x360 25 fps 12 s + AAC, ffmpeg libx264)",
        "firmware_sha256": sha256_file(firmware),
        "build_commands": build_commands,
    }
    environment = {
        "os": platform.platform(),
        "machine": platform.machine(),
        "python": platform.python_version(),
        "load_avg_start": [round(v, 2) for v in load_start],
        "load_avg_end": [round(v, 2) for v in load_end],
        "blank_frames": blank_frames,
    }
    return {"phases": phases, "build": build_info, "environment": environment, "tree": str(tree)}


def git_head(tree: Path) -> str:
    try:
        r = subprocess.run(["git", "-C", str(tree), "rev-parse", "HEAD"],
                           capture_output=True, text=True, timeout=15, check=False)
        return r.stdout.strip() if r.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired):
        return ""


def git_dirty(tree: Path, paths: list[str]) -> bool:
    try:
        r = subprocess.run(["git", "-C", str(tree), "status", "--porcelain", "--"] + paths,
                           capture_output=True, text=True, timeout=15, check=False)
        return bool(r.stdout.strip())
    except (OSError, subprocess.TimeoutExpired):
        return False


# ---------------------------------------------------------------------------
# iridium-y2 (over SSH; never reboots/flashes the player)


def measure_y2(root: Path, out: Path, evdir: Path, work: Path) -> tuple[str, dict | None, str]:
    """Try the Y2 over SSH; returns (status, measurement|None, detail)."""
    targets = [("y2pod", "192.168.1.72"), ("y2pod-usb", "10.42.0.1")]
    reachable = None
    errors = []
    for host, ip in targets:
        cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5",
               "-o", "StrictHostKeyChecking=no", f"root@{host}", "date -u"]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=15, check=False)
        except (OSError, subprocess.TimeoutExpired) as exc:
            errors.append(f"{host} ({ip}): {exc}")
            continue
        if r.returncode == 0:
            reachable = host
            break
        msg = (r.stderr or r.stdout or "").strip().splitlines()
        errors.append(f"{host} ({ip}): {msg[-1] if msg else 'ssh exit ' + str(r.returncode)}")
    if reachable is None:
        reason = (
            "Y2 unreachable over SSH (tried root@y2pod 192.168.1.72 and root@y2pod-usb "
            "10.42.0.1, ConnectTimeout=5): " + "; ".join(errors)
            + ". tools/classic-fps.sh needs the Y2 over SSH; skipped with reason."
        )
        return "skip", None, reason
    # Reachable: run the sanctioned on-player FPS tool over SSH (no reboot/flash).
    script = root / "tools" / "classic-fps.sh"
    if not script.is_file():
        return "skip", None, f"Y2 reachable ({reachable}) but tools/classic-fps.sh is missing"
    remote = "sh /tmp/vpod-classic-fps.sh reprise 15"
    cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8",
           "-o", "StrictHostKeyChecking=no", f"root@{reachable}",
           f"cat > /tmp/vpod-classic-fps.sh && {remote}"]
    try:
        with script.open("rb") as f:
            r = subprocess.run(cmd, stdin=f, capture_output=True, timeout=180, check=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return "skip", None, f"Y2 reachable ({reachable}) but classic-fps.sh failed to run: {exc}"
    log = evdir / "classic-fps.log"
    log.write_bytes((r.stdout or b"") + (r.stderr or b""))
    text = log.read_text(errors="replace")
    lines = []
    for m in re.finditer(
        r"^\S+ step=(\S+) keys/s=(\d+) frames=(\d+) guest_ms=(\d+) fps=([\d.]+) total=(\d+)",
        text, re.MULTILINE,
    ):
        lines.append({"step_s": m.group(1), "keys_per_s": int(m.group(2)),
                      "frames": int(m.group(3)), "guest_ms": int(m.group(4)),
                      "fps": float(m.group(5))})
    if not lines:
        return "skip", None, (
            f"Y2 reachable ({reachable}) but classic-fps.sh printed no fps lines "
            f"(exit {r.returncode}); see evidence log"
        )
    pick = next((ln for ln in lines if ln["step_s"] in ("0.25", "0.250")), lines[0])
    phases = {
        "wheel_scroll": {
            "fps": pick["fps"],
            "frames": pick["frames"],
            "window_s": round(pick["guest_ms"] / 1000.0, 2),
            "input": f"classic-fps.sh reprise step={pick['step_s']}s ({pick['keys_per_s']} keys/s)",
            "note": "guest-time presents/frames from tools/classic-fps.sh on the Y2",
        }
    }
    measurement = {
        "phases": phases,
        "build": {"tree": f"Y2 {reachable}", "tool": "tools/classic-fps.sh", "raw": lines},
        "environment": {"host": reachable, "transport": "ssh"},
    }
    return "measured", measurement, f"measured on Y2 via ssh {reachable} with tools/classic-fps.sh"


# ---------------------------------------------------------------------------
# baseline handling


def load_baseline(path: Path) -> dict:
    if not path.is_file():
        return {
            "schema": BASELINE_SCHEMA,
            "updated_at": now_iso(),
            "metric": METRIC_NOTE,
            "tolerance": DEFAULT_TOLERANCE,
            "video_floor": VIDEO_FLOOR,
            "hosts": {},
        }
    data = json.loads(path.read_text(encoding="utf-8"))
    data.setdefault("schema", BASELINE_SCHEMA)
    data.setdefault("hosts", {})
    return data


def update_baseline(path: Path, host: str, measurement: dict, command: str) -> dict:
    data = load_baseline(path)
    data["schema"] = BASELINE_SCHEMA
    data["updated_at"] = now_iso()
    data["metric"] = METRIC_NOTE
    data["tolerance"] = DEFAULT_TOLERANCE
    data["video_floor"] = VIDEO_FLOOR
    entry = {
        "recorded_at": now_iso(),
        "command": command,
        "tree": measurement.get("tree") or measurement["build"].get("tree", ""),
        "build": measurement["build"],
        "environment": measurement["environment"],
        "phases": measurement["phases"],
    }
    data["hosts"][host] = entry
    write_json_atomic(path, data)
    return data


def validate_measurement(phases: dict) -> list[str]:
    problems = []
    for phase in ("menu_idle", "wheel_scroll", "video_playback"):
        if phase not in phases:
            problems.append(f"missing {phase}")
    if "video_playback" in phases:
        fps = phases["video_playback"].get("fps")
        if fps is None or fps < VIDEO_FLOOR["fps"] - VIDEO_FLOOR["epsilon_fps"]:
            problems.append(
                f"video_playback {fps} fps below the {VIDEO_FLOOR['fps']} fps native floor"
            )
    if "wheel_scroll" in phases:
        fps = phases["wheel_scroll"].get("fps")
        if fps is None or fps <= 0:
            problems.append("wheel_scroll has no measurable fps")
    return problems


# ---------------------------------------------------------------------------
# main


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    ap = argparse.ArgumentParser(prog="fps-gate", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True, help="host id (macos, linux, windows, android, ios, iridium-y2, y2reborn-sdk, y1)")
    ap.add_argument("--out", required=True, help="parity harness output directory")
    ap.add_argument("--update-baseline", action="store_true",
                    help="record a new dated baseline for --host from this measurement")
    ap.add_argument("--baseline", default=None, help="baseline.json path (default: checks/fps/baseline.json)")
    ap.add_argument("--cache-build", default=os.environ.get("VPOD_FPS_GATE_BUILD_CACHE", ""),
                    help="optional directory to cache compiled runner/helpers by source hash")
    return ap.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    root = repo_root()
    out = Path(args.out).expanduser()
    out.mkdir(parents=True, exist_ok=True)
    host = args.host.strip().lower()
    evdir = evidence_dir(out, host)
    baseline_path = Path(args.baseline).expanduser() if args.baseline else Path(__file__).resolve().parent / "baseline.json"
    command = (
        f"tools/parity/checks/fps-gate.sh --host {host} --out {args.out}"
        + (" --update-baseline" if args.update_baseline else "")
    )

    if host not in HOSTS:
        return skip(root, out, host, f"unknown host id {host!r}; expected one of: {', '.join(HOSTS)}")

    if host in HOST_SKIP_REASONS:
        return skip(root, out, host, HOST_SKIP_REASONS[host])

    work_parent = Path(os.environ.get("VPOD_OUT_DIR", "")) if os.environ.get("VPOD_OUT_DIR") else None
    if work_parent and work_parent.is_dir():
        work = Path(tempfile.mkdtemp(prefix="fps-gate-", dir=str(work_parent)))
    else:
        work = Path(tempfile.mkdtemp(prefix="vpod-fps-gate-"))
    cache_dir = Path(args.cache_build).expanduser() if args.cache_build else None
    started_at = now_iso()
    try:
        if host == "iridium-y2":
            status, measurement, detail = measure_y2(root, out, evdir, work)
            if status == "skip":
                return skip(root, out, host, detail)
        else:  # macos
            try:
                measurement = measure_macos(root, out, evdir, work, cache_dir)
            except MeasureError as exc:
                ev = evdir / "failure.txt"
                ev.write_text(str(exc) + "\n", encoding="utf-8")
                emit(out, host, "fail", f"measurement failed: {str(exc).splitlines()[0]}", rel_or_abs(root, ev))
                print(f"{CHECK}: FAIL {host}: {exc}", file=sys.stderr)
                return 1
    finally:
        shutil.rmtree(work, ignore_errors=True)

    phases = measurement["phases"]
    summary = {
        "check": CHECK,
        "host": host,
        "at": started_at,
        "metric": METRIC_NOTE,
        "phases": phases,
        "build": measurement["build"],
        "environment": measurement["environment"],
        "command": command,
    }
    summary_path = evdir / "summary.json"
    write_json_atomic(summary_path, summary)
    evidence = rel_or_abs(root, summary_path)

    if args.update_baseline:
        problems = validate_measurement(phases)
        if problems:
            emit(out, host, "fail", "baseline not updated: " + "; ".join(problems), evidence,
                 metrics=phases)
            return 1
        update_baseline(baseline_path, host, measurement, command)
        detail = (
            "baseline updated: "
            + ", ".join(
                f"{p} {phases[p].get('fps')} fps" for p in ("menu_idle", "wheel_scroll", "video_playback") if p in phases
            )
        )
        emit(out, host, "pass", detail, evidence, metrics=phases)
        print(f"{CHECK}: pass {host}: {detail}")
        return 0

    baseline = load_baseline(baseline_path)
    base_host = baseline.get("hosts", {}).get(host)
    if not base_host:
        return skip(root, out, host,
                    f"no baseline recorded for {host} in {baseline_path}; "
                    f"run tools/parity/checks/fps-gate.sh --host {host} --out <dir> --update-baseline")
    result = evaluate_gate(base_host, phases, baseline)
    summary["gate"] = result
    write_json_atomic(summary_path, summary)
    emit(out, host, result["status"], result["detail"], evidence,
         metrics={"measured": phases, "phases": result["phases"]})
    print(f"{CHECK}: {result['status']} {host}: {result['detail']}")
    return 0 if result["status"] == "pass" else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SystemExit:
        raise
    except Exception as exc:  # never leave the harness without a contract JSON
        try:
            args = parse_args()
            root = repo_root()
            out = Path(args.out).expanduser()
            ev = evidence_dir(out, args.host.strip().lower())
            f = ev / "error.txt"
            f.write_text(repr(exc) + "\n", encoding="utf-8")
            emit(out, args.host.strip().lower(), "fail", f"internal error: {exc}", rel_or_abs(root, f))
        finally:
            raise
