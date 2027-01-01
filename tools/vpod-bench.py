#!/usr/bin/env python3
# vpod-bench: the repeatable performance-parity benchmark matrix for the
# Classic guest, headless.
#
# Boots the production runner (the same runner the front ends start), drives
# it through UI scenarios over the stdin/fifo contract, measures
# per-scenario latency, settle, frames and fps from the frame stream, and
# saves PNG snapshots. Prints a table and writes a JSON report next to the
# run dir.
#
# What each column means:
#   latency_ms  first key byte -> first frame that differs from the frame
#               present at send time (key -> visible change). Empty for
#               scenarios that send no keys.
#   settle_ms   first change -> last change in the scenario window (how
#               long the visual change took to finish). For a no-key
#               scenario (boot) this is the window's total visual churn.
#   frames      presents in the window (first change -> 500 ms after the
#               last change, plus the repeated presents inside it).
#   fps         frames / window duration.
#   keylog_ms   the runner's own "key: present X ms after the key" line
#               (KEY_LOG=1): key -> next present, even a repeat frame. This
#               is the runner's ground truth; latency_ms is what the user
#               sees. They can differ when the guest presents an unchanged
#               frame.
#
# The input contract (measured; see firmware/runner/s5l8702.c and
# machine.c poll_input):
#   keys go to runner STDIN. A lone button press must ride a wheel touch
#   first ('T' then the button); Select uses the click path (' ' or '\n');
#   'C' is the hold path (60 ms minimum press, MIN_WHEEL_PRESS_US) and a
#   short 'C'+'c' is debounced away. Wheel steps 'e'/'q' need ~90 ms apart,
#   and wheel and select never go in one burst (select overtakes queued
#   detents).
#
# Plan JSON: a list of scenarios, each
#   {"name": "boot", "at": 0, "window": 30}                  # no keys: boot
#   {"name": "home-music", "at": 20, "keys": "e ", "snapshot_after": true}
#   "at" is seconds since runner start. "keys" is a string of stdin bytes
#   sent with "gap" ms between them (default 90). A wake scenario:
#   {"name": "wake", "at": 40, "wait_event": "backlight_off",
#    "wake_keys": "T ", "window": 12, "snapshot_after": true} — keepalive
#   stops at "at" so the guest can park, the scenario waits for the
#   backlight-off event, then sends wake_keys and measures key -> frame.
#
# Usage:
#   python3 tools/vpod-bench.py --runner /path/runner-host \
#       --body /path/reprise.bin --disk /path/disk.img \
#       --staged /path/staged-firmware --plan tools/vpod-bench-plan.json \
#       --seconds 90 --out /tmp/vpod-bench/run
# The bench never writes the disk unless --write is given (DISK_WRITE=1);
# --overlay adds VDISK_OVERLAY so guest writes land there instead.
# Knobs for the other matrix arms: --throttle-read/--throttle-write set
# VDISK_THROTTLE_READ/WRITE, --clock-scale sets VPOD_CLOCK_SCALE,
# --cpu-percent sets VPOD_CPU_BUDGET_PERCENT, --emu-mode sets VPOD_EMU_MODE,
# --ram sets VPOD_CLASSIC_RAM_MB (default 96).
# Power: --power <power.json> (PODIUM_POWER_JSON); a default "80 %
# discharging" stub is created when the file does not exist.
#
# Building the inputs on macOS (what platform/macos/build.sh does for the app):
#   runner-host: cd vpod-port/firmware/runner && cc -O3 -g -std=gnu99
#     -D_FILE_OFFSET_BITS=64 -DVPOD_HOST_AUDIOTOOLBOX -I. acc.c armemu.c cable.c
#     cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c
#     dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c
#     dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c
#     jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c s5l8702.c
#     uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c
#     vcpu.c vdisk.c video.c vpu.c -lpthread -lm -framework AudioToolbox
#     -o runner-host
#   disk seed: python3 vpod-linux/tools/make-firmware-disk.py disk.img
#     --minimal-data --rvx vpod-port/firmware/guest/classic-2.0.5/extensions
#     (mkfs.fat lives in /opt/homebrew/sbin — add it to PATH), or clone the
#     app's own platform/macos/.build/disk.img with `cp -c` and run against the
#     copy. staged firmware: the app's .build/staged-firmware (reprise.bin,
#     osos.bin, extensions/, Firmware-38.9.0.5).

