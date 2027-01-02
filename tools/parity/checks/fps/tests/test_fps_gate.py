#!/usr/bin/env python3
"""Tests for the fps-gate check module (tools/parity/checks/fps-gate.sh)."""
from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
FPS_DIR = HERE.parent
REPO = HERE.parents[4]
sys.path.insert(0, str(FPS_DIR))

import fps_gate  # noqa: E402


def make_payload(seq: int, blank: bool = False) -> bytes:
    if blank:
        return b"\x00" * (fps_gate.PANEL_W * fps_gate.PANEL_H * 2)
    # 320*240 RGB565 pixels, a ramp with many distinct colours (>= 8)
    pixels = fps_gate.PANEL_W * fps_gate.PANEL_H
    vals = [(i * 7 + seq) & 0xFFFF for i in range(pixels)]
    return struct.pack("<%dH" % pixels, *vals)


def make_frame(seq: int, blank: bool = False) -> bytes:
    header = struct.pack("<IHHI", fps_gate.FRAME_MAGIC, fps_gate.PANEL_W, fps_gate.PANEL_H, seq) + b"\0" * 4
    return header + make_payload(seq, blank)


class StatsTests(unittest.TestCase):
    def test_interval_stats_matches_frame_capture(self):
        self.assertEqual(
            fps_gate.interval_stats([]),
            {"frames": 0, "fps": None, "p95_ms": None, "max_ms": None},
        )
        one = fps_gate.interval_stats([1.0])
        self.assertEqual(one["frames"], 1)
        self.assertIsNone(one["fps"])

        two = fps_gate.interval_stats([10.0, 10.1])
        self.assertEqual(two["frames"], 2)
        self.assertAlmostEqual(two["fps"], 10.0, places=6)
        self.assertAlmostEqual(two["p95_ms"], 100.0, places=3)
        self.assertAlmostEqual(two["max_ms"], 100.0, places=3)

        stamps = [0.0, 0.04, 0.08, 0.12, 0.16]
        four = fps_gate.interval_stats(stamps)
        self.assertEqual(four["frames"], 5)
        self.assertAlmostEqual(four["fps"], 25.0, places=6)
        self.assertAlmostEqual(four["p95_ms"], 40.0, places=3)
        self.assertAlmostEqual(four["max_ms"], 40.0, places=3)

    def test_phase_stats_selects_window(self):
        frames = [(0.0, 1), (0.5, 2), (1.0, 3), (1.5, 4), (2.0, 5)]
        stats = fps_gate.phase_stats(frames, 0.5, 1.5)
        self.assertEqual(stats["frames"], 3)
        self.assertAlmostEqual(stats["fps"], 2.0, places=6)

    def test_blue_band_row_detection(self):
        payload = bytearray(make_payload(1, blank=True))
        for y in range(46, 69):
            for x in range(0, 160):
                off = (y * fps_gate.PANEL_W + x) * 2
                payload[off] = 0x3F  # RGB565 0x033F: r=0, g=25, b=31 (menu selection blue)
                payload[off + 1] = 0x03
        band = fps_gate.blue_band(bytes(payload))
        self.assertEqual(band, (46, 68))
        self.assertEqual(fps_gate.row_of(band), 2)
        self.assertIsNone(fps_gate.blue_band(make_payload(1, blank=True)))

    def test_parse_sysinfo_guid(self):
        text = "BoardHwName: iPod P39\nFireWireGuid: 0x000a270012345678\n"
        self.assertEqual(fps_gate.parse_sysinfo_guid(text, "0" * 16), "000A270012345678")
        self.assertEqual(fps_gate.parse_sysinfo_guid("no guid", "000A270012345678"), "000A270012345678")


