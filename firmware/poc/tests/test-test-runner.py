#!/usr/bin/env python3
"""Self-test for tools/test-all, the automated host and live test runner.

The runner is the only thing that decides whether a change is tested, so its
discovery, skip handling, timeout handling and report shape are tested like any
other implementation.  This file is discovered by the runner itself; importing
it must not start a suite (the module only runs in ``main`` when executed).
"""

from __future__ import annotations

import importlib.machinery
import importlib.util
import json
import os
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOLS = ROOT / "tools" / "test-all"


def load_runner():
    """Load tools/test-all by path; its filename has no Python suffix.

    ``spec_from_file_location`` only recognises importable suffixes, so the
    extensionless runner needs an explicit source loader. This is the same
    file the suite executes; importing it must not run ``main``.
    """
    loader = importlib.machinery.SourceFileLoader("iridium_test_all", str(TOOLS))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    if spec is None:
        raise SystemExit("FAIL: could not load tools/test-all")
    module = importlib.util.module_from_spec(spec)
    # Dataclasses resolve string annotations through the module registry. The
    # runner uses ``from __future__ import annotations``; without this entry
    # its decorators fail before the first function is defined.
    sys.modules[spec.name] = module
    loader.exec_module(module)
    return module


def check(condition: bool, message: str) -> None:
    """Fail the self-test with a useful message."""
    if not condition:
        raise SystemExit(f"FAIL: {message}")


def test_discovery(module) -> None:
    """Every discovered name is unique and the conventional tests are present."""
    cases = module.discover_tests()
    names = [case.name for case in cases]
    check(len(names) == len(set(names)), "test names collide")
    check("test-usb" in names, "test-usb was not discovered")
    check("test-test-runner" in names, "the runner self-test was not discovered")
    check("test_iridium_data" in names, "the package test was not discovered")
    check(all(case.path.is_file() for case in cases), "a discovered test is missing")
    check(not any(case.path.suffix == ".c" for case in cases),
          "a C helper was mistaken for a test")


def test_classification(module) -> None:
    """Exit status and skip markers decide the outcome, not the output alone."""
    check(module.classify(0, "all good\n") == "pass", "a clean run is not a pass")
    check(module.classify(0, "SKIP test-x: no docker\n") == "skip",
          "a SKIP line is not a skip")
    check(module.classify(0, "FAIL: should have failed\n") == "pass",
          "output text changed the exit-status decision")
    check(module.classify(1, "anything\n") == "fail", "a non-zero exit is not a fail")
    check(module.classify(124, "timed out\n") == "timeout", "timeout status is wrong")
    check(module.classify(0, "Ran 2 tests\nOK (skipped=2)\n") == "skip",
          "a unittest all-skip result is not a skip")


def test_filters(module) -> None:
    """--only and --skip select by substring without reordering tests."""
    cases = module.discover_tests()
    only = module._filter_cases(cases, ["usb"], [])
    check(only and all("usb" in case.name for case in only), "--only selected wrong tests")
    skipped = module._filter_cases(cases, [], ["usb"])
    check(skipped and all("usb" not in case.name for case in skipped),
          "--skip left a matching test in")
    check([case.name for case in module._filter_cases(cases, [], [])] ==
          [case.name for case in cases], "filtering reordered tests")


def test_skip_and_timeout(module) -> None:
    """A skip is recorded and a hanging child is killed, not waited on."""
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        skip = tmp_path / "skip.sh"
        skip.write_text("#!/bin/sh\necho 'SKIP test: no hardware'\n", encoding="utf-8")
        result = module.run_test(
            module.TestCase("skip-check", skip, "shell"), tmp_path, 5
        )
        check(result.status == "skip", f"skip test became {result.status}")
        check(Path(ROOT / result.log).is_file(), "a test log was not written")

        started = time.monotonic()
        rc, output, timed_out = module.run_process(
            ["sh", "-c", "sleep 30"], timeout=0.3
        )
        elapsed = time.monotonic() - started
        check(timed_out and rc == 124, "a hanging process was not timed out")
        check(elapsed < 5, f"timeout took {elapsed:.1f}s")
        check("timed out" in output, "timeout output has no explanation")


def test_report_shape(module) -> None:
    """The JSON report is serializable and the live probe parser is stable."""
    result = module.TestResult(
        name="sample", kind="shell", status="pass", duration=1.25,
        returncode=0, log="firmware/.cache/tests/sample.log", detail="ok",
        output_tail="sample output",
    )
    encoded = json.dumps(module._result_json(result))
    check('"duration_seconds": 1.25' in encoded, "duration is not in the report")
    check('"status": "pass"' in encoded, "status is not in the report")

    probe = "## lock\nfree\n## check\nok\nrc=0\n## dmesg\nall good\n"
    check(module._section(probe, "lock") == "free", "lock section parse failed")
    check(module._section(probe, "check").endswith("rc=0"), "check section parse failed")
    check(module._section(probe, "missing") == "", "missing section is not empty")


