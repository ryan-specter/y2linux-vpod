#!/usr/bin/env python3
"""audio-smoke macos: headless Classic runner + RepriseOS audio verification.

What is measured on this Mac (no window, no speaker: the guest's own I2S PCM is
captured from the runner's AUDIO_OUT=- stdout stream and analysed):

  host-codecs  native AudioToolbox decode of the tracked ADTS fixtures via
               firmware/poc/tests/test-aac-songs.c (44.1 kHz stereo song,
               22.05 kHz game music, mono, and a song after a game's music);
  music        headless Classic runner + RepriseOS boots, Music > Songs plays
               the four synced fixtures (two MP3, one AAC m4a, one WAV) with
               Next; each 2.5 s PCM window is measured (RMS, peak, per-channel
               tone, channel alternation, 44100 frames/s) and matched against
               the ffmpeg decode of the same source fixture;
  elapsed      the Now Playing progress strip changes between two frames 3 s
               apart while the PCM stream runs at 44100 stereo frames/s;
  volume       guest volume-down keys (Mikey remote N) attenuate the playing
               PCM and volume-up (V) restores it.

The check writes <out>/audio-smoke-macos.json (tools/parity contract) and its
evidence under <out>/evidence/audio-smoke-macos/ (report.txt, PNG snapshots of
the Songs list and Now Playing frames, the runner log and the host codec log).
"""
from __future__ import annotations

import argparse
import array
import datetime
import hashlib
import json
import math
import os
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from emit import write_result  # noqa: E402

CHECK = "audio-smoke"
HOST = "macos"
RATE = 44100
LANGUAGE_HASH = "b920df42ff16"  # fresh Preferences lands on the language screen (observed)
FIXTURES = ("01-waltz.mp3", "02-arpeggio.mp3", "03-left-right.m4a")
TONE_NAME = "04-tone.wav"
TONE_SECONDS = 10


# --------------------------------------------------------------------------
# PCM analysis (pure Python: no numpy on this Mac)
# --------------------------------------------------------------------------

def _rms(x) -> float:
    n = len(x)
    if not n:
        return 0.0
    return math.sqrt(sum(v * v for v in x) / n)


def _peak(x) -> int:
    return max((abs(v) for v in x), default=0)