class GateTests(unittest.TestCase):
    def baseline(self, wheel=24.3, video=25.0, idle=0.0):
        return {
            "schema": fps_gate.BASELINE_SCHEMA,
            "tolerance": fps_gate.DEFAULT_TOLERANCE,
            "video_floor": fps_gate.VIDEO_FLOOR,
            "hosts": {
                "macos": {
                    "phases": {
                        "menu_idle": {"fps": idle, "frames": 0, "window_s": 4.0},
                        "wheel_scroll": {"fps": wheel, "frames": 21},
                        "video_playback": {"fps": video, "frames": 125},
                    }
                }
            },
        }

    def measured(self, wheel=24.0, video=25.05, idle_frames=0):
        return {
            "menu_idle": {"fps": 0.0, "frames": idle_frames, "window_s": 4.0},
            "wheel_scroll": {"fps": wheel, "frames": 21},
            "video_playback": {"fps": video, "frames": 125},
        }

    def test_pass_when_above_tolerance_and_floor(self):
        base = self.baseline()
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(), base)
        self.assertEqual(res["status"], "pass", res["detail"])
        self.assertEqual(res["phases"]["wheel_scroll"]["status"], "pass")
        self.assertEqual(res["phases"]["video_playback"]["status"], "pass")

    def test_fail_when_wheel_drops_below_baseline_minus_tolerance(self):
        base = self.baseline(wheel=24.3)
        # min = 24.3 * 0.7 - 1.0 = 16.01
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(wheel=16.5), base)
        self.assertEqual(res["status"], "pass")
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(wheel=12.0), base)
        self.assertEqual(res["status"], "fail")
        self.assertIn("wheel_scroll", res["detail"])

    def test_fail_when_video_below_native_floor(self):
        base = self.baseline(video=25.0)
        # floor pass threshold = 25.0 - 0.2 = 24.8
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(video=24.5), base)
        self.assertEqual(res["status"], "fail")
        self.assertIn("video_playback", res["detail"])
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(video=24.85), base)
        self.assertEqual(res["status"], "pass", res["detail"])

    def test_menu_idle_zero_passes_and_busy_idle_is_reported(self):
        base = self.baseline()
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], self.measured(idle_frames=0), base)
        self.assertEqual(res["status"], "pass")
        self.assertEqual(res["phases"]["menu_idle"]["status"], "pass")
        self.assertIn("static screen parks", res["phases"]["menu_idle"]["detail"])

    def test_missing_phase_fails_when_baseline_has_it(self):
        base = self.baseline()
        measured = self.measured()
        del measured["video_playback"]
        res = fps_gate.evaluate_gate(base["hosts"]["macos"], measured, base)
        self.assertEqual(res["status"], "fail")
        self.assertIn("not measured", res["detail"])

    def test_validate_measurement(self):
        phases = self.measured()
        self.assertEqual(fps_gate.validate_measurement(phases), [])
        bad = self.measured(video=10.0)
        self.assertTrue(any("video_playback" in p for p in fps_gate.validate_measurement(bad)))
        self.assertTrue(any("missing" in p for p in fps_gate.validate_measurement({"menu_idle": {"fps": 0.0, "frames": 0}})))

    def test_update_baseline_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "baseline.json"
            measurement = {
                "tree": "/tmp/tree",
                "build": {"git_head": "abc123", "runner_sha256": "deadbeef"},
                "environment": {"os": "test"},
                "phases": self.measured(),
            }
            fps_gate.update_baseline(path, "macos", measurement, "fps-gate.sh --host macos --out x --update-baseline")
            data = fps_gate.load_baseline(path)
            self.assertEqual(data["schema"], fps_gate.BASELINE_SCHEMA)
            self.assertEqual(data["tolerance"]["relative"], fps_gate.DEFAULT_TOLERANCE["relative"])
            self.assertEqual(data["video_floor"]["fps"], 25.0)
            entry = data["hosts"]["macos"]
            self.assertEqual(entry["build"]["git_head"], "abc123")
            self.assertIn("--update-baseline", entry["command"])
            self.assertEqual(entry["phases"]["wheel_scroll"]["fps"], 24.0)
            # updating another host keeps macos
            fps_gate.update_baseline(path, "iridium-y2", measurement, "cmd2")
            data = fps_gate.load_baseline(path)
            self.assertIn("macos", data["hosts"])
            self.assertIn("iridium-y2", data["hosts"])


