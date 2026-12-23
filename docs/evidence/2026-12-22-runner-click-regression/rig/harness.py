#!/usr/bin/env python3
"""Run one isolated Classic guest click regression test in the Colima VM.

This is evidence harness code, not product code.  It copies a prepared disk,
starts the given host runner in a disposable privileged container, reads the
runner's frame/event FIFO, sends scheduled keys, saves checkpoint frames, and
writes summary.json beside the runner log and PCM capture.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import select
import shutil
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

FRAME_MAGIC = 0x31465049       # IPF1
EVENT_MAGIC = 0x31455049       # IPE1
HEADER = 16
W, H = 320, 240


def rgb565_lut() -> list[bytes]:
    out = []
    for p in range(65536):
        r = (p >> 11) & 0x1F
        g = (p >> 5) & 0x3F
        b = p & 0x1F
        out.append(bytes((r * 255 // 31, g * 255 // 63, b * 255 // 31)))
    return out


LUT = rgb565_lut()


def write_ppm(path: Path, payload: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("wb") as f:
        f.write(b"P6\n320 240\n255\n")
        f.write(b"".join(LUT[int.from_bytes(payload[i:i + 2], "little")]
                         for i in range(0, len(payload), 2)))


class StreamReader(threading.Thread):
    def __init__(self, fifo: Path, stop: threading.Event, events: dict, lock: threading.Lock):
        super().__init__(daemon=True)
        self.fifo = fifo
        self.stop = stop
        self.events = events
        self.lock = lock
        self.latest: bytes | None = None
        self.latest_seq = 0
        self.latest_at = None
        self.frames = 0
        self.clicks: list[float] = []
        self.event_counts: dict[str, int] = {}
        self.fd: int | None = None
        self.error: str | None = None

    def snapshot(self):
        with self.lock:
            return self.latest, self.latest_seq, self.latest_at

    def run(self) -> None:
        try:
            deadline = time.monotonic() + 90
            while not self.fifo.exists():
                if self.stop.is_set() or time.monotonic() > deadline:
                    return
                time.sleep(0.02)
            while True:
                try:
                    self.fd = os.open(str(self.fifo), os.O_RDONLY | os.O_NONBLOCK)
                    break
                except OSError:
                    if self.stop.is_set() or time.monotonic() > deadline:
                        return
                    time.sleep(0.02)
            buf = bytearray()
            pending = None  # (magic/type, width, height, seq, payload_len)
            while not self.stop.is_set():
                ready, _, _ = select.select([self.fd], [], [], 0.1)
                if ready:
                    try:
                        chunk = os.read(self.fd, 1 << 20)
                    except OSError:
                        chunk = b""
                    if chunk:
                        buf.extend(chunk)
                    else:
                        # No writer yet? select may report HUP; wait briefly.
                        time.sleep(0.02)
                while True:
                    if pending is None:
                        if len(buf) < HEADER:
                            break
                        magic, w, h, seq = struct.unpack_from("<IHHI", buf, 0)
                        if magic == EVENT_MAGIC:
                            kind, value = struct.unpack_from("<H2xI", buf, 4)
                            del buf[:HEADER]
                            t = time.monotonic()
                            with self.lock:
                                key = f"{kind}:{value}"
                                self.event_counts[key] = self.event_counts.get(key, 0) + 1
                            if kind == 1:  # FRAMEOUT_EVENT_CLICK
                                with self.lock:
                                    self.clicks.append(t - self.events["_start"])
                            continue
                        if magic != FRAME_MAGIC or w != W or h != H:
                            raise RuntimeError(f"bad frame/event header magic={magic:#x} {w}x{h}")
                        pending = (w, h, seq, w * h * 2)
                        del buf[:HEADER]
                    _, _, seq, plen = pending
                    if len(buf) < plen:
                        break
                    payload = bytes(buf[:plen])
                    del buf[:plen]
                    pending = None
                    t = time.monotonic()
                    with self.lock:
                        self.frames += 1
                        self.latest = payload
                        self.latest_seq = seq
                        self.latest_at = t - self.events["_start"]
        except Exception as exc:  # keep error in summary
            self.error = repr(exc)
        finally:
            if self.fd is not None:
                try:
                    os.close(self.fd)
                except OSError:
                    pass


def highlight_band(payload: bytes | None) -> tuple[int, int] | None:
    """Return the (top, bottom) rows of the blue selection bar in the left list."""
    if payload is None or len(payload) < W * H * 2:
        return None
    hits = []
    for y in range(20, H):
        cnt = 0
        row_off = y * W * 2
        for x in range(0, 152, 2):
            px = payload[row_off + x * 2] | (payload[row_off + x * 2 + 1] << 8)
            r = ((px >> 11) & 31) * 255 // 31
            g = ((px >> 5) & 63) * 255 // 63
            b = (px & 31) * 255 // 31
            if b > g + 40 and b > r + 80:
                cnt += 1
        if cnt >= 15:
            hits.append(y)
    if not hits:
        return None
    # Group contiguous rows and use the widest band.
    bands = []
    start = prev = hits[0]
    for y in hits[1:]:
        if y == prev + 1:
            prev = y
        else:
            bands.append((start, prev))
            start = prev = y
    bands.append((start, prev))
    return max(bands, key=lambda b: b[1] - b[0])


def main_menu_row(payload: bytes | None) -> int | None:
    band = highlight_band(payload)
    if not band:
        return None
    center = (band[0] + band[1]) / 2.0
    return int(round((center - 32.5) / 24.875))


def parse_log(log_path: Path) -> dict:
    text = log_path.read_text(errors="replace") if log_path.exists() else ""
    lines = text.splitlines()
    presents = []
    irq_totals = 0
    irq_per_line = {}
    log_audio_kb = 0
    final_st = None
    for line in lines:
        if line.startswith("st "):
            final_st = line
            m = re.search(r"\birq=(\d+)", line)
            if m:
                final_irq = int(m.group(1))
            m = re.search(r"\bgt=(\d+)ms", line)
            if m:
                final_guest_ms = int(m.group(1))
        m = re.search(r"\bpresents\s+(\d+)", line)
        if m:
            presents.append(int(m.group(1)))
        m = re.search(r"\baudio\s+(\d+)\s+KB", line)
        if m:
            log_audio_kb = int(m.group(1))
        if line.startswith("irqs:"):
            for n, v in re.findall(r"L(\d+)=(\d+)", line):
                irq_per_line[n] = irq_per_line.get(n, 0) + int(v)
                irq_totals += int(v)
    fatal = [l for l in lines if re.search(r"FATAL|PANIC", l)]
    abort = [l for l in lines if re.search(r"data abort|software reset|cannot interpret", l)]
    stops = [l for l in lines if l.startswith("stop:")]
    returns = [l for l in lines if l.startswith("runner exit ")]
    return {
        "log_lines": len(lines),
        "presents_max": max(presents) if presents else None,
        "presents_last": presents[-1] if presents else None,
        "final_st": final_st,
        "final_irq": final_irq,
        "final_guest_ms": final_guest_ms,
        "irq_report_sum": irq_totals,
        "irq_report_by_line": dict(sorted(irq_per_line.items(), key=lambda kv: int(kv[0]))),
        "log_audio_kb": log_audio_kb,
        "fatal_count": len(fatal),
        "fatal_lines": fatal[:5],
        "abort_count": len(abort),
        "abort_lines": abort[:5],
        "stops": stops,
        "runner_exit_lines": returns,
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--runner", required=True, help="path inside /tmp/click-regression")
    ap.add_argument("--body", required=True, help="path inside /tmp/click-regression")
    ap.add_argument("--disk-source", help="VM host path to copy to run disk (default: use --disk directly)")
    ap.add_argument("--disk", help="VM host path to copy to run disk if no disk-source; or direct if --no-copy")
    ap.add_argument("--rockbox-view-dir", help="VM host path to a rockbox view (drive.img + view/)")
    ap.add_argument("--no-copy", action="store_true")
    ap.add_argument("--plan", required=True, help="JSON plan path on the VM host")
    ap.add_argument("--env", action="append", default=[], help="extra KEY=VALUE environment for runner")
    ap.add_argument("--out", default="/tmp/click-regression/results")
    args = ap.parse_args()

    root = Path("/tmp/click-regression")
    run_dir = root / "runs" / args.name
    out_dir = Path(args.out) / args.name
    if run_dir.exists():
        shutil.rmtree(run_dir)
    if out_dir.exists():
        shutil.rmtree(out_dir)
    run_dir.mkdir(parents=True)
    out_dir.mkdir(parents=True)

    disk_path = run_dir / "disk.img"
    rockbox_env = {}
    rockbox_disk_source = None
    if args.rockbox_view_dir:
        rb = Path(args.rockbox_view_dir)
        shutil.copyfile(rb / "drive.img", run_dir / "drive.img")
        shutil.copyfile(rb / "view" / "rockbox-view.img", run_dir / "rockbox-view.img")
        view_size = int((rb / "view" / "rockbox-view.size").read_text().strip())
        extents = run_dir / "rockbox.extents"
        extents.write_text(
            "# Generated per run from the base Rockbox view.\n"
            f"0 8 {run_dir / 'rockbox-view.img'} 0 w\n"
            f"8 {view_size // 512 - 8} {run_dir / 'drive.img'} 8 w\n")
        disk_path = run_dir / "rockbox-view.img"
        rockbox_disk_source = str(rb)
        rockbox_env = {
            "PODIUM_DISK_VIEW": "1",
            "PODIUM_DISK_BYTES": str(view_size),
            "DISK_EXTENTS": str(extents),
            "DISK_WRITE": "1",
        }
    elif args.no_copy:
        disk_path = Path(args.disk)
    else:
        src = Path(args.disk_source or args.disk)
        shutil.copyfile(src, disk_path)

    plan = json.loads(Path(args.plan).read_text())
    steps = sorted(plan["steps"], key=lambda s: float(s["at"]))
    total = float(plan.get("total_seconds", 150))

    env = {
        "RUNNER_TMP": str(run_dir) + "/",
        "VPOD_MACHINE": "classic",
        "VPOD_CLASSIC_RAM_MB": "96",
        "PODIUM_USB_CABLE": "0",
        "PODIUM_GUID": "000A2700137F2820",
        "AUDIO_OUT": str(run_dir / "audio.pcm"),
    }
    env.update(rockbox_env)
    for item in args.env:
        k, _, v = item.partition("=")
        env[k] = v

    cname = "clickreg-" + args.name
    # Ensure no stale container with this exact test name exists.
    subprocess.run(["docker", "rm", "-f", cname], stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
    cmd = [
        "docker", "run", "--rm", "--privileged", "--network", "none", "-i",
        "--name", cname,
        "--tmpfs", "/run/podium:rw,mode=1777",
        "-v", "/tmp/click-regression:/tmp/click-regression",
        "-w", "/tmp/click-regression",
    ]
    for k, v in env.items():
        cmd += ["-e", f"{k}={v}"]
    cmd += [
        "ubuntu:24.04", "timeout", "-s", "TERM", str(int(total)),
        args.runner, args.body, str(disk_path),
    ]

    log_path = out_dir / "runner.log"
    events = {"_start": 0.0}
    lock = threading.Lock()
    stop = threading.Event()
    reader = StreamReader(run_dir / "frames.fifo", stop, events, lock)
    keys_sent = []
    markers = []
    shots = []

    with log_path.open("wb") as logf:
        t0 = time.monotonic()
        events["_start"] = t0
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                stderr=logf, cwd=str(root))
        reader.start()
        try:
            for step in steps:
                at = float(step["at"])
                while True:
                    now = time.monotonic() - t0
                    left = at - now
                    if left <= 0:
                        break
                    if proc.poll() is not None:
                        left = 0
                        break
                    time.sleep(min(left, 0.05))
                if proc.poll() is not None:
                    break
                action = step["action"]
                now = time.monotonic() - t0
                if action == "shot":
                    payload, seq, seq_at = reader.snapshot()
                    label = step["label"]
                    if payload is not None:
                        p = out_dir / "shots" / (label + ".ppm")
                        write_ppm(p, payload)
                        shots.append({"label": label, "at": round(now, 3),
                                      "seq": seq, "frame_at": round(seq_at, 3),
                                      "file": str(p)})
                    else:
                        shots.append({"label": label, "at": round(now, 3), "seq": None})
                elif action == "mark":
                    markers.append({"label": step["label"], "at": round(now, 3)})
                elif action == "wait_frames":
                    threshold = int(step.get("frames", 10))
                    limit = now + float(step.get("timeout", 90))
                    while proc.poll() is None and reader.frames < threshold and time.monotonic() - t0 < limit:
                        time.sleep(0.05)
                    markers.append({"label": step.get("label", "wait_frames"),
                                    "at": round(time.monotonic() - t0, 3),
                                    "frames": reader.frames})
                elif action == "delay":
                    seconds = float(step.get("seconds", 0.5))
                    deadline = time.monotonic() + seconds
                    while proc.poll() is None and time.monotonic() < deadline:
                        time.sleep(0.05)
                elif action == "wait_new_frame":
                    start_frames = reader.frames
                    limit = time.monotonic() + float(step.get("timeout", 12))
                    while proc.poll() is None and reader.frames <= start_frames and time.monotonic() < limit:
                        time.sleep(0.05)
                    quiet_until = time.monotonic() + float(step.get("quiet", 0.8))
                    while proc.poll() is None and time.monotonic() < quiet_until:
                        time.sleep(0.05)
                    markers.append({"label": step.get("label", "new_frame"),
                                    "at": round(time.monotonic() - t0, 3),
                                    "frames": reader.frames})
                elif action == "wait_stable":
                    quiet = float(step.get("quiet", 2.0))
                    min_new = int(step.get("min_new", 0))
                    limit = time.monotonic() + float(step.get("timeout", 40))
                    start_frames = reader.frames
                    last_frames = reader.frames
                    last_change = time.monotonic()
                    while proc.poll() is None and time.monotonic() < limit:
                        time.sleep(0.05)
                        if reader.frames != last_frames:
                            last_frames = reader.frames
                            last_change = time.monotonic()
                        elif (reader.frames - start_frames >= min_new and
                              time.monotonic() - last_change >= quiet):
                            break
                    markers.append({"label": step.get("label", "stable"),
                                    "at": round(time.monotonic() - t0, 3),
                                    "frames": reader.frames})
                elif action == "press":
                    ch = step["key"]
                    hold = float(step.get("hold", 0.08))
                    if proc.stdin:
                        proc.stdin.write(ch.encode())
                        proc.stdin.flush()
                        keys_sent.append({"at": round(now, 3), "key": ch, "kind": "press"})
                        time.sleep(hold)
                        proc.stdin.write(ch.lower().encode())
                        proc.stdin.flush()
                        keys_sent.append({"at": round(time.monotonic() - t0, 3),
                                          "key": ch.lower(), "kind": "release"})
                elif action == "key":
                    ch = step["key"]
                    if proc.stdin:
                        proc.stdin.write(ch.encode())
                        proc.stdin.flush()
                        keys_sent.append({"at": round(now, 3), "key": ch, "kind": "key"})
                elif action == "select":
                    if proc.stdin:
                        proc.stdin.write(b" ")
                        proc.stdin.flush()
                        keys_sent.append({"at": round(now, 3), "key": " ", "kind": "select"})
                elif action == "wheel":
                    n = int(step.get("rows", 1))
                    direction = step.get("direction", "down")
                    ch = "e" if direction == "down" else "q"
                    step_delay = float(step.get("spacing", 0.7))
                    for i in range(n):
                        if proc.poll() is not None:
                            break
                        if proc.stdin:
                            proc.stdin.write(ch.encode())
                            proc.stdin.flush()
                            keys_sent.append({"at": round(time.monotonic() - t0, 3),
                                              "key": ch, "kind": "wheel",
                                              "row": i + 1})
                        if i + 1 < n:
                            time.sleep(step_delay)
                elif action == "wheel_step":
                    direction = step.get("direction", "down")
                    ch = "e" if direction == "down" else "q"
                    count = int(step.get("count", 1))
                    spacing = float(step.get("spacing", 0.2))
                    frame_timeout = float(step.get("frame_timeout", 6.0))
                    payload, seq, _ = reader.snapshot()
                    moved = 0
                    for i in range(count):
                        if proc.poll() is not None:
                            break
                        seq_before = seq
                        if proc.stdin:
                            proc.stdin.write(ch.encode())
                            proc.stdin.flush()
                            keys_sent.append({"at": round(time.monotonic() - t0, 3),
                                              "key": ch, "kind": "wheel_step",
                                              "index": i + 1})
                        deadline = time.monotonic() + spacing
                        while proc.poll() is None and time.monotonic() < deadline:
                            time.sleep(0.05)
                        limit = time.monotonic() + frame_timeout
                        while proc.poll() is None and time.monotonic() < limit:
                            payload, seq, _ = reader.snapshot()
                            if seq != seq_before:
                                moved += 1
                                break
                            time.sleep(0.05)
                        quiet_until = time.monotonic() + 0.2
                        while proc.poll() is None and time.monotonic() < quiet_until:
                            time.sleep(0.05)
                    markers.append({"label": step.get("label", "wheel_step"),
                                    "requested": count, "frames_moved": moved,
                                    "at": round(time.monotonic() - t0, 3), "frames": reader.frames})
                elif action == "goto_row":
                    target = int(step["row"])
                    direction = step.get("direction", "down")
                    ch = "e" if direction == "down" else "q"
                    spacing = float(step.get("spacing", 1.5))
                    max_detents = int(step.get("max_detents", 30))
                    frame_timeout = float(step.get("frame_timeout", 8.0))
                    detents = 0
                    payload, seq, _ = reader.snapshot()
                    current = main_menu_row(payload)
                    start_row = current
                    while (current != target and detents < max_detents and
                           proc.poll() is None):
                        seq_before = seq
                        if proc.stdin:
                            proc.stdin.write(ch.encode())
                            proc.stdin.flush()
                            keys_sent.append({"at": round(time.monotonic() - t0, 3),
                                              "key": ch, "kind": "goto_row",
                                              "target": target, "detent": detents + 1})
                        detents += 1
                        deadline = time.monotonic() + spacing
                        while proc.poll() is None and time.monotonic() < deadline:
                            time.sleep(0.05)
                        limit = time.monotonic() + frame_timeout
                        new_row = current
                        while proc.poll() is None and time.monotonic() < limit:
                            payload, seq, _ = reader.snapshot()
                            new_row = main_menu_row(payload)
                            if seq != seq_before and new_row != current:
                                break
                            time.sleep(0.05)
                        quiet_until = time.monotonic() + 0.2
                        while proc.poll() is None and time.monotonic() < quiet_until:
                            time.sleep(0.05)
                        payload, seq, _ = reader.snapshot()
                        new_row = main_menu_row(payload)
                        current = new_row
                    markers.append({"label": "goto_row", "target": target,
                                    "start_row": start_row, "row": current,
                                    "detents": detents,
                                    "at": round(time.monotonic() - t0, 3)})
                    if current != target and step.get("strict", True):
                        raise RuntimeError(f"goto_row failed: target {target}, got {current}")
                elif action == "wheel_row":
                    direction = step.get("direction", "down")
                    ch = "e" if direction == "down" else "q"
                    spacing = float(step.get("spacing", 1.5))
                    max_detents = int(step.get("max_detents", 4))
                    start_frames = reader.frames
                    sent = 0
                    while sent < max_detents and proc.poll() is None:
                        if proc.stdin:
                            proc.stdin.write(ch.encode())
                            proc.stdin.flush()
                            keys_sent.append({"at": round(time.monotonic() - t0, 3),
                                              "key": ch, "kind": "wheel_row",
                                              "row": step.get("row"),
                                              "detent": sent + 1})
                        sent += 1
                        deadline = time.monotonic() + spacing
                        while proc.poll() is None and time.monotonic() < deadline:
                            time.sleep(0.05)
                        if reader.frames > start_frames:
                            break
                    quiet_until = time.monotonic() + float(step.get("quiet", 0.8))
                    while proc.poll() is None and time.monotonic() < quiet_until:
                        time.sleep(0.05)
                    markers.append({"label": "wheel_row", "row": step.get("row"),
                                    "at": round(time.monotonic() - t0, 3),
                                    "detents": sent, "frames": reader.frames,
                                    "moved": reader.frames > start_frames})
                else:
                    raise RuntimeError(f"unknown action {action}")
            if plan.get("terminate_after_steps") and proc.poll() is None:
                proc.terminate()
            # Wait for the runner timeout / finish.
            while proc.poll() is None:
                time.sleep(0.1)
            exit_code = proc.returncode
            # Let the FIFO reader drain the final messages.
            time.sleep(1.0)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
            stop.set()
            reader.join(timeout=3)

    elapsed = time.monotonic() - t0
    clicks = reader.clicks
    deltas = [b - a for a, b in zip(clicks, clicks[1:])]
    audio_path = run_dir / "audio.pcm"
    audio_bytes = audio_path.stat().st_size if audio_path.exists() else 0
    log_metrics = parse_log(log_path)
    summary = {
        "name": args.name,
        "runner": args.runner,
        "body": args.body,
        "disk": str(disk_path),
        "disk_source": rockbox_disk_source or args.disk_source or args.disk,
        "disk_bytes": disk_path.stat().st_size if disk_path.exists() else 0,
        "total_seconds_requested": total,
        "elapsed_seconds": round(elapsed, 3),
        "container_exit_code": exit_code,
        "frames_received": reader.frames,
        "last_frame_seq": reader.latest_seq,
        "click_events": len(clicks),
        "click_event_times_s": [round(x, 3) for x in clicks],
        "click_event_min_interval_s": round(min(deltas), 3) if deltas else None,
        "click_events_under_40ms": sum(1 for d in deltas if d < 0.0399),
        "event_counts": dict(sorted(reader.event_counts.items())),
        "keys_sent": keys_sent,
        "markers": markers,
        "shots": shots,
        "audio_out_bytes": audio_bytes,
        "audio_sha256": None,
        **log_metrics,
        "reader_error": reader.error,
        "log_file": str(log_path),
        "pcm_file": str(audio_path),
    }
    (out_dir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps({
        "name": args.name,
        "exit": exit_code,
        "elapsed_s": round(elapsed, 1),
        "presents": summary["presents_max"],
        "irq": summary["final_irq"],
        "clicks": summary["click_events"],
        "click_min_s": summary["click_event_min_interval_s"],
        "audio_bytes": audio_bytes,
        "fatal": summary["fatal_count"],
        "abort": summary["abort_count"],
        "reader_error": reader.error,
    }))
    return 0


if __name__ == "__main__":
    sys.exit(main())