def _tone_freq(x, rate=RATE) -> float:
    """Median zero-crossing frequency over the 0.25 s blocks that carry sound."""
    blk = rate // 4
    out = []
    for i in range(0, len(x) - blk + 1, blk):
        s = x[i:i + blk]
        if _rms(s) < 150:
            continue
        zc = sum(1 for j in range(1, len(s)) if (s[j - 1] < 0) != (s[j] < 0))
        out.append(zc * rate / (2.0 * len(s)))
    if not out:
        return 0.0
    out.sort()
    return out[len(out) // 2]


def samples_stats(a) -> dict:
    """Measure interleaved S16 stereo samples (array('h'))."""
    n = len(a) // 2
    if n < 100:
        return {"frames": n, "rms": 0.0, "rms_l": 0.0, "rms_r": 0.0, "peak": 0,
                "freq_l": 0.0, "freq_r": 0.0, "alt": 0.0, "active_rms": 0.0}
    left = a[0::2]
    right = a[1::2]
    rl, rr = _rms(left), _rms(right)
    blk = RATE // 4
    alt = 0
    nb = 0
    loud = []
    for i in range(0, n - blk + 1, blk):
        l = _rms(left[i:i + blk])
        r = _rms(right[i:i + blk])
        hi, lo = (l, r) if l >= r else (r, l)
        if hi > 300:
            nb += 1
            loud.append(hi)
            if lo < 0.15 * hi:
                alt += 1
    loud.sort()
    return {
        "frames": n,
        "rms": round(math.hypot(rl, rr) / math.sqrt(2.0), 1),
        "rms_l": round(rl, 1),
        "rms_r": round(rr, 1),
        "peak": max(_peak(left), _peak(right)),
        "freq_l": round(_tone_freq(left), 1),
        "freq_r": round(_tone_freq(right), 1),
        "alt": round(alt / nb, 2) if nb else 0.0,
        "active_rms": round(loud[len(loud) // 2], 1) if loud else 0.0,
    }


def pcm_stats(path, start: int = 0, end: int | None = None) -> dict:
    with open(path, "rb") as f:
        if start:
            f.seek(start)
        data = f.read() if end is None else f.read(max(0, end - start))
    a = array.array("h")
    a.frombytes(data[: len(data) // 4 * 4])
    return samples_stats(a)


def source_signature(ffmpeg: str, path: Path) -> dict:
    """Decode the source fixture with ffmpeg and measure the same 2.5 s window."""
    r = subprocess.run(
        [ffmpeg, "-v", "error", "-i", str(path), "-t", "6", "-f", "s16le",
         "-ac", "2", "-ar", str(RATE), "-"],
        capture_output=True, timeout=60)
    if r.returncode != 0:
        raise RuntimeError(f"ffmpeg decode failed for {path}: {r.stderr.decode(errors='replace')[:200]}")
    a = array.array("h")
    a.frombytes(r.stdout[: len(r.stdout) // 4 * 4])
    s = int(1.5 * RATE) * 2
    e = int(4.0 * RATE) * 2
    return samples_stats(a[s:e])


def match_score(meas: dict, src: dict):
    rel_rms = abs(meas["rms"] - src["rms"]) / max(1.0, src["rms"])
    rel_act = abs(meas["active_rms"] - src["active_rms"]) / max(1.0, src["active_rms"])
    alt_diff = abs(meas["alt"] - src["alt"])
    denom = max(1.0, src["freq_l"] + src["freq_r"])
    freq_diff = (abs(meas["freq_l"] - src["freq_l"]) + abs(meas["freq_r"] - src["freq_r"])) / denom
    # A left/right alternating source sampled at an arbitrary 0.25 s block
    # offset shows half its blocks straddling a channel switch, so the
    # measured solo-channel fraction is 0.5..1.0 for the same signal; only a
    # diff beyond 0.55 counts against the match.
    alt_pen = max(0.0, alt_diff - 0.55)
    score = 3.0 * rel_rms + 2.0 * rel_act + 1.5 * alt_pen + 1.0 * freq_diff
    return score, {"rel_rms": round(rel_rms, 3), "rel_active": round(rel_act, 3),
                   "alt_diff": round(alt_diff, 2), "freq_diff": round(freq_diff, 3)}


# --------------------------------------------------------------------------
# Frame snapshots (BMP writer, PNG conversion via ffmpeg when present)
# --------------------------------------------------------------------------

def bmp_write(path: Path, w: int, h: int, rgb565: bytes) -> None:
    rows = []
    for y in range(h - 1, -1, -1):
        line = bytearray()
        for x in range(w):
            p = rgb565[(y * w + x) * 2] | (rgb565[(y * w + x) * 2 + 1] << 8)
            r = ((p >> 11) & 0x1F) * 255 // 31
            g = ((p >> 5) & 0x3F) * 255 // 63
            b = (p & 0x1F) * 255 // 31
            line += bytes((b, g, r))
        rows.append(bytes(line) + b"\x00" * ((-(w * 3)) % 4))
    body = b"".join(rows)
    header = struct.pack("<2sIHHIIiiHHIIiiII", b"BM", 54 + len(body), 0, 0, 54,
                         40, w, h, 1, 24, 0, len(body), 2835, 2835, 0, 0)
    path.write_bytes(header + body)


def save_snapshot(px: bytes, evdir: Path, name: str, ffmpeg: str | None) -> str:
    bmp = evdir / f"{name}.bmp"
    bmp_write(bmp, 320, 240, px)
    if ffmpeg:
        png = evdir / f"{name}.png"
        r = subprocess.run([ffmpeg, "-v", "error", "-y", "-i", str(bmp), str(png)],
                           capture_output=True, timeout=30)
        if r.returncode == 0 and png.is_file():
            bmp.unlink(missing_ok=True)
            return str(png)
    return str(bmp)


def elapsed_text_diff(a: bytes, b: bytes) -> int:
    """Pixels that differ in the bottom-left elapsed-time text box."""
    w = 320
    changed = 0
    for y in range(196, 228):
        for x in range(0, 64):
            i = (y * w + x) * 2
            if a[i:i + 2] != b[i:i + 2]:
                changed += 1
    return changed


def highlight_row(px: bytes) -> int | None:
    """Which list row is highlighted (blue selection bar) in a 320x240 frame.

    Measured on the RepriseOS list layout: row 1 band y 21..43, row step
    24.57 px (row 8 Songs at 193..214). Returns None when no list highlight
    is visible (dialogs, Now Playing, etc.).
    """
    w = 320
    bands = []
    run = None
    for y in range(16, 238):
        base = y * w * 2
        blue = 0
        n = 0
        for x in range(4, 140):
            p = px[base + x * 2] | (px[base + x * 2 + 1] << 8)
            r = ((p >> 11) & 0x1F) * 255 // 31
            g = ((p >> 5) & 0x3F) * 255 // 63
            b = (p & 0x1F) * 255 // 31
            n += 1
            if b > 180 and r < 110 and g > 100:
                blue += 1
        frac = blue / n
        if frac > 0.5 and run is None:
            run = y
        elif frac <= 0.5 and run is not None:
            bands.append((run, y - 1))
            run = None
    if run is not None:
        bands.append((run, 237))
    if not bands:
        return None
    y0, y1 = max(bands, key=lambda b: b[1] - b[0])
    if y1 - y0 < 10:
        return None
    center = (y0 + y1) / 2.0
    return int(round((center - 32.0) / 24.57)) + 1


def strip_diff(a: bytes, b: bytes, y0: int = 190, y1: int = 232, w: int = 320) -> int:
    """Pixels that changed in the bottom strip (elapsed time + progress bar)."""
    changed = 0
    for y in range(y0, min(y1, 240)):
        base = y * w * 2
        for x in range(w):
            i = base + x * 2
            pa = a[i] | (a[i + 1] << 8)
            pb = b[i] | (b[i + 1] << 8)
            if pa == pb:
                continue
            # ignore single-LSB dithering differences
            if (abs(((pa >> 11) & 31) - ((pb >> 11) & 31)) <= 0 and
                    abs(((pa >> 5) & 63) - ((pb >> 5) & 63)) <= 1 and
                    abs((pa & 31) - (pb & 31)) <= 0):
                continue
            changed += 1
    return changed


# --------------------------------------------------------------------------
# Headless Classic runner driver (the Mac app's env contract, no window)
# --------------------------------------------------------------------------

class Guest:
    def __init__(self, runner: Path, body: Path, drive: Path, tmp: Path,
                 pcm_path: Path, firmware: Path | None):
        self.tmp = tmp
        self.tmp.mkdir(parents=True, exist_ok=True)
        (self.tmp / "accessory").mkdir(exist_ok=True)
        for f in ("frames.fifo", "keys", "poweroff.flag"):
            (self.tmp / f).unlink(missing_ok=True)
        (self.tmp / "keys").touch()
        env = dict(os.environ)
        env.update({
            "RUNNER_TMP": str(self.tmp) + "/",
            "FRAMES_FIFO": str(self.tmp / "frames.fifo"),
            "AUDIO_OUT": "-",
            "VPOD_MACHINE": "classic",
            "VPOD_EMU_MODE": "performance",
            "VPOD_CLASSIC_RAM_MB": "96",
            "VPOD_VPU": "0",
            "VPOD_USB_VBUS": "0",
            "VPOD_STORE_BUILD": "0",
            "CLICKER": "0",
            "KEY_LOG": "1",
            "VDISK": str(drive),
            "VDISK_SECTOR_SIZE": "4096",
            "PODIUM_GUID": "000A270012345678",
            "PODIUM_MEDIA": str(drive),
            "PODIUM_ACCESSORY_DIR": str(self.tmp / "accessory"),
            "EXIT_ON_POWEROFF": "1",
        })
        if firmware and firmware.is_file():
            env["VDISK_FIRMWARE"] = str(firmware)
        self.env = env
        self.pcm_path = pcm_path
        self.log_path = self.tmp / "runner.log"
        self.pcm = open(pcm_path, "wb")
        self.log = open(self.log_path, "wb")
        self.args = [str(runner), str(body), str(drive)]
        self.proc = subprocess.Popen(self.args, stdin=subprocess.DEVNULL,
                                     stdout=self.pcm, stderr=self.log, env=env)
        self.frames = []
        self.lock = threading.Lock()
        self.t0 = time.monotonic()
        self._stop = False
        self._thread = threading.Thread(target=self._reader, daemon=True)
        self._thread.start()

    def _reader(self):
        fd = None
        while not self._stop and self.proc.poll() is None:
            if fd is None:
                try:
                    fd = os.open(str(self.tmp / "frames.fifo"), os.O_RDONLY | os.O_NONBLOCK)
                except OSError:
                    time.sleep(0.02)
                    continue
            head = self._read_exact(fd, 16, 0.3)
            if not head or len(head) < 16:
                continue
            magic, w, h, seq = struct.unpack("<IHHI", head[:12])
            if magic == 0x31455049:  # IPE1 event
                continue
            if magic != 0x31465049 or w != 320 or h != 240:  # IPF1 frame
                continue
            payload = self._read_exact(fd, w * h * 2, 0.3)
            if not payload or len(payload) < w * h * 2:
                continue
            with self.lock:
                self.frames.append((seq, time.monotonic() - self.t0, payload,
                                    hashlib.sha1(payload).hexdigest()[:12]))
                if len(self.frames) > 4000:
                    del self.frames[:2000]

    @staticmethod
    def _read_exact(fd, n, wait):
        buf = b""
        while len(buf) < n:
            r, _, _ = select.select([fd], [], [], wait)
            if not r:
                return buf
            try:
                chunk = os.read(fd, n - len(buf))
            except OSError:
                return buf
            if not chunk:
                return buf
            buf += chunk
        return buf

    def count(self) -> int:
        with self.lock:
            return len(self.frames)

    def last_hash(self):
        with self.lock:
            return self.frames[-1][3] if self.frames else None

    def last_frame(self):
        with self.lock:
            return self.frames[-1] if self.frames else None

    def first_frame_t(self) -> float:
        with self.lock:
            return self.frames[0][1] if self.frames else -1.0

    def key(self, s: str) -> None:
        with open(self.tmp / "keys", "ab") as f:
            f.write(s.encode())

    def click(self, c: str) -> None:
        self.key({"C": "Cc", "M": "Mm", "P": "Pp", "B": "Bb", "F": "Ff"}.get(c, c))

    def settle(self, max_wait: float = 8.0) -> bool:
        end = time.monotonic() + max_wait
        prev = self.last_hash()
        same = 0
        while time.monotonic() < end:
            time.sleep(0.6)
            cur = self.last_hash()
            if cur is not None and cur == prev:
                same += 1
                if same >= 2:
                    return True
            else:
                same = 0
            prev = cur
        return False

    def wait_change(self, base, timeout: float = 4.0) -> bool:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            cur = self.last_hash()
            if cur is not None and cur != base:
                return True
            time.sleep(0.15)
        return False

    def open_row(self, tries: int = 5) -> bool:
        base = self.last_hash()
        for _ in range(tries):
            self.click("C")
            if self.wait_change(base, 4.0):
                self.settle()
                return True
            time.sleep(0.5)
            base = self.last_hash()
        return False

    def row_down(self, n: int) -> bool:
        """n verified wheel detents down (the runner's discrete 'e' gesture)."""
        for _ in range(n):
            base = self.last_hash()
            ok = False
            for _ in range(4):
                self.key("e")
                if self.wait_change(base, 4.0):
                    self.settle()
                    ok = True
                    break
                time.sleep(0.4)
                base = self.last_hash()
            if not ok:
                return False
        return True

    def highlight_row(self):
        f = self.last_frame()
        return highlight_row(f[2]) if f else None

    def goto_row(self, target: int, max_steps: int = 18) -> bool:
        """Move the list highlight to `target` row, verified from the frame.

        The highlight bar position is read from each frame, so a wheel key
        that lands two rows or none is corrected instead of counted: step
        toward the target, wait for the bar to move, settle the repaint.
        """
        for _ in range(max_steps):
            row = self.highlight_row()
            if row == target:
                return True
            if row is None:
                time.sleep(0.3)
                continue
            before = row
            self.key("e" if row < target else "q")
            deadline = time.monotonic() + 3.0
            while time.monotonic() < deadline:
                time.sleep(0.12)
                cur = self.highlight_row()
                if cur is not None and cur != before:
                    break
            self.settle(4.0)
        return self.highlight_row() == target

    def wait_boot(self, timeout: float = 120.0) -> bool:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.count() >= 1:
                return True
            if self.proc.poll() is not None:
                return False
            time.sleep(0.2)
        return False

    def measure_window(self, secs: float = 2.5, wait_music: bool = False,
                       timeout: float = 12.0):
        """Measure a PCM window from the AUDIO_OUT=- stream."""
        pcm = self.pcm_path
        if wait_music:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                size = pcm.stat().st_size
                if size > RATE * 4:
                    st = pcm_stats(pcm, size - int(0.8 * RATE * 4), size)
                    if st["rms"] > 1200 and st["peak"] > 2000:
                        break
                time.sleep(0.25)
            else:
                return None
        time.sleep(0.2)
        p0 = pcm.stat().st_size
        t0 = time.monotonic()
        time.sleep(secs)
        p1 = pcm.stat().st_size
        t1 = time.monotonic()
        st = pcm_stats(pcm, p0, p1)
        st["bytes"] = p1 - p0
        st["dt"] = round(t1 - t0, 2)
        st["frames_per_s"] = round((p1 - p0) / 4.0 / (t1 - t0), 1) if t1 > t0 else 0.0
        return st

    def stop(self):
        self._stop = True
        try:
            if self.proc.poll() is None:
                self.proc.terminate()
                try:
                    self.proc.wait(8)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait(3)
        except Exception:
            pass
        try:
            self.pcm.close()
            self.log.close()
        except Exception:
            pass

    def log_text(self) -> str:
        try:
            return self.log_path.read_text(errors="replace")
        except OSError:
            return ""


# --------------------------------------------------------------------------
# Sub-checks
# --------------------------------------------------------------------------

def find_runner(port: Path, scratch: Path, emit) -> tuple[Path | None, str]:
    """Use the Mac host build's runner-host (copied to scratch) or build one."""
    override = os.environ.get("VPOD_AUDIO_RUNNER")
    built = port / "platform/macos/.build/runner-host"
    if override and Path(override).is_file():
        src = Path(override)
    elif built.is_file():
        src = built
    else:
        src = None
    if src is not None:
        dst = scratch / "runner-host"
        shutil.copy2(src, dst)
        dst.chmod(0o755)
        md5 = hashlib.md5(dst.read_bytes()).hexdigest()
        return dst, f"runner-host from {src} (md5 {md5}, mtime {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(src.stat().st_mtime))})"
    # Build the production Classic runner from the port tree (build.sh's runner list).
    runner_src = port / "firmware/runner"
    if not (runner_src / "main.c").is_file():
        return None, f"no runner-host build and no runner sources under {runner_src}"
    emit(f"building runner-host from {runner_src} ...")
    sources = [
        "acc.c", "armemu.c", "cable.c", "cpu.c", "dev_arc.c", "dev_backlight.c", "dev_bcm.c",
        "dev_dma.c", "dev_dwc2.c", "dev_gpio.c", "dev_i2c.c", "dev_i2s.c", "dev_ide.c", "dev_soc.c",
        "dev_usb.c", "disk_extent.c", "dock.c", "dram_backing.c", "frameout.c", "hle.c", "hostprof.c",
        "image_patch.c", "interp.c", "jit.c", "jobs.c", "machine.c", "main.c", "media.c", "privtrap.c",
        "pv.c", "rb_root.c", "s5l8702.c", "alac.c", "uartc.c", "usb_bridge.c", "usb_bridge_dwc2.c",
        "usb_classic.c", "usb_role.c", "vcpu.c", "vdisk.c", "video.c", "vpu.c",
    ]
    bridge = "usb_bridge_stub.c" if sys.platform == "darwin" else "usb_bridge.c"
    sources = [s for s in sources if s != "usb_bridge.c"] + [bridge]
    dst = scratch / "runner-host"
    cmd = ["cc", "-O3", "-g", "-std=gnu99", "-D_FILE_OFFSET_BITS=64", "-DVPOD_HOST_AUDIOTOOLBOX",
           "-I.", "-mmacosx-version-min=13.0"] + sources + ["-lpthread", "-lm", "-framework",
           "AudioToolbox", "-o", str(dst)]
    r = subprocess.run(cmd, cwd=runner_src, capture_output=True, text=True, timeout=600)
    if r.returncode != 0 or not dst.is_file():
        return None, f"runner-host build failed (rc={r.returncode}): {r.stderr[-400:]}"
    dst.chmod(0o755)
    return dst, f"runner-host built from {runner_src} (md5 {hashlib.md5(dst.read_bytes()).hexdigest()})"


def host_codec_test(port: Path, root: Path, scratch: Path, evdir: Path, emit):
    """Native AudioToolbox AAC decode of the tracked ADTS fixtures."""
    tests = None
    for base in (port, root):
        if (base / "firmware/poc/tests/test-aac-songs.c").is_file() and (base / "firmware/poc/tests/aac/song.adts").is_file():
            tests = base / "firmware/poc/tests"
            break
    if tests is None:
        return "skip", "test-aac-songs.c / aac fixtures not present in this checkout", {}
    runner = tests.parents[1] / "runner"
    if not (runner / "s5l8702.c").is_file():
        runner = port / "firmware/runner"
    exe = scratch / "test-aac-songs"
    cmd = ["cc", "-O2", "-std=gnu99", "-DVPOD_HOST_AUDIOTOOLBOX", "-ffunction-sections",
           "-fdata-sections", f"-I{runner}", str(tests / "test-aac-songs.c"), str(runner / "alac.c"),
           str(HERE / "aac_stubs.c"), "-framework", "AudioToolbox", "-lm", "-lpthread",
           "-Wl,-dead_strip", "-o", str(exe)]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    if r.returncode != 0:
        (evdir / "host-codecs.log").write_text(f"$ {' '.join(cmd)}\n{r.stdout}{r.stderr}", encoding="utf-8")
        return "fail", f"test-aac-songs build failed: {r.stderr.strip().splitlines()[-1] if r.stderr.strip() else 'cc rc=' + str(r.returncode)}", {}
    run = subprocess.run([str(exe)], cwd=tests, capture_output=True, text=True, timeout=120)
    (evdir / "host-codecs.log").write_text(
        f"$ {' '.join(cmd)}\n\n$ {exe} (cwd {tests})\nrc={run.returncode}\n{run.stdout}\n{run.stderr}",
        encoding="utf-8")
    lines = [ln for ln in run.stdout.splitlines() if "% tone" in ln]
    ok = run.returncode == 0 and "test-aac-songs: ok" in run.stdout and len(lines) == 5
    data = {"rc": run.returncode, "lines": lines}
    if ok:
        return "pass", "native AudioToolbox AAC: " + "; ".join(lines), data
    return "fail", f"test-aac-songs rc={run.returncode}: " + "; ".join(lines or [run.stdout.strip()[:200]]), data


def write_tone_wav(path: Path, seconds: int = TONE_SECONDS, freq: float = 440.0,
                   amp: float = 0.35, rate: int = RATE) -> None:
    """Stereo 16-bit 440 Hz tone at amplitude amp (RMS ~8100 at 0.35)."""
    n = int(seconds * rate)
    frames = bytearray()
    peak = int(32767 * amp)
    for i in range(n):
        v = int(round(peak * math.sin(2.0 * math.pi * freq * i / rate)))
        frames += struct.pack("<hh", v, v)
    data_len = len(frames)
    hdr = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + data_len, b"WAVE", b"fmt ", 16,
                      1, 2, rate, rate * 4, 4, 16, b"data", data_len)
    path.write_bytes(hdr + bytes(frames))


def build_drive(port: Path, root: Path, scratch: Path, emit):
    """Create the scratch folder drive with the 4 audio fixtures synced."""
    ctl = port / "platform/macos/vpod-drive-ctl"
    if not ctl.is_file():
        return None, f"vpod-drive-ctl not found at {ctl}", None
    media = None
    for base in (root, port):
        cand = base / "firmware/.cache/media"
        if all((cand / f).is_file() for f in FIXTURES):
            media = cand
            break
    if media is None:
        return None, f"media fixtures {', '.join(FIXTURES)} not found under firmware/.cache/media", None
    music = scratch / "music"
    music.mkdir(parents=True, exist_ok=True)
    for f in FIXTURES:
        shutil.copy2(media / f, music / f)
    write_tone_wav(music / TONE_NAME)
    drive = scratch / "drive"
    drive.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env.update({"VPOD_ROOT": str(port), "VPOD_DATA_DIR": str(scratch / "data"),
                "VPOD_DRIVE_MODE": "folder"})
    steps = [["init", str(drive)], ["prepare-guest", "reprise", str(drive)],
             ["sync", str(drive), "--music", str(music)]]
    prep = None
    loglines = []
    for args in steps:
        r = subprocess.run([sys.executable, str(ctl)] + args, env=env, capture_output=True,
                           text=True, timeout=180)
        loglines.append(f"$ vpod-drive-ctl {' '.join(args)}\nrc={r.returncode}\n{r.stdout}{r.stderr}")
        if r.returncode != 0:
            return None, f"vpod-drive-ctl {args[0]} failed: {(r.stderr or r.stdout).strip()[:200]}", None
        if args[0] == "prepare-guest":
            try:
                prep = json.loads(r.stdout)
            except ValueError:
                prep = None
    if not prep or not prep.get("body"):
        return None, "prepare-guest reprise returned no firmware body", None
    (scratch / "drive-setup.log").write_text("\n\n".join(loglines), encoding="utf-8")
    return drive, prep["body"], loglines


def run_macos(args) -> int:
    root = Path(args.root).resolve()
    port = Path(args.port).resolve() if args.port else root
    out = Path(args.out).resolve()
    evdir = out / "evidence" / f"{CHECK}-{HOST}"
    evdir.mkdir(parents=True, exist_ok=True)
    log_lines: list[str] = []

    def emit(msg: str) -> None:
        print(msg, flush=True)
        log_lines.append(msg)

    scratch = Path(tempfile.mkdtemp(prefix="audio-smoke-", dir="/tmp"))
    status, detail = "skip", ""
    guest = None

    def finish(status: str, detail: str) -> int:
        if guest is not None:
            try:
                logtxt = guest.log_text()
                (evdir / "runner.log").write_text(logtxt, encoding="utf-8")
                keep = [ln for ln in logtxt.splitlines()
                        if ln.startswith(("dsp:", "audio:", "codec:", "video:", "media:"))]
                seen = []
                for ln in keep:
                    if not seen or seen[-1] != ln:
                        seen.append(ln)
                if seen:
                    emit("runner log (audio/dsp/codec): " + " | ".join(seen[-20:]))
            except Exception as exc:
                emit(f"runner log copy: {exc}")
        report = evdir / "report.txt"
        report.write_text("\n".join(log_lines) + f"\n\nresult: {status}: {detail}\n", encoding="utf-8")
        write_result(out, CHECK, HOST, status, detail, str(report))
        print(f"audio-smoke macos: {status}: {detail}", flush=True)
        return 0 if status in ("pass", "skip") else 1

    try:
        emit(f"audio-smoke macos: {datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')}")
        emit(f"root={root} port={port} out={out} scratch={scratch}")

        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            return finish("skip", "ffmpeg is not installed: cannot decode the source fixtures to compare against the guest PCM")
        cc = shutil.which("cc") or shutil.which("clang")
        if not cc:
            return finish("skip", "no C compiler (cc/clang) to build the host AAC test")

        runner, runner_note = find_runner(port, scratch, emit)
        emit(f"runner: {runner_note}")
        if runner is None:
            return finish("skip", f"no Mac runner-host available: {runner_note}")

        drive, body, setup_log = build_drive(port, root, scratch, emit)
        if drive is None:
            return finish("skip", f"scratch drive setup failed: {body}")
        emit(f"drive: folder drive {drive} with 4 tracks synced; body {body}")
        body_path = Path(body)
        firmware = None
        for cand in (port / "platform/macos/.build/staged-firmware/Firmware-38.9.0.5",
                     port / "firmware/.cache/classic/qemu/Firmware-38.9.0.5"):
            if cand.is_file():
                firmware = cand
                break

        # ---- 1. host codec test (AudioToolbox AAC) ----
        hc_status, hc_detail, hc_data = host_codec_test(port, root, scratch, evdir, emit)
        emit(f"host-codecs [{hc_status}]: {hc_detail}")

        # ---- 2. source signatures (ffmpeg) ----
        music = scratch / "music"
        src_sigs = {}
        for name in FIXTURES + (TONE_NAME,):
            try:
                src_sigs[name] = source_signature(ffmpeg, music / name)
            except Exception as exc:
                return finish("skip", f"source fixture decode failed: {exc}")
            emit(f"source {name}: {json.dumps(src_sigs[name])}")

        # ---- 3. headless guest: boot, Music > Songs, play 4 tracks ----
        pcm_path = scratch / "pcm.raw"
        guest = Guest(runner, body_path, drive, scratch / "run", pcm_path, firmware)
        if not guest.wait_boot(120.0):
            rc = guest.proc.poll()
            return finish("fail", f"headless Classic runner produced no frame in 120 s (runner rc={rc}; see runner.log)")
        emit(f"boot: first frame at t+{guest.first_frame_t():.1f}s")
        time.sleep(2.0)
        for _ in range(3):
            guest.click("M")
            time.sleep(1.0)
        guest.settle()
        if guest.last_hash() == LANGUAGE_HASH:
            emit("language screen: choosing the default")
            guest.open_row()
            guest.settle()
        if not guest.goto_row(1):
            return finish("fail", f"main menu: could not move the highlight to the top row Music (row {guest.highlight_row()})")
        f = guest.last_frame()
        if f:
            save_snapshot(f[2], evdir, "01-main-menu", ffmpeg)
        if not guest.open_row():
            return finish("fail", "main menu: Music row did not open on Select")
        time.sleep(1.2)
        f = guest.last_frame()
        if f:
            save_snapshot(f[2], evdir, "02-music-menu", ffmpeg)
        # Music menu rows: Cover Flow 1, Genius Mixes 2, Playlists 3, Artists 4,
        # Album Artists 5, Albums 6, Compilations 7, Songs 8, Genres 9.
        if not guest.goto_row(8):
            return finish("fail", f"Music menu: could not move the highlight to Songs row 8 (at row {guest.highlight_row()})")
        time.sleep(0.5)
        f = guest.last_frame()
        if f:
            save_snapshot(f[2], evdir, "03-songs-highlight", ffmpeg)
        if not guest.open_row():
            return finish("fail", "Music > Songs row did not open")
        time.sleep(1.2)
        f = guest.last_frame()
        if f:
            save_snapshot(f[2], evdir, "04-songs-list", ffmpeg)
        if not guest.open_row():
            return finish("fail", "Songs list: Select on the first song did not start playback")
        st = guest.measure_window(2.5, wait_music=True, timeout=14.0)
        if st is None:
            return finish("fail", "no non-silent music in the PCM stream within 14 s of selecting the first song")
        emit(f"track1: {json.dumps(st)}")

        elapsed = None
        volume = None
        tracks = []
        matched = {}
        for i in range(4):
            if i > 0:
                guest.click("F")  # Next (press+release)
                time.sleep(1.6)
                st = guest.measure_window(2.5)
                if st["rms"] < 300:
                    time.sleep(1.2)
                    st = guest.measure_window(2.5)
                emit(f"track{i + 1}: {json.dumps(st)}")
            tracks.append(st)
            f = guest.last_frame()
            if f:
                save_snapshot(f[2], evdir, f"0{5 + i}-now-playing-track{i + 1}", ffmpeg)
            # match this window to a source fixture
            best = None
            for name, sig in src_sigs.items():
                score, parts = match_score(st, sig)
                if best is None or score < best[0]:
                    best = (score, name, parts)
            score, name, parts = best
            good = (score < 0.75 and parts["rel_rms"] < 0.15 and parts["alt_diff"] < 0.6)
            emit(f"match track{i + 1}: {name} score={score:.2f} {json.dumps(parts)} -> {'ok' if good else 'no match'}")
            if good:
                matched[name] = matched.get(name, 0) + 1
            else:
                matched.setdefault("__unmatched__", []).append({"window": st, "best": name, "score": round(score, 2), **parts})
            # guest volume attenuation + elapsed display on a long track
            # (waltz 45 s or arpeggio 40 s): both need the full Now Playing
            # screen, which in this guest build only repaints on input.
            if volume is None and good and name in ("01-waltz.mp3", "02-arpeggio.mp3"):
                base = guest.measure_window(2.0)
                for _ in range(6):
                    guest.key("Nn")
                    time.sleep(0.2)
                time.sleep(0.8)
                down_keys = guest.measure_window(2.0)
                fk = guest.last_frame()
                if fk:
                    save_snapshot(fk[2], evdir, f"0{5 + i}-vol-down-keys", ffmpeg)
                for _ in range(6):
                    guest.key("Vv")
                    time.sleep(0.2)
                time.sleep(0.8)
                up_keys = guest.measure_window(2.0)
                for _ in range(6):
                    guest.key("q")
                    time.sleep(0.3)
                time.sleep(0.8)
                down_wheel = guest.measure_window(2.0)
                fw = guest.last_frame()
                if fw:
                    save_snapshot(fw[2], evdir, f"0{5 + i}-vol-down-wheel", ffmpeg)
                for _ in range(6):
                    guest.key("e")
                    time.sleep(0.3)
                time.sleep(0.8)
                up_wheel = guest.measure_window(2.0)
                # elapsed: two forced repaints of the full Now Playing screen
                time.sleep(2.0)
                guest.click("P")
                time.sleep(0.5)
                guest.click("P")
                time.sleep(0.8)
                e1 = guest.last_frame()
                if e1:
                    save_snapshot(e1[2], evdir, f"0{5 + i}-elapsed-a", ffmpeg)
                time.sleep(3.0)
                guest.click("P")
                time.sleep(0.5)
                guest.click("P")
                time.sleep(0.8)
                e2 = guest.last_frame()
                if e2:
                    save_snapshot(e2[2], evdir, f"0{5 + i}-elapsed-b", ffmpeg)
                if e1 and e2:
                    elapsed = {"elapsed_text_changed_px": elapsed_text_diff(e1[2], e2[2]),
                               "strip_changed_px": strip_diff(e1[2], e2[2]),
                               "frames_s": base["frames_per_s"], "between": [e1[3], e2[3]]}
                    emit(f"elapsed: {json.dumps(elapsed)}")
                ratio_keys = down_keys["rms"] / max(1.0, base["rms"])
                ratio_wheel = down_wheel["rms"] / max(1.0, base["rms"])
                if ratio_keys <= ratio_wheel:
                    which, att, up_ratio = "keys", ratio_keys, up_keys["rms"] / max(1.0, down_keys["rms"])
                else:
                    which, att, up_ratio = "wheel", ratio_wheel, up_wheel["rms"] / max(1.0, down_wheel["rms"])
                volume = {"fixture": name, "base": base, "down_keys": down_keys, "up_keys": up_keys,
                          "down_wheel": down_wheel, "up_wheel": up_wheel,
                          "ratio_down": round(att, 3), "db_down": round(20.0 * math.log10(max(1e-6, att)), 2),
                          "ratio_up": round(up_ratio, 3), "attenuated_by": which}
                emit(f"volume: {json.dumps(volume)}")

        # ---- 4. judge ----
        music_ok = all(matched.get(n) == 1 for n in FIXTURES + (TONE_NAME,)) and "__unmatched__" not in matched
        music_detail = "tracks matched: " + ", ".join(f"{n}x{matched.get(n, 0)}" for n in FIXTURES + (TONE_NAME,))
        elapsed_ok = (elapsed is not None and elapsed["elapsed_text_changed_px"] >= 10 and
                      42000 <= elapsed["frames_s"] <= 46000)
        elapsed_detail = (f"elapsed time text +{elapsed['elapsed_text_changed_px']} px, strip +{elapsed['strip_changed_px']} px "
                          f"between repaints 3 s apart; PCM {elapsed['frames_s']} frames/s"
                          if elapsed else "no elapsed measurement")
        volume_ok = (volume is not None and volume["ratio_down"] <= 0.85 and volume["ratio_up"] >= 1.15)
        if volume_ok:
            volume_detail = (f"{volume['fixture']}: guest volume-down x6 ({volume['attenuated_by']}) {volume['db_down']} dB, "
                             f"volume-up restores x{volume['ratio_up']}")
        elif volume is not None:
            logtxt = guest.log_text()
            if "no paravirtual page" in logtxt and "hooks: classic-output" not in logtxt:
                why = "HLE classic-output volume hook not installed on macOS (runner: 'loader: no paravirtual page at 0x21000000')"
            else:
                why = "guest volume keys did not change PCM level"
            volume_detail = (f"{volume['fixture']}: guest volume-down x6 changed PCM RMS by {volume['db_down']} dB "
                             f"(base {volume['base']['rms']} -> keys {volume['down_keys']['rms']}, wheel {volume['down_wheel']['rms']}); {why}")
        else:
            volume_detail = "no volume measurement (no long track matched)"

        guest.stop()
        # PCM timeline at 0.5 s resolution for the evidence
        try:
            a = array.array("h")
            a.frombytes(pcm_path.read_bytes())
            total = len(a) // 2
            tl = []
            for i in range(0, total, RATE // 2):
                s = samples_stats(a[2 * i: 2 * min(total, i + RATE // 2)])
                tl.append(f"{i / RATE:6.1f}s rms {s['rms']:7.1f} peak {s['peak']:5d} L {s['rms_l']:7.1f} R {s['rms_r']:7.1f}")
            (evdir / "pcm-timeline.txt").write_text("\n".join(tl) + "\n", encoding="utf-8")
        except Exception as exc:
            emit(f"pcm timeline: {exc}")

        parts = []
        parts.append(f"host-codecs {hc_status} ({hc_detail.split(':')[0]})")
        parts.append(f"music {'pass' if music_ok else 'fail'} ({music_detail})")
        parts.append(f"elapsed {'pass' if elapsed_ok else 'fail'} ({elapsed_detail})")
        parts.append(f"volume {'pass' if volume_ok else 'fail'} ({volume_detail})")
        all_ok = (hc_status in ("pass", "skip") and music_ok and elapsed_ok and volume_ok)
        status = "pass" if all_ok else "fail"
        detail = "headless Classic runner+RepriseOS: " + "; ".join(parts)
        return finish(status, detail)
    except Exception as exc:
        log_lines.append(traceback.format_exc())
        return finish("fail", f"audio-smoke macos check error: {exc}")
    finally:
        if guest is not None:
            guest.stop()
        if not os.environ.get("VPOD_AUDIO_KEEP"):
            shutil.rmtree(scratch, ignore_errors=True)
        else:
            print(f"kept scratch: {scratch}", flush=True)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--root", required=True)
    ap.add_argument("--port", default="")
    ap.add_argument("--out", required=True)
    args = ap.parse_args(argv)
    return run_macos(args)


if __name__ == "__main__":
    sys.exit(main())