def test_usb_ip_lines(module) -> None:
    """The USB-IP verdict names every prerequisite, satisfied or missing."""
    readiness = {
        "verdict": "not ready (1 of 2 prerequisites missing)",
        "ready": False,
        "items": [
            {"name": "host usbip tool", "ok": False, "detail": "no usbip in PATH"},
            {"name": "player usbip kernel support", "ok": True, "detail": "ok"},
        ],
    }
    lines = module._usb_ip_lines(readiness)
    check(lines[0].startswith("usb-ip: not ready"), "the verdict line is wrong")
    check(any("[missing]" in row and "host usbip tool" in row for row in lines),
          "a missing prerequisite is not named")
    check(any("[ok" in row and "player usbip kernel support" in row for row in lines),
          "a satisfied prerequisite is not named")
    ready = {"verdict": "ready", "ready": True,
             "items": [{"name": "host usbip tool", "ok": True,
                        "detail": "/usr/bin/usbip"}]}
    check(module._usb_ip_lines(ready)[0] == "usb-ip: ready",
          "a ready verdict is not reported")


def test_player_usbip_branches(module) -> None:
    """Only a usbip_vudc path counts as player export support."""
    for reason in ("builtin", "modprobe", "kmod"):
        ok, detail = module._player_usbip(reason, "player")
        check(ok, f"the {reason} branch is not accepted")
        check("vudc" in detail.lower(), f"the {reason} detail does not name vudc")
    ok, detail = module._player_usbip("no", "player")
    check(not ok, "a player with no export module is reported satisfied")
    check("vudc" in detail.lower(), "the missing detail does not name vudc")
    # A slow player is not evidence that the module is absent: the probe must
    # say the support is unknown and invite a retry, not report a false missing.
    ok, detail = module._player_usbip("timeout", "player")
    check(not ok, "a timed-out probe is reported satisfied")
    check("unknown" in detail and "vudc" in detail.lower(),
          "a timed-out probe does not say support is unknown")
    # Kernel support without the userspace daemon cannot export the gadget.
    ok, detail = module._player_usbip("nodaemon", "player")
    check(not ok, "kernel-only usbip support is reported ready")
    check("daemon" in detail.lower(), "the kernel-only detail does not name the daemon")


def test_usb_ip_probe_shape(module) -> None:
    """The live probe always yields the four named prerequisites, and never
    reports ready when the player and Mac are not usable."""
    def refuse(*_args, **_kwargs):
        raise OSError("no test network")

    real_connect = module.socket.create_connection
    real_host = os.environ.get("Y2_MAC_HOST")
    module.socket.create_connection = refuse
    os.environ["Y2_MAC_HOST"] = "192.0.2.1"
    try:
        readiness = module.probe_usb_ip(None, 1)
    finally:
        module.socket.create_connection = real_connect
        if real_host is None:
            del os.environ["Y2_MAC_HOST"]
        else:
            os.environ["Y2_MAC_HOST"] = real_host
    names = [item["name"] for item in readiness["items"]]
    check(len(names) == 4, f"the USB-IP probe yielded {len(names)} prerequisites")
    for wanted in ("host usbip tool", "host vhci_hcd/usbip_host modules",
                   "player usbip kernel support", "Mac"):
        check(any(wanted in name for name in names),
              f"the USB-IP probe misses {wanted}")
    check(not readiness["ready"], "an unreachable Mac/player is reported ready")


def test_source_snapshot(module) -> None:
    """The watch signature is stable between calls and sees source files."""
    first = module.source_snapshot()
    second = module.source_snapshot()
    check(first == second, "source snapshot is not stable")
    paths = {Path(entry[0]) for entry in first}
    check(TOOLS in paths, "the runner itself is not watched")
    check(any(path.name == "usb_bridge.c" for path in paths),
          "the USB bridge source is not watched")


def main() -> None:
    """Run every runner self-check."""
    module = load_runner()
    test_discovery(module)
    test_classification(module)
    test_filters(module)
    test_skip_and_timeout(module)
    test_report_shape(module)
    test_usb_ip_lines(module)
    test_player_usbip_branches(module)
    test_usb_ip_probe_shape(module)
    test_source_snapshot(module)
    print("test-test-runner: ok")


if __name__ == "__main__":
    sys.exit(main())
