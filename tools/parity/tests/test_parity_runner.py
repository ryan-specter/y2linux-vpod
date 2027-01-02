#!/usr/bin/env python3
"""Runner tests for tools/parity/run.

Each test builds a throwaway fixture repository (a copy of tools/parity/run
and tools/parity/lib plus fake check modules / host scripts), runs the
harness and inspects matrix.json, the contract JSON files and the generated
docs/PARITY-MATRIX.md. No real host checks or builds are run here.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
PARITY_DIR = HERE.parent
REPO_ROOT = PARITY_DIR.parent.parent
REAL_RUN = PARITY_DIR / "run"
REAL_LIB = PARITY_DIR / "lib"

ALL_HOSTS = ["macos", "linux", "windows", "android", "ios", "iridium-y2", "y2reborn-sdk", "y1", "web"]
ALL_ROWS = ["boot", "wheel", "buttons", "audio", "video", "video-seek",
            "homebrew", "games", "fps", "save-restore"]

PARSE_ARGS = r"""
orig="$*"
host=""; out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) host=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        *) shift ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || { echo "missing --host/--out" >&2; exit 2; }
mkdir -p "$out"
"""

EMIT = r"""
python3 "$VPOD_PARITY_ROOT/tools/parity/lib/emit.py" --out "$out" --check "%(check)s" --host "$host" %(args)s
"""


class Fixture:
    """A throwaway repository layout that tools/parity/run can run against."""

    def __init__(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="vpod-parity-test-")
        self.root = Path(self._tmp.name)
        parity = self.root / "tools" / "parity"
        parity.mkdir(parents=True)
        shutil.copy2(REAL_RUN, parity / "run")
        (parity / "run").chmod(0o755)
        shutil.copytree(REAL_LIB, parity / "lib")
        (parity / "checks").mkdir()
        (parity / "hosts").mkdir()
        (self.root / "docs").mkdir()
        self.tmp_root = self.root / "tmp-out"

    def close(self) -> None:
        self._tmp.cleanup()

    def write_check(self, name: str, body: str) -> Path:
        path = self.root / "tools" / "parity" / "checks" / f"{name}.sh"
        path.write_text("#!/bin/sh\nset -eu\n" + PARSE_ARGS + "\n" + body, encoding="utf-8")
        path.chmod(0o755)
        return path

    def write_host(self, name: str, host: str, body: str) -> Path:
        path = self.root / "tools" / "parity" / "hosts" / f"{name}.sh"
        path.write_text(
            f"#!/bin/sh\n# parity-host: {host}\nset -eu\n" + PARSE_ARGS + "\n" + body,
            encoding="utf-8",
        )
        path.chmod(0o755)
        return path

    def emit(self, check: str, args: str) -> str:
        return EMIT % {"check": check, "args": args}

    def run(self, *args: str, timeout: float = 60.0) -> subprocess.CompletedProcess:
        env = os.environ.copy()
        env["VPOD_PARITY_TMP_ROOT"] = str(self.tmp_root)
        return subprocess.run(
            [sys.executable, str(self.root / "tools" / "parity" / "run"), *args],
            cwd=str(self.root),
            env=env,
            capture_output=True,
            text=True,
            timeout=timeout,
        )

    def matrix(self, out: str = "out") -> dict:
        return json.loads((self.root / out / "matrix.json").read_text())

    def doc(self) -> str:
        return (self.root / "docs" / "PARITY-MATRIX.md").read_text()


class ParityRunnerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.fx = Fixture()

    def tearDown(self) -> None:
        self.fx.close()

    # -- discovery and empty state -----------------------------------------

    def test_empty_repo_generates_all_not_run_matrix(self) -> None:
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        self.assertEqual(matrix["schema"], "org.vpod.parity-matrix/v1")
        self.assertEqual(matrix["hosts"], ALL_HOSTS)
        self.assertEqual([r["id"] for r in matrix["rows"]], ALL_ROWS)
        for rid in ALL_ROWS:
            self.assertEqual(matrix["matrix"][rid]["macos"]["status"], "not-run")
            self.assertEqual(matrix["matrix"][rid]["macos"]["evidence"], "")
        self.assertIn("host not selected in this run", matrix["matrix"]["boot"]["linux"]["detail"])
        self.assertEqual(matrix["checks"], [])
        doc = self.fx.doc()
        self.assertIn("| Feature | macos | linux | windows | android | ios | iridium-y2 | y2reborn-sdk | y1 |", doc)
        self.assertIn("not-run", doc)

    def test_list_flag_lists_hosts_rows_and_checks(self) -> None:
        self.fx.write_check("audio-smoke", self.fx.emit("audio-smoke", '--status skip --detail "no audio"'))
        self.fx.write_host("macos-host", "macos", self.fx.emit("macos-host", '--status pass --detail "ok"'))
        result = self.fx.run("--list")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("hosts: macos, linux, windows, android, ios, iridium-y2, y2reborn-sdk, y1, web", result.stdout)
        self.assertIn("save-restore", result.stdout)
        self.assertIn("audio-smoke", result.stdout)
        self.assertIn("macos-host", result.stdout)

    # -- pass / fail / skip and exit codes ---------------------------------

    def test_module_pass_fills_row_and_markdown_evidence(self) -> None:
        self.fx.write_check(
            "audio-smoke",
            'ev="$out/evidence/audio-smoke-$host.txt"; mkdir -p "$out/evidence"; echo ok >"$ev"\n'
            + self.fx.emit("audio-smoke", '--status pass --detail "playback confirmed" --evidence "$ev"'),
        )
        result = self.fx.run("--hosts", "macos,linux", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        for host in ("macos", "linux"):
            cell = matrix["matrix"]["audio"][host]
            self.assertEqual(cell["status"], "pass")
            self.assertIn(f"evidence/audio-smoke-{host}.txt", cell["evidence"])
            self.assertIn("playback confirmed", cell["detail"])
            self.assertEqual(cell["checks"], ["audio-smoke"])
        self.assertEqual(matrix["matrix"]["audio"]["windows"]["status"], "not-run")
        self.assertEqual(matrix["matrix"]["fps"]["macos"]["status"], "not-run")
        self.assertEqual(matrix["checks"][0]["log"], "out/logs/audio-smoke-macos.log")
        doc = self.fx.doc()
        self.assertIn("**pass**", doc)
        self.assertIn("evidence/audio-smoke-macos.txt", doc)

    def test_module_fail_sets_exit_one_and_fail_cell(self) -> None:
        self.fx.write_check(
            "fps-gate",
            self.fx.emit("fps-gate", '--status fail --detail "12 fps < 25 fps gate"') + "\nexit 1\n",
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        matrix = self.fx.matrix()
        self.assertEqual(matrix["matrix"]["fps"]["macos"]["status"], "fail")
        self.assertIn("12 fps", matrix["matrix"]["fps"]["macos"]["detail"])
        self.assertIn("**fail**", self.fx.doc())

    def test_module_skip_reason_keeps_exit_zero(self) -> None:
        self.fx.write_check(
            "games-smoke",
            self.fx.emit("games-smoke", '--status skip --detail "no click-wheel game archive on this host"'),
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        for rid in ("homebrew", "games"):
            cell = matrix["matrix"][rid]["macos"]
            self.assertEqual(cell["status"], "skip")
            self.assertIn("no click-wheel game archive", cell["detail"])
        self.assertIn("no click-wheel game archive", self.fx.doc())

    # -- row mapping and overrides -----------------------------------------

    def test_conventional_names_map_to_expected_rows(self) -> None:
        checks = {
            "wheel-buttons": ["wheel", "buttons"],
            "audio-smoke": ["audio"],
            "fps-gate": ["fps"],
            "games-smoke": ["homebrew", "games"],
            "video-seek": ["video", "video-seek"],
            "boot-smoke": ["boot"],
            "snapshot-guard": ["save-restore"],
            "custom-unmapped": [],
        }
        for name in checks:
            self.fx.write_check(name, self.fx.emit(name, '--status pass --detail "ok"'))
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        expected = {rid: False for rid in ALL_ROWS}
        for name, rows in checks.items():
            for rid in rows:
                expected[rid] = True
        for rid, should_pass in expected.items():
            cell = matrix["matrix"][rid]["macos"]
            if should_pass:
                self.assertEqual(cell["status"], "pass", f"{rid}: {cell}")
            else:
                self.assertEqual(cell["status"], "not-run", f"{rid}: {cell}")
        self.assertEqual(len(matrix["checks"]), len(checks))

    def test_rows_override_is_authoritative_and_partial(self) -> None:
        body = r'''
rows="$out/rows.json"
cat >"$rows" <<'JSON'
{"wheel": {"status": "pass", "detail": "wheel ok"},
 "buttons": {"status": "fail", "detail": "select chord failed"},
 "unknown-row": {"status": "pass"}}
JSON
''' + self.fx.emit("wheel-buttons", '--status fail --detail "one row failed" --rows "$rows"') + "\nexit 1\n"
        self.fx.write_check("wheel-buttons", body)
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        matrix = self.fx.matrix()
        self.assertEqual(matrix["matrix"]["wheel"]["macos"]["status"], "pass")
        self.assertEqual(matrix["matrix"]["wheel"]["macos"]["evidence"], "out/logs/wheel-buttons-macos.log")
        self.assertEqual(matrix["matrix"]["buttons"]["macos"]["status"], "fail")
        self.assertIn("select chord failed", matrix["matrix"]["buttons"]["macos"]["detail"])
        self.assertEqual(matrix["checks"][0]["status"], "fail")
        self.assertIn("unknown-row", matrix["checks"][0]["warnings"][0])
        # rows is authoritative: only the listed rows are contributed.
        self.assertEqual(matrix["matrix"]["audio"]["macos"]["status"], "not-run")

    def test_single_row_field_assigns_one_row(self) -> None:
        self.fx.write_check(
            "custom-video",
            self.fx.emit("custom-video", '--status pass --detail "seek works" --row video-seek'),
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        self.assertEqual(matrix["matrix"]["video-seek"]["macos"]["status"], "pass")
        self.assertEqual(matrix["matrix"]["video"]["macos"]["status"], "not-run")

    def test_aggregation_precedence_and_evidence_join(self) -> None:
        self.fx.write_check(
            "audio-a",
            self.fx.emit("audio-a", '--status pass --detail "A pass" --evidence "ev/a.log"'),
        )
        self.fx.write_check(
            "audio-b",
            self.fx.emit("audio-b", '--status skip --detail "B skip" --evidence "ev/b.log"'),
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        cell = self.fx.matrix()["matrix"]["audio"]["macos"]
        self.assertEqual(cell["status"], "pass")
        self.assertIn("ev/a.log", cell["evidence"])
        self.assertIn("ev/b.log", cell["evidence"])
        self.assertEqual(cell["checks"], ["audio-a", "audio-b"])

        self.fx.write_check(
            "audio-c",
            self.fx.emit("audio-c", '--status fail --detail "C fail" --evidence "ev/c.log"') + "\nexit 1\n",
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        cell = self.fx.matrix()["matrix"]["audio"]["macos"]
        self.assertEqual(cell["status"], "fail")
        self.assertIn("ev/c.log", cell["evidence"])

    # -- contract violations and robustness --------------------------------

    def test_timeout_fails_and_kills_process(self) -> None:
        self.fx.write_check("slow-check", "sleep 30\n" + self.fx.emit("slow-check", '--status pass --detail "late"'))
        started = time.monotonic()
        result = self.fx.run("--hosts", "macos", "--out", "out", "--timeout", "1")
        elapsed = time.monotonic() - started
        self.assertEqual(result.returncode, 1)
        self.assertLess(elapsed, 15.0)
        matrix = self.fx.matrix()
        check = matrix["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("timed out after 1s", check["detail"])
        self.assertEqual(check["exit"], None)
        self.assertIn("out/logs/slow-check-macos.log", check["evidence"])

    def test_missing_json_is_failure_even_on_exit_zero(self) -> None:
        self.fx.write_check("no-json", "echo done\n")
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        check = self.fx.matrix()["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("no result JSON", check["detail"])

    def test_malformed_json_is_failure(self) -> None:
        self.fx.write_check("bad-json", 'printf "{not json" >"$out/bad-json-$host.json"\n')
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        check = self.fx.matrix()["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("invalid result JSON", check["detail"])

    def test_exit_status_contradiction_is_failure(self) -> None:
        self.fx.write_check(
            "contradict",
            self.fx.emit("contradict", '--status pass --detail "claims pass"') + "\nexit 1\n",
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        check = self.fx.matrix()["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("contradicts JSON status pass", check["detail"])

    def test_wrong_host_or_check_name_is_contract_failure(self) -> None:
        self.fx.write_check(
            "wrong-host",
            'printf \'{"check":"wrong-host","host":"linux","status":"pass","detail":"x","evidence":"e","at":"t"}\' >"$out/wrong-host-$host.json"\n',
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        check = self.fx.matrix()["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("host must be 'macos'", check["detail"])

    def test_stale_result_json_is_not_reused(self) -> None:
        out = self.fx.root / "out"
        out.mkdir(parents=True)
        stale = out / "stale-check-macos.json"
        stale.write_text(json.dumps({
            "check": "stale-check", "host": "macos", "status": "pass",
            "detail": "old pass", "evidence": "old.log", "at": "2026-12-31T00:00:00Z",
        }))
        self.fx.write_check("stale-check", "exit 1\n")
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 1)
        check = self.fx.matrix()["checks"][0]
        self.assertEqual(check["status"], "fail")
        self.assertIn("no result JSON", check["detail"])
        self.assertFalse(stale.exists())

    # -- flags and host scripts --------------------------------------------

    def test_quick_and_no_build_env_for_modules(self) -> None:
        self.fx.write_check(
            "env-check",
            self.fx.emit(
                "env-check",
                '--status pass --detail "q=$VPOD_PARITY_QUICK b=$VPOD_PARITY_NO_BUILD out=$VPOD_OUT_DIR args=$orig"',
            ),
        )
        result = self.fx.run("--hosts", "macos", "--out", "out", "--quick", "--no-build")
        self.assertEqual(result.returncode, 0, result.stderr)
        detail = self.fx.matrix()["checks"][0]["detail"]
        self.assertIn("q=1", detail)
        self.assertIn("b=1", detail)
        self.assertIn("tmp-out/env-check-macos", detail)
        self.assertNotIn("--quick", detail)
        self.assertNotIn("--no-build", detail)

    def test_host_script_contract_and_flags(self) -> None:
        self.fx.write_host(
            "macos-host",
            "macos",
            'rows="$out/host-rows.json"\n'
            'printf \'{"wheel":{"status":"pass","detail":"host wheel"}}\' >"$rows"\n'
            + self.fx.emit("macos-host", '--status pass --detail "args=$orig" --rows "$rows"'),
        )
        self.fx.write_host(
            "linux-host",
            "linux",
            self.fx.emit("linux-host", '--status skip --detail "no compiler"'),
        )
        result = self.fx.run("--hosts", "macos,linux", "--out", "out", "--quick", "--no-build")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        by_key = {(c["check"], c["host"]): c for c in matrix["checks"]}
        mac = by_key[("macos-host", "macos")]
        self.assertEqual(mac["status"], "pass")
        self.assertIn("--quick", mac["detail"])
        self.assertIn("--no-build", mac["detail"])
        self.assertEqual(matrix["matrix"]["wheel"]["macos"]["status"], "pass")
        self.assertEqual(matrix["matrix"]["wheel"]["linux"]["status"], "not-run")
        self.assertEqual(by_key[("linux-host", "linux")]["status"], "skip")
        self.assertTrue((self.fx.root / "out/macos-host-macos.json").is_file())

    def test_host_script_missing_header_is_discovery_error(self) -> None:
        path = self.fx.root / "tools" / "parity" / "hosts" / "orphan.sh"
        path.write_text("#!/bin/sh\nexit 0\n")
        result = self.fx.run("--list")
        self.assertEqual(result.returncode, 2)
        self.assertIn("missing '# parity-host: <id>' header", result.stderr)

    def test_hosts_and_checks_filters_and_unknown_values(self) -> None:
        self.fx.write_check("audio-smoke", self.fx.emit("audio-smoke", '--status pass --detail "ok"'))
        self.fx.write_check("fps-gate", self.fx.emit("fps-gate", '--status pass --detail "ok"'))
        result = self.fx.run("--hosts", "linux", "--checks", "audio-smoke", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        matrix = self.fx.matrix()
        self.assertEqual([c["check"] for c in matrix["checks"]], ["audio-smoke"])
        self.assertEqual(matrix["checks"][0]["host"], "linux")
        self.assertEqual(matrix["matrix"]["audio"]["linux"]["status"], "pass")
        self.assertEqual(matrix["matrix"]["fps"]["linux"]["status"], "not-run")

        bad_host = self.fx.run("--hosts", "bogus", "--out", "out")
        self.assertEqual(bad_host.returncode, 2)
        self.assertIn("unknown host", bad_host.stderr)
        bad_check = self.fx.run("--checks", "nope", "--out", "out")
        self.assertEqual(bad_check.returncode, 2)
        self.assertIn("unknown check", bad_check.stderr)

    def test_json_flag_prints_pure_matrix_json(self) -> None:
        self.fx.write_check("audio-smoke", self.fx.emit("audio-smoke", '--status pass --detail "ok"'))
        result = self.fx.run("--hosts", "macos", "--out", "out", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        parsed = json.loads(result.stdout)
        self.assertEqual(parsed["matrix"]["audio"]["macos"]["status"], "pass")
        self.assertEqual(parsed["schema"], "org.vpod.parity-matrix/v1")

    def test_no_doc_flag_skips_markdown(self) -> None:
        result = self.fx.run("--hosts", "macos", "--out", "out", "--no-doc")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.fx.root / "docs" / "PARITY-MATRIX.md").exists())
        self.assertTrue((self.fx.root / "out" / "matrix.json").is_file())

    def test_markdown_matrix_has_all_host_columns_and_evidence(self) -> None:
        self.fx.write_check(
            "audio-smoke",
            'ev="$out/evidence/audio-smoke-$host.log"; mkdir -p "$out/evidence"; echo ok >"$ev"\n'
            + self.fx.emit("audio-smoke", '--status pass --detail "a | b" --evidence "$ev"'),
        )
        result = self.fx.run("--hosts", "macos", "--out", "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        doc = self.fx.doc()
        header = "| Feature | " + " | ".join(ALL_HOSTS) + " |"
        self.assertIn(header, doc)
        self.assertIn("| Audio playback |", doc)
        self.assertIn("evidence/audio-smoke-macos.log", doc)
        self.assertIn("a \\| b", doc)
        self.assertIn("## Checks", doc)
        self.assertIn("## Reproduce", doc)


if __name__ == "__main__":
    unittest.main(verbosity=2)