class ContractTests(unittest.TestCase):
    def run_check(self, host: str, extra: list[str] | None = None):
        td = tempfile.mkdtemp(prefix="fps-gate-test-")
        out = Path(td) / "out"
        env = os.environ.copy()
        env["VPOD_PARITY_ROOT"] = str(REPO)
        cmd = ["sh", str(REPO / "tools" / "parity" / "checks" / "fps-gate.sh"),
               "--host", host, "--out", str(out)] + (extra or [])
        proc = subprocess.run(cmd, cwd=str(REPO), env=env, capture_output=True, text=True, timeout=60)
        return proc, out, Path(td)

    def test_skip_host_writes_contract_json(self):
        proc, out, td = self.run_check("y1")
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        data = json.loads((out / "fps-gate-y1.json").read_text())
        self.assertEqual(data["check"], "fps-gate")
        self.assertEqual(data["host"], "y1")
        self.assertEqual(data["status"], "skip")
        self.assertTrue(data["detail"])
        self.assertRegex(data["at"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
        ev = Path(data["evidence"])
        if not ev.is_absolute():
            ev = REPO / ev
        self.assertTrue(ev.is_file(), f"evidence missing: {ev}")

    def test_unknown_host_is_skip_with_reason(self):
        proc, out, td = self.run_check("bogus-host")
        self.assertEqual(proc.returncode, 0)
        data = json.loads((out / "fps-gate-bogus-host.json").read_text())
        self.assertEqual(data["status"], "skip")
        self.assertIn("unknown host", data["detail"])

    def test_other_unrunnable_hosts_skip_with_reason(self):
        for host in ("linux", "windows", "android", "ios", "y2reborn-sdk"):
            proc, out, td = self.run_check(host)
            self.assertEqual(proc.returncode, 0, host)
            data = json.loads((out / f"fps-gate-{host}.json").read_text())
            self.assertEqual(data["status"], "skip", host)
            self.assertTrue(data["detail"], host)


class FrameReaderTests(unittest.TestCase):
    def test_reader_timestamps_frames_and_flags_blank(self):
        with tempfile.TemporaryDirectory() as td:
            fifo = Path(td) / "frames.fifo"
            os.mkfifo(fifo)
            reader = fps_gate.FrameReader(fifo)
            reader.start()

            def writer():
                fd = os.open(str(fifo), os.O_WRONLY)
                try:
                    for seq in range(1, 6):
                        os.write(fd, make_frame(seq))
                        time.sleep(0.05)
                    os.write(fd, make_frame(6, blank=True))
                finally:
                    os.close(fd)

            t = threading.Thread(target=writer)
            t.start()
            t.join(timeout=5)
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline and len(reader.frames) < 5:
                time.sleep(0.02)
            time.sleep(0.2)
            reader.stop = True
            reader.join(timeout=2)
            self.assertIsNone(reader.err)
            self.assertGreaterEqual(len(reader.frames), 5)
            self.assertEqual(reader.blank, [6])
            stats = fps_gate.interval_stats([ts for ts, _ in reader.frames[:5]])
            self.assertGreater(stats["fps"], 12.0)
            self.assertLess(stats["fps"], 28.0)
            self.assertIsNotNone(reader.last)


class CommittedBaselineTests(unittest.TestCase):
    def test_baseline_documents_tolerance_floor_and_macos_numbers(self):
        path = FPS_DIR / "baseline.json"
        self.assertTrue(path.is_file(), "tools/parity/checks/fps/baseline.json is missing")
        data = json.loads(path.read_text())
        self.assertEqual(data["schema"], fps_gate.BASELINE_SCHEMA)
        tol = data["tolerance"]
        self.assertGreater(tol["relative"], 0)
        self.assertGreater(tol["absolute_fps"], 0)
        self.assertTrue(tol["note"])
        floor = data["video_floor"]
        self.assertEqual(floor["fps"], 25.0)
        self.assertGreaterEqual(floor["epsilon_fps"], 0)
        self.assertTrue(floor["note"])
        self.assertIn("present-interval", data["metric"].lower())
        macos = data["hosts"]["macos"]
        self.assertIn("fps-gate.sh", macos["command"])
        self.assertTrue(macos["build"]["runner_sha256"])
        self.assertTrue(macos["build"]["runner_sources_sha256"])
        self.assertTrue(macos["build"]["git_head"])
        phases = macos["phases"]
        for phase in ("menu_idle", "wheel_scroll", "video_playback"):
            self.assertIn(phase, phases)
            self.assertIn("fps", phases[phase])
        self.assertGreater(phases["wheel_scroll"]["fps"], 0)
        self.assertGreaterEqual(phases["video_playback"]["fps"], 25.0 - floor["epsilon_fps"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