import json
import os
import select
import struct
import subprocess
import sys
import threading
import time
import zlib
from collections import deque

FRAME_MAGIC = 0x31465049   # "IPF1"
EVENT_MAGIC = 0x31455049   # "IPE1"
HEADER = 16
EV_BACKLIGHT = 3           # value 0 = dark, 1..32 = brightness level
EV_CLICK = 1               # piezo click
EV_PLAYSTATE = 10          # 1 playing, 0 paused/stopped
WINDOW_AFTER_CHANGE = 0.5  # a window ends 500 ms after the last change


def now():
    return time.perf_counter()


def rgb565_png(path, w, h, pixels):
    """Write one RGB565 frame as a PNG."""
    rowsize = w * 3
    raw = bytearray()
    off = 0
    for _ in range(h):
        raw.append(0)
        row = bytearray(rowsize)
        j = 0
        for _ in range(w):
            v = pixels[off] | (pixels[off + 1] << 8)
            r = (v >> 11) & 0x1F
            g = (v >> 5) & 0x3F
            b = v & 0x1F
            row[j] = (r << 3) | (r >> 2)
            row[j + 1] = (g << 2) | (g >> 4)
            row[j + 2] = (b << 3) | (b >> 2)
            off += 2
            j += 3
        raw += row

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    out += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(out)


class Reader(threading.Thread):
    """Reads frames.fifo and records the frame timeline.

    Timeline entries: (t, seq, changed) where changed is 0/1 (frame
    identical to the previous present) or -1 (the first frame). The last 8
    frames stay in memory so snapshots can be taken after the fact. Events
    go to their own list and set backlight_off/on.
    """

    def __init__(self, fifo_path):
        super().__init__(daemon=True)
        self.fifo_path = fifo_path
        self.timeline = []                 # (t, seq, changed)
        self.recent = deque(maxlen=8)      # (t, seq, w, h, pixels)
        self.events = []                   # (t, kind, value)
        self.prev_hash = None
        self.stop = False
        self.got_frame = threading.Event()
        self.backlight_off = threading.Event()
        self.backlight_on = threading.Event()
        self.first_frame_at = None
        self.first_seq = None
        self.fd = None
        self.debug = {"reads": 0, "read_bytes": 0, "resyncs": 0, "eofs": 0,
                      "events": 0, "frames": 0, "select_timeouts": 0}

    def run(self):
        buf = b""
        quiet = 0.0
        while not self.stop:
            if self.fd is None:
                if self.stop:
                    break
                try:
                    self.fd = os.open(self.fifo_path, os.O_RDONLY | os.O_NONBLOCK)
                    quiet = 0.0
                except OSError:
                    time.sleep(0.02)
                    continue
            try:
                r, _, _ = select.select([self.fd], [], [], 0.25)
            except (OSError, ValueError):
                self.fd = None
                continue
            if not r:
                # No writer data. The runner re-creates the pipe (unlink +
                # mkfifo) at startup, so a reader holding a stale inode never
                # sees anything: when the path's inode changed, reopen.
                self.debug["select_timeouts"] += 1
                quiet += 0.25
                if quiet >= 1.0:
                    try:
                        st = os.stat(self.fifo_path)
                        if os.fstat(self.fd).st_ino != st.st_ino:
                            os.close(self.fd)
                            self.fd = None
                    except OSError:
                        pass
                    quiet = 0.0
                continue
            quiet = 0.0
            try:
                chunk = os.read(self.fd, 1 << 20)
            except OSError:
                try:
                    os.close(self.fd)
                except OSError:
                    pass
                self.fd = None
                continue
            if not chunk:
                # All writers closed: the runner is gone or restarted.
                self.debug["eofs"] += 1
                try:
                    os.close(self.fd)
                except OSError:
                    pass
                self.fd = None
                continue
            buf += chunk
            self.debug["reads"] += 1
            self.debug["read_bytes"] += len(chunk)
            t = now()
            while len(buf) >= HEADER:
                magic = struct.unpack("<I", buf[0:4])[0]
                w = struct.unpack("<H", buf[4:6])[0]
                h = struct.unpack("<H", buf[6:8])[0]
                seq = struct.unpack("<I", buf[8:12])[0]
                if magic == EVENT_MAGIC:
                    kind = struct.unpack("<H", buf[4:6])[0]
                    value = struct.unpack("<I", buf[8:12])[0]
                    self.events.append((t, kind, value))
                    self.debug["events"] += 1
                    if kind == EV_BACKLIGHT:
                        if value == 0:
                            self.backlight_off.set()
                            self.backlight_on.clear()
                        else:
                            self.backlight_on.set()
                            self.backlight_off.clear()
                    buf = buf[HEADER:]
                    continue
                if magic != FRAME_MAGIC:
                    self.debug["resyncs"] += 1
                    buf = buf[1:]              # resync
                    continue
                need = HEADER + w * h * 2
                if len(buf) < need:
                    break
                pixels = buf[HEADER:need]
                buf = buf[need:]
                changed = self._diff(pixels)
                self.timeline.append((t, seq, changed))
                self.recent.append((t, seq, w, h, pixels))
                if self.first_frame_at is None:
                    self.first_frame_at = t
                    self.first_seq = seq
                self.got_frame.set()

    def _diff(self, pixels):
        h = zlib.crc32(pixels)
        if self.prev_hash is None:
            self.prev_hash = h
            return -1
        changed = h != self.prev_hash
        self.prev_hash = h
        return 1 if changed else 0

    def snapshot(self, t, path):
        """Save the newest frame at or before host time t (or the first)."""
        best = None
        for fr in self.recent:
            if fr[0] <= t:
                best = fr
            else:
                break
        if best is None and self.recent:
            best = self.recent[-1]
        if best is None:
            return False
        _, _, w, h, px = best
        rgb565_png(path, w, h, px)
        return True

    def changes_after(self, t_end):
        return [e for e in self.timeline if e[0] <= t_end]


