#!/usr/bin/env python3
"""macOS emulated wheel/button input check: headless Classic runner + RepriseOS.

Boots the production Classic machine with RepriseOS on a scratch folder drive,
drives it through the runner's key byte interface (docs/PLATFORMS.md input
table) and verifies each input reached the guest, with captured PNG frames,
the runner's WHEEL_TRACE packet log and the guest's own screen:

  wheel        e/q detents move the menu selection (frames differ, selection
               bar row changes); T/& touch surface sets and clears the touch
               bit in packets the guest reads and a detent during touch
               scrolls; absolute @xx positions in a dense ~20 ms burst
               (15 x +2 wire counts, 12 raw counts) scroll one way and the
               reverse burst back; the hold switch blocks then releases the
               wheel.
  buttons      Select opens the Music menu and Songs list and plays a track;
               Menu walks back Songs list -> Music -> main menu (and is a
               no-op at the root); Play/Pause freezes and resumes the
               progress bar (top-bar icon changes); Next/Prev switch tracks
               (title region changes); V/N show and move the volume bar;
               holding Menu while pressing Play delivers a packet with both
               bits (0x18 mask) to the guest and pauses playback.

Every assertion is paired with a captured frame under <evdir>/frames/ and the
trace slice of the runner log.  Nothing here edits the tree or touches a real
player.  Result JSON follows the tools/parity check-module contract.
"""
from __future__ import annotations

import argparse
import datetime as _dt
import hashlib
import json
import math
import os
import select
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import traceback
import wave
from array import array
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import frames as fx  # noqa: E402

CHECK = "wheel-buttons"
HOST = "macos"
GUID = "000A270012345678"
BODY_REL = Path("firmware/guest/classic-2.0.5/reprise.bin")
FIRMWARE_REL = Path("firmware/.cache/classic/qemu/Firmware-38.9.0.5")

ROW_OF = {
    "wheel_e1": "wheel",
    "wheel_e2": "wheel",
    "wheel_q1": "wheel",
    "touch_down": "wheel",
    "touch_scroll": "wheel",
    "touch_lift": "wheel",
    "at_cw": "wheel",
    "at_ccw": "wheel",
    "hold_blocks_wheel": "wheel",
    "hold_release": "wheel",
    "select_language": "buttons",
    "menu_root": "buttons",
    "select_music": "buttons",
    "select_songs": "buttons",
    "select_play": "buttons",
    "play_pause": "buttons",
    "play_resume": "buttons",
    "next_track": "buttons",
    "prev_track": "buttons",
    "volume_up": "buttons",
    "volume_down": "buttons",
    "menu_back_songs": "buttons",
    "menu_back_music": "buttons",
    "menu_back_main": "buttons",
    "chord_menu_held_wheel": "buttons",
    "chord_menu_play": "buttons",
    "chord_play_effect": "buttons",
    "hold_switch": "buttons",
}