class Bench:
    def __init__(self, args):
        self.args = args
        self.out = os.path.abspath(args["out"])
        os.makedirs(self.out, exist_ok=True)
        self.tmp = os.path.join(self.out, "runner")
        os.makedirs(self.tmp, exist_ok=True)
        self.acc = os.path.join(self.tmp, "accessory")
        os.makedirs(self.acc, exist_ok=True)
        self.fifo = os.path.join(self.tmp, "frames.fifo")
        self.power_json = args.get("power") or os.path.join(self.out, "power.json")
        self.log_path = os.path.join(self.tmp, "runner.log")
        self.scenarios = []
        self.keylog = []
        self.started = None
        self.lock = threading.Lock()
        self.bursting = False
        self.quiet_until = 0.0
        self.stop_ka = False

    def boot(self):
        env = dict(os.environ)
        env.update({
            "VPOD_MACHINE": "classic",
            "VPOD_CLASSIC_RAM_MB": str(self.args.get("ram", 96)),
            "VPOD_USB_VBUS": "0",
            "CLICKER": "1",
            "HIBERNATE_ON_EOF": "0",
            "KEY_LOG": "1",
            "AUDIO_OUT": "/dev/null",
            "RUNNER_TMP": self.tmp + "/",
            "FRAMES_FIFO": self.fifo,
            "PODIUM_POWER_JSON": self.power_json,
            "PODIUM_ACCESSORY_DIR": self.acc,
            "VPOD_DISK": self.args["disk"],
        })
        if self.args.get("staged"):
            env["VPOD_ROOT"] = self.args["staged"]
        if self.args.get("data"):
            env["VPOD_DATA_DIR"] = self.args["data"]
        if self.args.get("trace"):
            env["WHEEL_TRACE"] = "1"
        for arg, envname in (("emu_mode", "VPOD_EMU_MODE"),
                             ("write", "DISK_WRITE"),
                             ("overlay", "VDISK_OVERLAY"),
                             ("throttle_read", "VDISK_THROTTLE_READ"),
                             ("throttle_write", "VDISK_THROTTLE_WRITE"),
                             ("clock_scale", "VPOD_CLOCK_SCALE"),
                             ("cpu_percent", "VPOD_CPU_BUDGET_PERCENT")):
            v = self.args.get(arg)
            if v:
                env[envname] = str(v)
        if not os.path.exists(self.power_json):
            with open(self.power_json, "w") as f:
                f.write('{"battery":{"enabled":true,"has_battery":true,'
                        '"external_power":false,"charging":false,'
                        '"full_latched":false,"percent":80,'
                        '"status":"Discharging"}}')
        self.logf = open(self.log_path, "wb", buffering=0)
        self.proc = subprocess.Popen(
            [self.args["runner"], self.args["body"], self.args["disk"]],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=self.logf,
            env=env, cwd=self.out)
        self.reader = Reader(self.fifo)
        self.reader.start()
        self.started = now()

    def send(self, keys, gap):
        for k in keys:
            self.proc.stdin.write(k.encode())
            self.proc.stdin.flush()
            if gap:
                time.sleep(gap / 1000.0)

    def keepalive(self, gap_s, stop_at):
        """'T' touches every gap_s; skipped while a burst runs or the plan
        asks for a quiet window (quiet_until), so the guest can park."""
        while not self.stop_ka and now() < stop_at:
            t = now()
            if t < self.quiet_until:
                time.sleep(min(0.05, self.quiet_until - t))
                continue
            with self.lock:
                if self.bursting:
                    time.sleep(0.05)
                    continue
                self.send("T", 0)
            time.sleep(gap_s)

    def run_plan(self, plan):
        t0 = self.started
        ka = self.args.get("keepalive", 1.8)
        if ka:
            threading.Thread(target=self.keepalive,
                             args=(ka, t0 + self.args["seconds"]),
                             daemon=True).start()
        for sc in plan:
            name = sc["name"]
            at = sc["at"]
            t_send = t0 + at
            wait_for = sc.get("wait_event")
            if wait_for:
                self.quiet_until = t_send - sc.get("pre_blank", 0)
                while now() < t_send:
                    time.sleep(0.01)
                ok = self.reader.backlight_off.wait(
                    timeout=max(1.0, sc.get("wait_timeout", 40)))
                if not ok:
                    self.scenarios.append({"name": name, "status": "no-blank"})
                    continue
                t_send = now()
                keys = sc.get("wake_keys", "T ")
                window = sc.get("window", 12.0)
                with self.lock:
                    self.bursting = True
                    self.send(keys, sc.get("gap", 90))
                while now() < t_send + window:
                    time.sleep(0.01)
                self.bursting = False
                self.quiet_until = now() + 1.2
                self.scenarios.append(self.measure(name, t_send, keys, window, sc))
            else:
                while now() < t_send:
                    time.sleep(0.01)
                keys = sc.get("keys", "")
                window = sc.get("window", 12.0)
                burst_end = t_send
                if keys:
                    with self.lock:
                        self.bursting = True
                        self.send(keys, sc.get("gap", 90))
                        burst_end = now()
                    self.quiet_until = now() + 1.2
                while now() < t_send + window:
                    time.sleep(0.01)
                self.bursting = False
                self.scenarios.append(self.measure(name, t_send, keys, window, sc))
            if sc.get("snapshot_before"):
                self.reader.snapshot(t_send,
                                     os.path.join(self.out, f"shot-{name}-before.png"))
            if sc.get("snapshot_after"):
                self.reader.snapshot(now(),
                                     os.path.join(self.out, f"shot-{name}-after.png"))
        self.stop_ka = True
        self.reader.stop = True

    def parse_keylog(self):
        self.keylog = []
        try:
            with open(self.log_path, "r", errors="replace") as f:
                for line in f:
                    if line.startswith("key: present "):
                        try:
                            self.keylog.append(int(line.split()[2]))
                        except (ValueError, IndexError):
                            pass
        except FileNotFoundError:
            pass

    def measure(self, name, t_send, keys, window, sc):
        tl = self.reader.timeline
        changes = [e for e in tl if e[0] >= t_send and e[2] > 0]
        end = t_send + window
        changes = [e for e in changes if e[0] <= end]
        m = {"name": name}
        if changes:
            first, last = changes[0], changes[-1]
            m["settle_ms"] = round((last[0] - first[0]) * 1000, 1)
            n = sum(1 for e in tl if first[0] <= e[0] <= last[0] + WINDOW_AFTER_CHANGE)
            m["frames"] = n
            span = last[0] - first[0] + WINDOW_AFTER_CHANGE
            m["fps"] = round(n / span, 1) if span > 0 else None
        else:
            m["settle_ms"] = None
            m["frames"] = 0
            m["fps"] = None
        if keys:
            m["latency_ms"] = (round((changes[0][0] - t_send) * 1000, 1)
                               if changes else None)
        if sc.get("snapshot_after"):
            pass
        return m

    def finish(self):
        self.parse_keylog()
        timeline = [(round(t - self.started, 4), seq, ch)
                    for (t, seq, ch) in self.reader.timeline]
        self.proc.terminate()
        try:
            self.proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.logf.close()
        boot = {}
        if self.reader.first_frame_at is not None:
            boot = {
                "first_frame_ms": round((self.reader.first_frame_at - self.started) * 1000, 1),
                "first_seq": self.reader.first_seq,
            }
        rep = {
            "runner": self.args["runner"],
            "ram_mb": self.args.get("ram", 96),
            "boot": boot,
            "scenarios": self.scenarios,
            "keylog_ms": self.keylog,
            "timeline": timeline if self.args.get("debug") else None,
            "reader_debug": self.reader.debug,
            "backlight_events": len([e for e in self.reader.events
                                     if e[1] == EV_BACKLIGHT]),
        }
        path = os.path.join(self.out, "report.json")
        with open(path, "w") as f:
            json.dump(rep, f, indent=1)
        return rep