def now_iso() -> str:
    return (
        _dt.datetime.now(_dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def relpath(path, root: Path) -> str:
    try:
        return str(Path(path).resolve().relative_to(root.resolve()))
    except ValueError:
        return str(path)


class Reader(threading.Thread):
    """Read IPF1 frames and IPE1 events from the runner's FRAMES_FIFO."""

    def __init__(self, fifo: Path, t0: float):
        super().__init__(daemon=True)
        self.fifo = Path(fifo)
        self.t0 = t0
        self.stop = threading.Event()
        self.lock = threading.Lock()
        self.frames = 0
        self.latest = None
        self.latest_seq = 0
        self.latest_t = None
        self.events = []
        self.error = None

    def run(self):
        try:
            deadline = time.monotonic() + 120
            while not self.fifo.exists():
                if self.stop.is_set() or time.monotonic() > deadline:
                    return
                time.sleep(0.02)
            fd = -1
            while fd < 0 and not self.stop.is_set():
                try:
                    fd = os.open(str(self.fifo), os.O_RDONLY | os.O_NONBLOCK)
                except OSError:
                    time.sleep(0.02)
            if fd < 0:
                return
            buf = bytearray()
            pending = None
            while not self.stop.is_set():
                ready, _, _ = select.select([fd], [], [], 0.05)
                if ready:
                    try:
                        chunk = os.read(fd, 1 << 20)
                    except OSError:
                        chunk = b""
                    if chunk:
                        buf.extend(chunk)
                    else:
                        time.sleep(0.01)
                while True:
                    if pending is None:
                        if len(buf) < fx.HEADER:
                            break
                        magic, w, h, seq = struct.unpack_from("<IHHI", buf, 0)
                        if magic == fx.EVENT_MAGIC:
                            kind, value = struct.unpack_from("<H2xI", buf, 4)
                            del buf[: fx.HEADER]
                            with self.lock:
                                self.events.append((time.monotonic() - self.t0, kind, value))
                            continue
                        if magic != fx.FRAME_MAGIC or w != fx.W or h != fx.H:
                            raise RuntimeError(f"bad frame header magic={magic:#x} {w}x{h}")
                        pending = (seq, w * h * 2)
                        del buf[: fx.HEADER]
                    seq, plen = pending
                    if len(buf) < plen:
                        break
                    payload = bytes(buf[:plen])
                    del buf[:plen]
                    pending = None
                    with self.lock:
                        self.frames += 1
                        self.latest = payload
                        self.latest_seq = seq
                        self.latest_t = time.monotonic() - self.t0
        except Exception as exc:  # recorded for the report
            self.error = repr(exc)
        finally:
            try:
                os.close(fd)
            except Exception:
                pass

    def snap(self):
        with self.lock:
            return self.latest, self.latest_seq, self.latest_t, self.frames


class Session:
    """One headless runner process with frame reader and key writer."""

    def __init__(self, runner: Path, body: Path, drive: Path, firmware: Path,
                 work: Path, root: Path, port: Path, trace_path: Path):
        self.runner = runner
        self.body = body
        self.drive = drive
        self.firmware = firmware
        self.work = work
        self.root = root
        self.port = port
        self.fifo = work / "frames.fifo"
        self.log_path = work / "runner.log"
        if self.fifo.exists():
            self.fifo.unlink()
        (work / "data").mkdir(parents=True, exist_ok=True)
        env = dict(os.environ)
        env.update({
            "RUNNER_TMP": str(work) + "/",
            "FRAMES_FIFO": str(self.fifo),
            "AUDIO_OUT": "/dev/null",
            "HIBERNATE_ON_EOF": "0",
            "CLICKER": "0",
            "VPOD_MACHINE": "classic",
            "VPOD_CLASSIC_RAM_MB": "96",
            "VPOD_ROOT": str(root),
            "VPOD_DATA_DIR": str(work / "data"),
            "VPOD_DISK": str(drive),
            "VDISK": str(drive),
            "VDISK_SECTOR_SIZE": "4096",
            "VDISK_FIRMWARE": str(firmware),
            "VDISK_SIZE_MB": "512",
            "VDISK_FREE_MB": "256",
            "VDISK_READONLY": "1",
            "PODIUM_MEDIA": str(drive),
            "PODIUM_GUID": GUID,
            "PODIUM_USB_CABLE": "0",
            "VPOD_USB_VBUS": "0",
            "VPOD_EMU_MODE": "performance",
            "VPOD_VPU": "0",
            "KEY_LOG": "1",
            "WHEEL_TRACE": "1",
            "PATH": "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + env.get("PATH", ""),
        })
        self.logf = open(self.log_path, "wb")
        self.t0 = time.monotonic()
        self.proc = subprocess.Popen(
            [str(runner), str(body)], cwd=str(root), env=env,
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=self.logf,
        )
        self.reader = Reader(self.fifo, self.t0)
        self.reader.start()
        self.trace_path = trace_path

    def alive(self) -> bool:
        return self.proc.poll() is None

    def send(self, data):
        if isinstance(data, str):
            data = data.encode("latin-1")
        try:
            self.proc.stdin.write(data)
            self.proc.stdin.flush()
            return True
        except (BrokenPipeError, OSError):
            return False

    def press(self, ch: str, hold: float = 0.16):
        rel = {"M": "m", "B": "b", "F": "f", "P": "p"}.get(ch)
        if ch == "\n":
            self.send(b"\n")
            time.sleep(0.28)
            self.send(b"\x00")
        elif rel:
            self.send(ch)
            time.sleep(hold)
            self.send(rel)
        else:
            self.send(ch)

    def latest(self):
        return self.reader.snap()[0]

    def frame_count(self) -> int:
        return self.reader.snap()[3]

    def latest_seq(self) -> int:
        return self.reader.snap()[1]

    def settle(self, quiet: float = 0.5, max_wait: float = 4.0):
        end = time.monotonic() + max_wait
        _, _, _, last_n = self.reader.snap()
        stable_since = time.monotonic()
        while time.monotonic() < end:
            _, _, _, n = self.reader.snap()
            if n != last_n:
                last_n = n
                stable_since = time.monotonic()
            elif time.monotonic() - stable_since >= quiet:
                break
            time.sleep(0.04)
        return self.reader.snap()[0]

    def wait_new_frame(self, before_n: int, timeout: float = 3.0) -> bool:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.frame_count() > before_n:
                return True
            if not self.alive():
                return False
            time.sleep(0.03)
        return self.frame_count() > before_n

    def log_size(self) -> int:
        try:
            return self.log_path.stat().st_size
        except OSError:
            return 0

    def trace_between(self, start: int, end: int) -> dict:
        size = self.log_size()
        end = min(end, size)
        lo = max(0, start - 1)
        if end <= lo:
            return fx.parse_trace("")
        with self.log_path.open("rb") as f:
            f.seek(lo)
            chunk = f.read(end - lo)
        if start > 0:
            if b"\n" in chunk:
                chunk = chunk.split(b"\n", 1)[1]
            else:
                chunk = b""
        if end < size:
            idx = chunk.rfind(b"\n")
            chunk = chunk[: idx + 1] if idx >= 0 else b""
        return fx.parse_trace(chunk.decode("utf-8", "replace"))

    def blank(self) -> bool:
        blank = False
        for _, kind, value in self.reader.events:
            if kind == 3:  # FRAMEOUT_EVENT_BACKLIGHT
                blank = value == 0
        return blank

    def wake(self, log):
        """A parked/blanked guest: wake with a wheel step, never judge a button
        that lands on the display-blank park (VPOD-28 caveat)."""
        if not self.blank():
            return False
        before_n = self.frame_count()
        self.send("e")
        self.wait_new_frame(before_n, 4.0)
        time.sleep(0.35)
        log.append(f"woke blanked guest with wheel step at {time.monotonic() - self.t0:.1f}s")
        return True

    def close(self):
        try:
            self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.terminate()
            self.proc.wait(timeout=5)
        except Exception:
            try:
                self.proc.kill()
                self.proc.wait(timeout=3)
            except Exception:
                pass
        self.reader.stop.set()
        try:
            self.logf.close()
        except Exception:
            pass


def make_wav(path: Path, freq: float, seconds: float = 15.0, rate: int = 22050):
    """A small tonal WAV track; the guest names the row from its short name."""
    path.parent.mkdir(parents=True, exist_ok=True)
    n = int(rate * seconds)
    samples = array("h", (int(8000 * math.sin(2 * math.pi * freq * i / rate)) for i in range(n)))
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(samples.tobytes())


def build_runner(port: Path, root: Path, work: Path, log) -> Path | None:
    src = port / "firmware" / "runner"
    if not (src / "main.c").is_file():
        src = root / "firmware" / "runner"
    if not (src / "main.c").is_file():
        log.append("runner sources not found under port or repo firmware/runner")
        return None
    out = work / "runner-host"
    out.parent.mkdir(parents=True, exist_ok=True)
    uname = os.uname().sysname
    cc_flags = []
    cc_libs = []
    bridge = "usb_bridge.c"
    if uname == "Darwin":
        cc_flags = ["-DVPOD_HOST_AUDIOTOOLBOX", "-mmacosx-version-min=13.0"]
        cc_libs = ["-framework", "AudioToolbox"]
        bridge = "usb_bridge_stub.c"
    cc = os.environ.get("CC", "cc")
    files = [
        "acc.c", "armemu.c", "cable.c", "cpu.c", "dev_arc.c", "dev_backlight.c",
        "dev_bcm.c", "dev_dma.c", "dev_dwc2.c", "dev_gpio.c", "dev_i2c.c",
        "dev_i2s.c", "dev_ide.c", "dev_soc.c", "dev_usb.c", "disk_extent.c",
        "dock.c", "dram_backing.c", "frameout.c", "hle.c", "hostprof.c",
        "image_patch.c", "interp.c", "jit.c", "jobs.c", "machine.c", "main.c",
        "media.c", "privtrap.c", "pv.c", "rb_root.c", "s5l8702.c", "alac.c", "uartc.c",
        bridge, "usb_bridge_dwc2.c", "usb_classic.c", "usb_role.c", "vcpu.c",
        "vdisk.c", "video.c", "vpu.c",
    ]
    cmd = [cc, "-O3", "-g", "-std=gnu99", "-D_FILE_OFFSET_BITS=64", *cc_flags, "-I."] + files + ["-lpthread", "-lm", *cc_libs, "-o", str(out)]
    log.append(f"building runner: {cc} in {src}")
    with (work / "runner-build.log").open("wb") as bf:
        rc = subprocess.run(cmd, cwd=str(src), stdout=bf, stderr=subprocess.STDOUT).returncode
    if rc != 0 or not out.is_file():
        log.append(f"runner build failed (exit {rc}); see {work / 'runner-build.log'}")
        return None
    return out


def prepare_drive(port: Path, work: Path, log) -> tuple[Path | None, str]:
    ctl = port / "platform" / "macos" / "vpod-drive-ctl"
    if not ctl.is_file():
        return None, f"macOS host tool missing: {ctl}"
    drive = work / "drive"
    if drive.exists():
        shutil.rmtree(drive)
    drive.mkdir(parents=True)
    (drive / ".vpod-folder-drive").touch()
    env = dict(os.environ)
    env.update({
        "VPOD_ROOT": str(port),
        "VPOD_DATA_DIR": str(work / "data"),
        "VPOD_DISK": str(drive),
        "VPOD_DRIVE_MODE": "folder",
        "PATH": "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + env.get("PATH", ""),
    })
    media = work / "media"
    if media.exists():
        shutil.rmtree(media)
    make_wav(media / "wheel-one.wav", 440.0)
    make_wav(media / "wheel-two.wav", 660.0)
    with (work / "drive-setup.log").open("wb") as sf:
        r1 = subprocess.run([sys.executable, str(ctl), "init", str(drive)], env=env, stdout=sf, stderr=subprocess.STDOUT)
        r2 = subprocess.run([sys.executable, str(ctl), "sync", str(drive), "--music", str(media)], env=env, stdout=sf, stderr=subprocess.STDOUT)
    if r1.returncode != 0 or r2.returncode != 0:
        log.append(f"vpod-drive-ctl init/sync failed (init {r1.returncode}, sync {r2.returncode}); see {work / 'drive-setup.log'}")
        return None, "vpod-drive-ctl init/sync failed (see drive-setup.log)"
    if not (drive / "Reprise" / "Firmware" / "reprise.bin").is_file():
        return None, "folder drive has no RepriseOS body after vpod-drive-ctl init"
    if not (drive / "iPod_Control" / "iTunes" / "iTunesDB").is_file():
        return None, "folder drive has no iTunesDB after vpod-drive-ctl sync --music"
    return drive, ""


class Checks:
    def __init__(self):
        self.items = []

    def add(self, name: str, ok: bool, detail: str, frames=None, trace: str = ""):
        self.items.append({
            "name": name,
            "row": ROW_OF.get(name, "wheel"),
            "ok": bool(ok),
            "detail": detail,
            "frames": list(frames or []),
            "trace": trace,
        })
        mark = "ok  " if ok else "FAIL"
        print(f"[{mark}] {name}: {detail}", flush=True)
        return ok

    def failed(self):
        return [c for c in self.items if not c["ok"]]


def run_check(root: Path, out: Path, evdir: Path, log_lines) -> int:
    port = Path(os.environ.get("VPOD_MACOS_PORT", str(Path.home() / "Documents/GitHub/vpod-port")))
    work = Path(os.environ.get("VPOD_OUT_DIR", "/tmp/VPOD-52-wheel-buttons")) / "run"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    frames_dir = evdir / "frames"
    if frames_dir.exists():
        shutil.rmtree(frames_dir)
    frames_dir.mkdir(parents=True)

    def skip(reason: str) -> int:
        rows = {rid: {"status": "skip", "detail": reason, "evidence": relpath(evdir, root)} for rid in ("wheel", "buttons")}
        return finish(root, out, evdir, "skip", reason, rows, [], log_lines, extra={"skip_reason": reason})

    if not (port / "platform" / "macos" / "vpod-drive-ctl").is_file():
        return skip(f"macOS host worktree not found at {port} (set VPOD_MACOS_PORT); it carries vpod-drive-ctl, podium-library and the runner sources")
    body = root / BODY_REL
    if not body.is_file():
        body = port / BODY_REL
    if not body.is_file():
        return skip(f"RepriseOS guest body missing ({root / BODY_REL})")
    firmware = None
    for cand in (port / FIRMWARE_REL, root / FIRMWARE_REL,
                 port / "platform" / "macos" / ".build" / "staged-firmware" / "Firmware-38.9.0.5"):
        if cand.is_file():
            firmware = cand
            break
    if firmware is None:
        return skip("Classic firmware partition image Firmware-38.9.0.5 not found under the macOS worktree or the repo cache")

    no_build = os.environ.get("VPOD_PARITY_NO_BUILD", "0") == "1"
    runner = Path(os.environ["VPOD_WHEEL_BUTTONS_RUNNER"]) if os.environ.get("VPOD_WHEEL_BUTTONS_RUNNER") else None
    if runner is not None and not runner.is_file():
        runner = None
    if runner is None:
        prebuilt = port / "platform" / "macos" / ".build" / "runner-host"
        if no_build:
            if prebuilt.is_file():
                runner = prebuilt
            else:
                return skip("VPOD_PARITY_NO_BUILD=1 and no prebuilt runner-host in the macOS worktree")
        else:
            runner = build_runner(port, root, work, log_lines)
            if runner is None:
                return skip("headless Classic runner build failed; see runner-build.log in the check output dir")
    runner_sha = sha256(runner)
    log_lines.append(f"runner: {runner} sha256 {runner_sha}")

    drive, reason = prepare_drive(port, work, log_lines)
    if drive is None:
        return skip(reason)

    trace_path = evdir / "trace.txt"
    sess = Session(runner, body, drive, firmware, work, root, port, trace_path)
    checks = Checks()
    wakes = []

    def wake():
        if sess.wake(wakes):
            return True
        return False

    def snap(name: str, payload=None):
        p = sess.latest() if payload is None else payload
        if p is not None:
            fx.write_png(frames_dir / name, p)
        return p

    def capture(fn, name: str | None = None, quiet: float = 0.5, max_wait: float = 4.0, min_wait: float = 0.12):
        before_n = sess.frame_count()
        mark = sess.log_size()
        fn()
        t0 = time.monotonic()
        while time.monotonic() - t0 < max_wait:
            if sess.frame_count() > before_n and time.monotonic() - t0 >= min_wait:
                break
            if not sess.alive():
                break
            time.sleep(0.03)
        p = sess.settle(quiet=quiet, max_wait=max_wait)
        mark2 = sess.log_size()
        if name and p is not None:
            snap(name, p)
        return p, sess.trace_between(mark, mark2), mark, mark2

    def latest_png(name: str):
        p = sess.latest()
        if p is not None:
            snap(name, p)
        return p

    def trace_text(trace: dict, limit: int = 12) -> str:
        lines = trace.get("lines", [])
        return "\n".join(lines[:limit])

    def key_line(trace: dict) -> str:
        keys = ",".join(trace.get("keys", []))
        return f"keys[{keys}]" if keys else "keys[]"

    try:
        if not sess.reader.fifo.exists():
            # give the runner a moment to create the fifo and boot
            pass
        boot_ok = False
        deadline = time.monotonic() + float(os.environ.get("VPOD_WHEEL_BUTTONS_BOOT_TIMEOUT", "120"))
        while time.monotonic() < deadline:
            if sess.latest() is not None:
                boot_ok = True
                break
            if not sess.alive():
                break
            time.sleep(0.05)
        if not boot_ok:
            tail = "\n".join(sess.log_path.read_text(errors="replace").splitlines()[-30:])
            log_lines.append("runner log tail:\n" + tail)
            checks.add("boot", False, "no guest frame within boot timeout (runner log tail in runner.log)", trace=tail[:2000])
            return finish(root, out, evdir, "fail", "headless Classic runner produced no guest frame", fail_rows(checks), checks.items, log_lines)
        boot_s = time.monotonic() - sess.t0
        log_lines.append(f"first guest frame after {boot_s:.1f}s")
        time.sleep(0.4)
        p = sess.settle(quiet=0.6, max_wait=8.0)
        for _ in range(3):
            if p is not None and fx.distinct_colors(p) >= 8 and fx.highlight_row(p) is not None:
                break
            time.sleep(0.8)
            p = sess.settle(quiet=0.5, max_wait=3.0)
        snap("01-language.png", p)
        boot_row = fx.highlight_row(p)
        log_lines.append(f"boot UI: colors={fx.distinct_colors(p)} highlight_row={boot_row}")

        # ---- Select on the first-run Language list -------------------------
        wake()
        before = p
        p_sel, tr, _, _ = capture(lambda: sess.press("\n"), "02-after-select.png")
        ok = (
            fx.diff_pixels(before, p_sel) > 3000
            and fx.read_has_button(tr, "select", True)
            and fx.highlight_row(p_sel) is not None
        )
        checks.add(
            "select_language", ok,
            f"Select opened the menu: diff {fx.diff_pixels(before, p_sel)} px, highlight row {fx.highlight_row(before)}->{fx.highlight_row(p_sel)}, guest read Select packet; {key_line(tr)}",
            ["01-language.png", "02-after-select.png"], trace_text(tr),
        )

        # ---- Menu to the main-menu root (Menu on the root is a no-op) -----
        prev = p_sel
        menu_steps = []
        menu_trace = fx.parse_trace("")
        for _ in range(4):
            wake()
            m_mark = sess.log_size()
            p_m, tr_m, _, _ = capture(lambda: sess.press("M"), None, quiet=0.5, max_wait=2.5)
            menu_trace = merge_trace(menu_trace, tr_m)
            d = fx.diff_pixels(prev, p_m)
            menu_steps.append(d)
            prev = p_m
            if d < 200:
                break
        p_main = snap("03-main.png", prev)
        ok = (
            len(menu_steps) >= 1 and menu_steps[-1] < 200
            and fx.highlight_row(p_main) == 0
            and fx.read_has_button(menu_trace, "menu", True)
        )
        checks.add(
            "menu_root", ok,
            f"Menu walked to the main-menu root (step diffs {menu_steps}; root Menu no-op), highlight row {fx.highlight_row(p_main)}; guest read Menu packets",
            ["03-main.png"], trace_text(menu_trace),
        )
        if not ok:
            return finish(root, out, evdir, "fail", "could not reach the main menu root", fail_rows(checks), checks.items, log_lines)

        # ---- Wheel e / q move the selection --------------------------------
        row0 = fx.highlight_row(p_main)
        wake()
        p_e1, tr_e1, _, _ = capture(lambda: sess.send("e"), "05-wheel-e1.png")
        row1 = fx.highlight_row(p_e1)
        touch_reads = fx.read_touch_packets(tr_e1)
        ok = (
            row1 is not None and row0 is not None and row1 > row0
            and fx.diff_pixels(p_main, p_e1) > 1000
            and "e" in tr_e1["keys"] and len(touch_reads) >= 3
            and fx.pkt_pos(touch_reads[-1]) != fx.pkt_pos(touch_reads[0])
            and fx.pkt_pos(touch_reads[-1]) > fx.pkt_pos(touch_reads[0])
        )
        checks.add(
            "wheel_e1", ok,
            f"wheel 'e' moved selection row {row0}->{row1}, frame diff {fx.diff_pixels(p_main, p_e1)} px, guest read {len(touch_reads)} ring packets pos {fx.pkt_pos(touch_reads[0]) if touch_reads else '-'}->{fx.pkt_pos(touch_reads[-1]) if touch_reads else '-'}",
            ["03-main.png", "05-wheel-e1.png"], trace_text(tr_e1),
        )
        wake()
        p_e2, tr_e2, _, _ = capture(lambda: sess.send("e"), "06-wheel-e2.png")
        row2 = fx.highlight_row(p_e2)
        touch_reads2 = fx.read_touch_packets(tr_e2)
        ok = (
            row2 is not None and row1 is not None and row2 > row1
            and fx.diff_pixels(p_e1, p_e2) > 1000
            and "e" in tr_e2["keys"] and len(touch_reads2) >= 3
            and fx.pkt_pos(touch_reads2[-1]) > fx.pkt_pos(touch_reads2[0])
        )
        checks.add(
            "wheel_e2", ok,
            f"second wheel 'e' moved selection row {row1}->{row2}, frame diff {fx.diff_pixels(p_e1, p_e2)} px, guest read {len(touch_reads2)} ring packets",
            ["06-wheel-e2.png"], trace_text(tr_e2),
        )
        wake()
        p_q1, tr_q1, _, _ = capture(lambda: sess.send("q"), "07-wheel-q1.png")
        row3 = fx.highlight_row(p_q1)
        touch_readsq = fx.read_touch_packets(tr_q1)
        ok = (
            row3 is not None and row2 is not None and row3 < row2
            and fx.diff_pixels(p_e2, p_q1) > 1000
            and "q" in tr_q1["keys"] and len(touch_readsq) >= 3
            and fx.pkt_pos(touch_readsq[-1]) < fx.pkt_pos(touch_readsq[0])
        )
        checks.add(
            "wheel_q1", ok,
            f"wheel 'q' moved selection row {row2}->{row3}, frame diff {fx.diff_pixels(p_e2, p_q1)} px, guest read {len(touch_readsq)} ring packets pos {fx.pkt_pos(touch_readsq[0]) if touch_readsq else '-'}->{fx.pkt_pos(touch_readsq[-1]) if touch_readsq else '-'}",
            ["07-wheel-q1.png"], trace_text(tr_q1),
        )

        # ---- return to row 0 ------------------------------------------------
        for _ in range(12):
            cur = fx.highlight_row(sess.latest())
            if cur == 0:
                break
            wake()
            before_n = sess.frame_count()
            sess.send("q")
            sess.wait_new_frame(before_n, 2.0)
            sess.settle(quiet=0.35, max_wait=1.5)
        p_row0 = snap("08-row0.png")
        if fx.highlight_row(p_row0) != 0:
            checks.add("select_music", False, f"could not return to main-menu row 0 (row {fx.highlight_row(p_row0)})", ["08-row0.png"])
            return finish(root, out, evdir, "fail", "navigation to main-menu row 0 failed", fail_rows(checks), checks.items, log_lines)

        # ---- Select opens Music --------------------------------------------
        wake()
        p_music, tr_music, _, _ = capture(lambda: sess.press("\n"), "09-music.png")
        ok = (
            fx.diff_pixels(p_row0, p_music) > 3000
            and fx.read_has_button(tr_music, "select", True)
            and fx.highlight_row(p_music) == 0
        )
        checks.add(
            "select_music", ok,
            f"Select opened Music: diff {fx.diff_pixels(p_row0, p_music)} px, highlight row {fx.highlight_row(p_music)}, guest read Select packet; {key_line(tr_music)}",
            ["08-row0.png", "09-music.png"], trace_text(tr_music),
        )

        # ---- wheel to Songs (row 7) and open the list ----------------------
        reached = False
        steps = 0
        for _ in range(14):
            r = fx.highlight_row(sess.latest())
            if r == 7:
                reached = True
                break
            if r is None:
                break
            wake()
            before_n = sess.frame_count()
            sess.send("e")
            sess.wait_new_frame(before_n, 2.0)
            sess.settle(quiet=0.35, max_wait=1.5)
            steps += 1
        p_songs_row = snap("10-songs-row.png")
        if not reached or fx.highlight_row(p_songs_row) != 7:
            checks.add("select_songs", False, f"could not wheel to Songs row 7 (row {fx.highlight_row(p_songs_row)} after {steps} steps)", ["10-songs-row.png"])
            return finish(root, out, evdir, "fail", "could not select the Songs row", fail_rows(checks), checks.items, log_lines)
        wake()
        p_songs, tr_songs, _, _ = capture(lambda: sess.press("\n"), "11-songs-list.png")
        ok = (
            fx.diff_pixels(p_songs_row, p_songs) > 3000
            and fx.read_has_button(tr_songs, "select", True)
        )
        checks.add(
            "select_songs", ok,
            f"wheeled to Songs row 7 in {steps} detents and Select opened the Songs list: diff {fx.diff_pixels(p_songs_row, p_songs)} px, guest read Select packet",
            ["10-songs-row.png", "11-songs-list.png"], trace_text(tr_songs),
        )

        # ---- Select the first song -> Now Playing ---------------------------
        wake()
        before_n = sess.frame_count()
        mark_play = sess.log_size()
        sess.press("\n")
        sess.wait_new_frame(before_n, 5.0)
        time.sleep(1.0)
        p_np = latest_png("12-nowplaying.png")
        tr_play = sess.trace_between(mark_play, sess.log_size())
        time.sleep(1.2)
        p_np2 = latest_png("12b-nowplaying.png")
        advancing = fx.diff_pixels(p_np, p_np2)
        ok = (
            fx.diff_pixels(p_songs, p_np) > 15000
            and advancing > 100
            and fx.read_has_button(tr_play, "select", True)
        )
        checks.add(
            "select_play", ok,
            f"Select on the first song opened Now Playing (diff {fx.diff_pixels(p_songs, p_np)} px) and playback advances (progress diff {advancing} px over 1.2 s), guest read Select packet",
            ["11-songs-list.png", "12-nowplaying.png", "12b-nowplaying.png"], trace_text(tr_play),
        )

        # ---- Play/Pause -----------------------------------------------------
        wake()
        p_paused, tr_pause, _, _ = capture(lambda: sess.press("P"), "13-paused.png", quiet=0.25, max_wait=1.6)
        top_p = fx.topbar_diff(p_np2, p_paused)
        time.sleep(1.2)
        p_paused2 = latest_png("13b-paused.png")
        frozen = fx.diff_pixels(p_paused, p_paused2)
        ok = (
            (top_p > 20 or fx.diff_pixels(p_np2, p_paused) > 100)
            and frozen < 30
            and fx.read_has_button(tr_pause, "play", True)
            and fx.read_has_button(tr_pause, "play", False)
        )
        checks.add(
            "play_pause", ok,
            f"Play/Pause paused playback: top-bar icon diff {top_p} px, progress frozen (diff {frozen} px over 1.2 s), guest read Play press+release packets; {key_line(tr_pause)}",
            ["12b-nowplaying.png", "13-paused.png", "13b-paused.png"], trace_text(tr_pause),
        )
        wake()
        p_play, tr_resume, _, _ = capture(lambda: sess.press("P"), "14-playing.png", quiet=0.25, max_wait=1.6)
        top_r = fx.topbar_diff(p_paused2, p_play)
        time.sleep(1.2)
        p_play2 = latest_png("14b-playing.png")
        advancing2 = fx.diff_pixels(p_play, p_play2)
        ok = (
            (top_r > 20 or fx.diff_pixels(p_paused2, p_play) > 100)
            and advancing2 > 100
            and fx.read_has_button(tr_resume, "play", True)
        )
        checks.add(
            "play_resume", ok,
            f"Play/Pause resumed playback: top-bar icon diff {top_r} px, progress advances (diff {advancing2} px over 1.2 s), guest read Play packet",
            ["14-playing.png", "14b-playing.png"], trace_text(tr_resume),
        )

        # ---- Next / Prev ----------------------------------------------------
        wake()
        p_next, tr_next, _, _ = capture(lambda: sess.press("F"), "15-next.png", quiet=0.35, max_wait=1.8)
        title_n = fx.title_diff(p_play2, p_next)
        ok = (
            title_n > 80 and fx.diff_pixels(p_play2, p_next) > 300
            and fx.read_has_button(tr_next, "next", True)
        )
        checks.add(
            "next_track", ok,
            f"Next switched track: title region diff {title_n} px (full {fx.diff_pixels(p_play2, p_next)} px), guest read Next press packet; {key_line(tr_next)}",
            ["14b-playing.png", "15-next.png"], trace_text(tr_next),
        )
        wake()
        p_prev, tr_prev, _, _ = capture(lambda: sess.press("B"), "16-prev.png", quiet=0.35, max_wait=1.8)
        title_p = fx.title_diff(p_next, p_prev)
        used_prev = p_prev
        tr_prev_all = tr_prev
        if not (title_p > 80 and fx.read_has_button(tr_prev, "prev", True)):
            wake()
            p_prev, tr_prev2, _, _ = capture(lambda: sess.press("B"), "16b-prev.png", quiet=0.35, max_wait=1.8)
            title_p = fx.title_diff(p_next, p_prev)
            used_prev = p_prev
            tr_prev_all = merge_trace(tr_prev, tr_prev2)
        ok = (
            title_p > 80 and fx.diff_pixels(p_next, used_prev) > 300
            and fx.read_has_button(tr_prev_all, "prev", True)
        )
        checks.add(
            "prev_track", ok,
            f"Prev switched back to the previous track: title region diff {title_p} px (full {fx.diff_pixels(p_next, used_prev)} px), guest read Prev press packet; {key_line(tr_prev_all)}",
            ["15-next.png", "16-prev.png"], trace_text(tr_prev_all),
        )

        # ---- Volume V / N ---------------------------------------------------
        wake()
        p_vol0 = latest_png("17-before-vol.png")
        fill0 = fx.vol_bar_fill(p_vol0)
        p_vol1, tr_vol1, _, _ = capture(lambda: sess.press("V", hold=0.10), "18-vol-up.png", quiet=0.3, max_wait=1.6)
        fill1 = fx.vol_bar_fill(p_vol1)
        bdiff1 = fx.bottom_diff(p_vol0, p_vol1)
        ok = bdiff1 > 1000 and fill1 > 1000 and fill1 > fill0 + 1000
        checks.add(
            "volume_up", ok,
            f"V raised volume: volume bar appeared (bottom diff {bdiff1} px, bar fill {fill0}->{fill1} px)",
            ["17-before-vol.png", "18-vol-up.png"], trace_text(tr_vol1),
        )
        p_vol2, tr_vol2, _, _ = capture(lambda: sess.press("N", hold=0.10), "19-vol-down.png", quiet=0.3, max_wait=1.6)
        fill2 = fx.vol_bar_fill(p_vol2)
        bdiff2 = fx.bottom_diff(p_vol1, p_vol2)
        ok = bdiff2 > 100 and fill2 > 1000 and fill2 < fill1
        checks.add(
            "volume_down", ok,
            f"N lowered volume: volume bar shrank (bottom diff {bdiff2} px, bar fill {fill1}->{fill2} px)",
            ["18-vol-up.png", "19-vol-down.png"], trace_text(tr_vol2),
        )

        # ---- Menu back: Now Playing -> Songs -> Music -> main ---------------
        wake()
        p_b1, tr_b1, _, _ = capture(lambda: sess.press("M"), "20-songs-list.png", quiet=0.4, max_wait=2.0)
        ok = fx.diff_pixels(p_vol2, p_b1) > 10000 and fx.read_has_button(tr_b1, "menu", True)
        checks.add(
            "menu_back_songs", ok,
            f"Menu left Now Playing for the Songs list: diff {fx.diff_pixels(p_vol2, p_b1)} px, guest read Menu press packet; {key_line(tr_b1)}",
            ["19-vol-down.png", "20-songs-list.png"], trace_text(tr_b1),
        )
        wake()
        p_b2, tr_b2, _, _ = capture(lambda: sess.press("M"), "21-music.png", quiet=0.4, max_wait=2.0)
        row_music = fx.highlight_row(p_b2)
        ok = (
            fx.diff_pixels(p_b1, p_b2) > 5000 and row_music == 7
            and fx.read_has_button(tr_b2, "menu", True)
        )
        checks.add(
            "menu_back_music", ok,
            f"Menu returned to the Music menu with Songs row selected: diff {fx.diff_pixels(p_b1, p_b2)} px, highlight row {row_music}, guest read Menu packet",
            ["20-songs-list.png", "21-music.png"], trace_text(tr_b2),
        )
        wake()
        p_b3, tr_b3, _, _ = capture(lambda: sess.press("M"), "22-main.png", quiet=0.4, max_wait=2.0)
        row_main = fx.highlight_row(p_b3)
        ok = (
            fx.diff_pixels(p_b2, p_b3) > 2000 and row_main == 0
            and fx.read_has_button(tr_b3, "menu", True)
        )
        checks.add(
            "menu_back_main", ok,
            f"Menu returned to the main menu: diff {fx.diff_pixels(p_b2, p_b3)} px, highlight row {row_main}, guest read Menu packet",
            ["21-music.png", "22-main.png"], trace_text(tr_b3),
        )

        # ---- Multi-button hold/chord: Menu held + wheel + Play --------------
        wake()
        p_ch0 = latest_png("23-before-chord.png")
        chord_mark = sess.log_size()
        sess.send("M")
        time.sleep(0.25)
        latest_png("23b-menu-held.png")
        p_che, tr_che, _, _ = capture(lambda: sess.send("e"), "23c-menu-held-e.png", quiet=0.4, max_wait=2.2)
        row_che = fx.highlight_row(p_che)
        menu_ring = fx.read_touch_packets(tr_che)
        menu_held_read = any("menu" in fx.pkt_buttons(p) for p in tr_che["reads"])
        ok = (
            row_che is not None and row_che > 0
            and "e" in tr_che["keys"] and len(menu_ring) >= 3
            and menu_held_read
        )
        checks.add(
            "chord_menu_held_wheel", ok,
            f"Menu held while the wheel turns: selection row 0->{row_che}, frame diff {fx.diff_pixels(p_ch0, p_che)} px, guest read {len(menu_ring)} ring packets with Menu bit set",
            ["23-before-chord.png", "23c-menu-held-e.png"], trace_text(tr_che),
        )
        p_chp_mark = sess.log_size()
        sess.send("P")
        time.sleep(0.4)
        latest_png("23d-chord-held.png")
        tr_chp = sess.trace_between(p_chp_mark, sess.log_size())
        chord_pkt = fx.read_has_chord(tr_chp, {"menu", "play"})
        ok = bool(chord_pkt)
        checks.add(
            "chord_menu_play", ok,
            f"Menu held + Play pressed: guest read a packet with both bits (mask 0x18, packet 0x{chord_pkt:08x})" if chord_pkt
            else f"guest did not read a Menu+Play packet; reads {[hex(p) for p in tr_chp['reads'][:6]]}",
            ["23d-chord-held.png"], trace_text(tr_chp),
        )
        sess.send("p")
        time.sleep(0.15)
        sess.send("m")
        time.sleep(1.5)
        p_ch1 = latest_png("24-chord-released.png")
        time.sleep(0.9)
        p_ch2 = latest_png("24b-chord-released.png")
        tr_chord = sess.trace_between(chord_mark, sess.log_size())
        audio_stopped = any("playback stopped" in line for line in tr_chord["audio"])

        # ---- back to row 0 for the touch / @xx checks -----------------------
        for _ in range(12):
            cur = fx.highlight_row(sess.latest())
            if cur == 0:
                break
            wake()
            before_n = sess.frame_count()
            sess.send("q")
            sess.wait_new_frame(before_n, 2.0)
            sess.settle(quiet=0.35, max_wait=1.5)
        p_t0 = snap("25-before-touch.png")
        row_t0 = fx.highlight_row(p_t0)
        top_c = max(fx.topbar_diff(p_ch0, p_ch1), fx.topbar_diff(p_ch0, p_ch2), fx.topbar_diff(p_ch0, p_t0))
        ok = top_c > 20 or audio_stopped
        checks.add(
            "chord_play_effect", ok,
            f"Play in the chord registered: status-bar play/pause icon diff {top_c} px (after the next UI repaint), audio stop logged={audio_stopped}",
            ["23-before-chord.png", "24-chord-released.png", "25-before-touch.png"], trace_text(tr_chord),
        )

        # ---- Touch surface T / & --------------------------------------------
        wake()
        t_mark = sess.log_size()
        sess.send("T")
        time.sleep(0.35)
        latest_png("26-touch-down.png")
        tr_t = sess.trace_between(t_mark, sess.log_size())
        t_reads = fx.read_touch_packets(tr_t)
        ok = len(t_reads) >= 1 and any(not fx.pkt_buttons(p) for p in t_reads)
        checks.add(
            "touch_down", ok,
            f"T touch-down reached the guest: read {len(t_reads)} touch packet(s) ({', '.join(hex(p) for p in t_reads[:3])})",
            ["26-touch-down.png"], trace_text(tr_t),
        )
        p_te, tr_te, _, _ = capture(lambda: sess.send("Te"), "27-touch-e.png", quiet=0.4, max_wait=2.2)
        row_te = fx.highlight_row(p_te)
        te_reads = fx.read_touch_packets(tr_te)
        ok = (
            row_te is not None and row_t0 is not None and row_te > row_t0
            and "e" in tr_te["keys"] and len(te_reads) >= 4
            and len({fx.pkt_pos(p) for p in te_reads}) >= 3
        )
        checks.add(
            "touch_scroll", ok,
            f"touch T + wheel step (Te) scrolled on the same touch: row {row_t0}->{row_te}, diff {fx.diff_pixels(p_t0, p_te)} px, guest read {len(te_reads)} touch packets pos {fx.pkt_pos(te_reads[0]) if te_reads else '-'}->{fx.pkt_pos(te_reads[-1]) if te_reads else '-'}",
            ["26-touch-down.png", "27-touch-e.png"], trace_text(tr_te),
        )
        lift_mark = sess.log_size()
        sess.send("T&")
        time.sleep(0.5)
        latest_png("28-touch-lift.png")
        tr_lift = sess.trace_between(lift_mark, sess.log_size())
        lift_reads = tr_lift["reads"]
        ok = (
            tr_lift["touch_lifts"] >= 1
            and any(fx.pkt_touch(p) for p in lift_reads)
            and fx.read_touch_lift_after(tr_lift)
        )
        checks.add(
            "touch_lift", ok,
            f"T then & touch lift reached the guest: lift emitted, guest read touch packet then touch-clear packet ({', '.join(hex(p) for p in lift_reads[:4])})",
            ["28-touch-lift.png"], trace_text(tr_lift),
        )

        # ---- Absolute @xx capacitive positions ------------------------------
        p_at0 = snap("29-before-at.png")
        row_at0 = fx.highlight_row(p_at0)
        at_mark = sess.log_size()
        before_n = sess.frame_count()
        sess.send("@00")
        for step in range(1, 16):
            time.sleep(0.02)
            sess.send("@%02x" % (step * 2))
        time.sleep(0.05)
        sess.send("&")
        sess.wait_new_frame(before_n, 2.5)
        sess.settle(quiet=0.5, max_wait=2.5)
        p_at1 = snap("30-at-cw.png")
        row_at1 = fx.highlight_row(p_at1)
        tr_at1 = sess.trace_between(at_mark, sess.log_size())
        wires1 = [w for w, _ in tr_at1["touch_wire"]]
        at_reads1 = fx.read_touch_packets(tr_at1)
        ok = (
            row_at1 is not None and row_at0 is not None and row_at1 > row_at0
            and fx.diff_pixels(p_at0, p_at1) > 1000
            and len(wires1) >= 12 and wires1[0] == 0 and wires1[-1] == 30
            and len(at_reads1) >= 12
            and fx.pkt_pos(at_reads1[-1]) > fx.pkt_pos(at_reads1[0])
        )
        checks.add(
            "at_cw", ok,
            f"@xx clockwise burst (16 packets +2 wire / ~20 ms): selection row {row_at0}->{row_at1}, diff {fx.diff_pixels(p_at0, p_at1)} px, guest read {len(at_reads1)} packets pos {fx.pkt_pos(at_reads1[0]) if at_reads1 else '-'}->{fx.pkt_pos(at_reads1[-1]) if at_reads1 else '-'}",
            ["29-before-at.png", "30-at-cw.png"], trace_text(tr_at1, 20),
        )
        at_mark2 = sess.log_size()
        before_n2 = sess.frame_count()
        sess.send("@1e")
        for step in range(14, -1, -1):
            time.sleep(0.02)
            sess.send("@%02x" % (step * 2))
        time.sleep(0.05)
        sess.send("&")
        sess.wait_new_frame(before_n2, 2.5)
        sess.settle(quiet=0.5, max_wait=2.5)
        p_at2 = snap("31-at-ccw.png")
        row_at2 = fx.highlight_row(p_at2)
        tr_at2 = sess.trace_between(at_mark2, sess.log_size())
        wires2 = [w for w, _ in tr_at2["touch_wire"]]
        at_reads2 = fx.read_touch_packets(tr_at2)
        ok = (
            row_at2 is not None and row_at1 is not None and row_at2 < row_at1
            and fx.diff_pixels(p_at1, p_at2) > 1000
            and len(wires2) >= 12 and wires2[0] == 30 and wires2[-1] == 0
            and len(at_reads2) >= 12
            and fx.pkt_pos(at_reads2[-1]) < fx.pkt_pos(at_reads2[0])
        )
        checks.add(
            "at_ccw", ok,
            f"@xx counter-clockwise burst: selection row {row_at1}->{row_at2}, diff {fx.diff_pixels(p_at1, p_at2)} px, guest read {len(at_reads2)} packets pos {fx.pkt_pos(at_reads2[0]) if at_reads2 else '-'}->{fx.pkt_pos(at_reads2[-1]) if at_reads2 else '-'}",
            ["30-at-cw.png", "31-at-ccw.png"], trace_text(tr_at2, 20),
        )

        # ---- Hold switch L / U ----------------------------------------------
        p_h0 = snap("32-before-hold.png")
        row_h0 = fx.highlight_row(p_h0)
        wake()
        sess.send("L")
        time.sleep(0.35)
        p_h1 = latest_png("32b-hold-on.png")
        h_mark = sess.log_size()
        sess.send("e")
        time.sleep(0.9)
        p_h2 = latest_png("33-hold-on-e.png")
        tr_h = sess.trace_between(h_mark, sess.log_size())
        ok = fx.diff_pixels(p_h1, p_h2) == 0 and "e" not in tr_h["keys"] and not tr_h["emits"]
        checks.add(
            "hold_blocks_wheel", ok,
            f"Hold on (L): wheel step blocked before the guest (frame diff {fx.diff_pixels(p_h1, p_h2)} px, runner keys {tr_h['keys']}, emits {len(tr_h['emits'])})",
            ["32b-hold-on.png", "33-hold-on-e.png"], trace_text(tr_h),
        )
        sess.send("U")
        time.sleep(0.35)
        p_h3, tr_h3, _, _ = capture(lambda: sess.send("e"), "34-hold-off-e.png", quiet=0.4, max_wait=2.2)
        row_h3 = fx.highlight_row(p_h3)
        ok = (
            row_h3 is not None and row_h0 is not None and row_h3 != row_h0
            and fx.diff_pixels(p_h2, p_h3) > 1000
            and "e" in tr_h3["keys"] and len(fx.read_touch_packets(tr_h3)) >= 3
        )
        checks.add(
            "hold_switch", ok,
            f"Hold off (U): wheel works again (row {row_h0}->{row_h3}, diff {fx.diff_pixels(p_h2, p_h3)} px, guest read {len(fx.read_touch_packets(tr_h3))} ring packets)",
            ["33-hold-on-e.png", "34-hold-off-e.png"], trace_text(tr_h3),
        )
    except Exception as exc:
        tb = traceback.format_exc()
        log_lines.append("exception:\n" + tb)
        checks.add("exception", False, f"{exc!r} (see report.txt traceback)")
        return finish(root, out, evdir, "fail", f"exception: {exc}", fail_rows(checks), checks.items, log_lines)
    finally:
        try:
            sess.close()
        except Exception:
            pass
        try:
            trace_lines = []
            if sess.log_path.is_file():
                for line in sess.log_path.read_text(errors="replace").splitlines():
                    if line.startswith(("wheel:", "key:", "audio:", "stop:", "FATAL")):
                        trace_lines.append(line)
            trace_path.write_text("\n".join(trace_lines) + "\n", encoding="utf-8")
            shutil.copyfile(sess.log_path, evdir / "runner.log")
        except Exception as exc:
            log_lines.append(f"could not copy runner log: {exc!r}")

    failed = checks.failed()
    rows = {}
    for rid in ("wheel", "buttons"):
        subset = [c for c in checks.items if c["row"] == rid]
        if not subset:
            rows[rid] = {"status": "skip", "detail": "no checks ran for this row", "evidence": relpath(evdir, root)}
            continue
        bad = [c for c in subset if not c["ok"]]
        rows[rid] = {
            "status": "fail" if bad else "pass",
            "detail": (f"{len(subset) - len(bad)}/{len(subset)} checks pass"
                       + (f"; failed: {', '.join(c['name'] for c in bad)}" if bad else "")),
            "evidence": relpath(evdir / "report.txt", root),
        }
    status = "fail" if failed else "pass"
    detail = summarize(checks, wakes, boot_s)
    return finish(root, out, evdir, status, detail, rows, checks.items, log_lines,
                  extra={"boot_s": round(boot_s, 2), "runner_sha256": runner_sha,
                         "wakes": wakes, "checks_total": len(checks.items),
                         "checks_failed": len(failed)})


def merge_trace(a: dict, b: dict) -> dict:
    out = {}
    for key in ("keys", "emits", "reads", "touch_wire", "key_present_ms", "audio", "lines"):
        out[key] = list(a.get(key, [])) + list(b.get(key, []))
    out["touch_lifts"] = a.get("touch_lifts", 0) + b.get("touch_lifts", 0)
    return out


def summarize(checks: Checks, wakes, boot_s: float) -> str:
    total = len(checks.items)
    failed = checks.failed()
    passed = total - len(failed)
    bits = [f"headless Classic runner + RepriseOS (real guest, folder drive, 2 WAV tracks, boot {boot_s:.1f}s)"]
    bits.append(f"{passed}/{total} checks pass")
    if wakes:
        bits.append(f"woken from display-blank park {len(wakes)}x with a wheel step")
    else:
        bits.append("guest stayed awake (no display-blank park)")
    if failed:
        bits.append("failed: " + ", ".join(c["name"] for c in failed))
    return "; ".join(bits)


def fail_rows(checks: Checks) -> dict:
    rows = {}
    for rid in ("wheel", "buttons"):
        subset = [c for c in checks.items if c["row"] == rid]
        bad = [c for c in subset if not c["ok"]]
        if not subset:
            rows[rid] = {"status": "skip", "detail": "did not reach this row's checks", "evidence": ""}
        elif bad:
            rows[rid] = {"status": "fail", "detail": f"failed: {', '.join(c['name'] for c in bad)}", "evidence": ""}
        else:
            rows[rid] = {"status": "pass", "detail": f"{len(subset)}/{len(subset)} checks pass", "evidence": ""}
    return rows


def finish(root: Path, out: Path, evdir: Path, status: str, detail: str, rows: dict,
           items: list, log_lines: list, extra=None) -> int:
    evdir.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    at = now_iso()
    evidence = relpath(evdir / "report.txt", root)
    for rid in ("wheel", "buttons"):
        if not rows.get(rid, {}).get("evidence"):
            rows.setdefault(rid, {})["evidence"] = evidence
    summary = {
        "check": CHECK,
        "host": HOST,
        "status": status,
        "detail": detail,
        "evidence": evidence,
        "at": at,
        "rows": rows,
        "checks": items,
        "log": log_lines,
    }
    if extra:
        summary.update(extra)
    (evdir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    lines = [f"{CHECK} on {HOST}: {status}", f"at {at}", f"detail: {detail}", ""]
    lines.append("checks:")
    for c in items:
        mark = "ok  " if c["ok"] else "FAIL"
        lines.append(f"  [{mark}] {c['name']} ({c['row']}): {c['detail']}")
        if c["frames"]:
            lines.append(f"         frames: {', '.join('frames/' + f for f in c['frames'])}")
        if c.get("trace"):
            for tl in c["trace"].splitlines()[:6]:
                lines.append(f"         trace: {tl}")
    lines.append("")
    lines.append("log:")
    for line in log_lines:
        lines.append("  " + line)
    (evdir / "report.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    result = {
        "check": CHECK,
        "host": HOST,
        "status": status,
        "detail": detail,
        "evidence": evidence,
        "at": at,
        "rows": rows,
    }
    path = out / f"{CHECK}-{HOST}.json"
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    os.replace(tmp, path)
    print(f"{CHECK}: {status} - {detail}", flush=True)
    return 0 if status in ("pass", "skip") else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--evdir", required=True)
    args = ap.parse_args(argv)
    root = Path(args.root).resolve()
    out = Path(args.out).resolve()
    evdir = Path(args.evdir).resolve()
    evdir.mkdir(parents=True, exist_ok=True)
    log_lines: list[str] = []
    return run_check(root, out, evdir, log_lines)


if __name__ == "__main__":
    sys.exit(main())