def print_table(rep):
    rows = rep["scenarios"]
    if not rows:
        print("no scenarios ran")
        return
    print(f"{'scenario':<28} {'lat_ms':>8} {'settle_ms':>9} {'frames':>6} {'fps':>6}")
    for r in rows:
        print(f"{r.get('name', '?'):<28} "
              f"{str(r.get('latency_ms')):>8} "
              f"{str(r.get('settle_ms')):>9} "
              f"{str(r.get('frames')):>6} "
              f"{str(r.get('fps')):>6}"
              f"{'  ' + r['status'] if 'status' in r else ''}")
    if rep["keylog_ms"]:
        print("keylog_ms (runner ground truth):", rep["keylog_ms"][:40])
    if rep["boot"]:
        print("boot:", rep["boot"])


def main(argv):
    import argparse
    p = argparse.ArgumentParser(description="vpod-bench: headless benchmark matrix")
    p.add_argument("--runner", required=True)
    p.add_argument("--body", required=True)
    p.add_argument("--disk", required=True)
    p.add_argument("--staged", help="staged firmware dir (VPOD_ROOT)")
    p.add_argument("--data", help="data dir (VPOD_DATA_DIR)")
    p.add_argument("--plan", default=None)
    p.add_argument("--seconds", type=float, default=90)
    p.add_argument("--out", default="/tmp/vpod-bench/run")
    p.add_argument("--ram", type=int, default=96)
    p.add_argument("--keepalive", type=float, default=1.8,
                   help="keepalive touch interval in seconds (0 = off)")
    p.add_argument("--write", action="store_true", help="DISK_WRITE=1")
    p.add_argument("--overlay", help="VDISK_OVERLAY path")
    p.add_argument("--power", help="PODIUM_POWER_JSON path")
    p.add_argument("--throttle-read", help="VDISK_THROTTLE_READ value")
    p.add_argument("--throttle-write", help="VDISK_THROTTLE_WRITE value")
    p.add_argument("--clock-scale", help="VPOD_CLOCK_SCALE value")
    p.add_argument("--cpu-percent", help="VPOD_CPU_BUDGET_PERCENT value")
    p.add_argument("--emu-mode", help="VPOD_EMU_MODE (augmented|accurate)")
    p.add_argument("--trace", action="store_true", help="WHEEL_TRACE=1 (runner wheel packets)")
    p.add_argument("--no-run", action="store_true",
                   help="print the plan and exit")
    p.add_argument("--debug", action="store_true",
                   help="include the full frame timeline in report.json")
    a = vars(p.parse_args(argv))
    plan_path = a["plan"] or os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "vpod-bench-plan.json")
    with open(plan_path) as f:
        plan = json.load(f)
    if a["no_run"]:
        for sc in plan:
            print(sc)
        return
    b = Bench(a)
    b.boot()
    b.run_plan(plan)
    rep = b.finish()
    print_table(rep)
    print("report:", os.path.join(b.out, "report.json"))


if __name__ == "__main__":
    main(sys.argv[1:])
