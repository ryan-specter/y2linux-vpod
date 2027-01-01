"""Discovery, execution and result validation for the parity harness."""

from __future__ import annotations

import dataclasses
import json
import os
import re
import signal
import subprocess
import time
from pathlib import Path

from . import matrix as mx

HOST_HEADER_RE = re.compile(r"^\s*#\s*parity-host\s*:\s*([A-Za-z0-9._-]+)\s*$")


@dataclasses.dataclass(frozen=True)
class CheckSpec:
    name: str
    kind: str  # "module" or "host"
    path: Path
    host: str | None = None


def _rel(root: Path, path: Path) -> str:
    try:
        return str(path.resolve().relative_to(root.resolve()))
    except ValueError:
        return str(path)


def _host_from_header(path: Path) -> str | None:
    try:
        with path.open("r", encoding="utf-8", errors="replace") as handle:
            for _ in range(12):
                line = handle.readline()
                if not line:
                    break
                match = HOST_HEADER_RE.match(line)
                if match:
                    return match.group(1)
    except OSError:
        return None
    return None


def discover_checks(root: Path) -> list[CheckSpec]:
    """Discover check modules and built-in host checks under tools/parity."""
    specs: list[CheckSpec] = []
    seen: set[str] = set()

    checks_dir = root / "tools" / "parity" / "checks"
    if checks_dir.is_dir():
        for path in sorted(checks_dir.glob("*.sh")):
            if not path.is_file():
                continue
            name = path.stem
            if name in seen:
                raise ValueError(f"duplicate check name: {name}")
            seen.add(name)
            specs.append(CheckSpec(name=name, kind="module", path=path))

    hosts_dir = root / "tools" / "parity" / "hosts"
    if hosts_dir.is_dir():
        for path in sorted(hosts_dir.glob("*.sh")):
            if not path.is_file():
                continue
            name = path.stem
            host = _host_from_header(path)
            if host is None:
                if name in mx.HOSTS:
                    host = name
                elif name.endswith("-host") and name[: -len("-host")] in mx.HOSTS:
                    host = name[: -len("-host")]
                else:
                    raise ValueError(
                        f"{_rel(root, path)}: missing '# parity-host: <id>' header"
                    )
            if host not in mx.HOSTS:
                raise ValueError(
                    f"{_rel(root, path)}: unknown host {host!r}; expected one of {', '.join(mx.HOSTS)}"
                )
            if name in seen:
                raise ValueError(f"duplicate check name: {name}")
            seen.add(name)
            specs.append(CheckSpec(name=name, kind="host", path=path, host=host))

    host_order = {h: i for i, h in enumerate(mx.HOSTS)}
    specs.sort(
        key=lambda s: (
            0 if s.kind == "host" else 1,
            host_order.get(s.host or "", len(mx.HOSTS)),
            s.name,
        )
    )
    return specs


def _kill_group(proc: subprocess.Popen) -> None:
    if proc.poll() is not None:
        return
    try:
        os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
    except (ProcessLookupError, PermissionError):
        proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            proc.kill()


def _command_for(spec: CheckSpec, host: str, out: Path, quick: bool, no_build: bool) -> list[str]:
    path = str(spec.path)
    launcher = [path] if os.access(spec.path, os.X_OK) else ["sh", path]
    cmd = launcher + ["--host", host, "--out", str(out)]
    if spec.kind == "host":
        if quick:
            cmd.append("--quick")
        if no_build:
            cmd.append("--no-build")
    return cmd


def run_check(
    spec: CheckSpec,
    host: str,
    root: Path,
    out: Path,
    timeout: float,
    quick: bool,
    no_build: bool,
    tmp_root: Path,
) -> dict:
    """Run one check against one host and return its normalised result."""
    logs_dir = out / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    log_path = logs_dir / f"{spec.name}-{host}.log"
    log_rel = _rel(root, log_path)
    expected = out / f"{spec.name}-{host}.json"
    try:
        expected.unlink()
    except FileNotFoundError:
        pass

    cmd = _command_for(spec, host, out, quick, no_build)
    build_out = tmp_root / f"{spec.name}-{host}"
    build_out.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["VPOD_PARITY_ROOT"] = str(root)
    env["VPOD_PARITY_OUT"] = str(out)
    env["VPOD_PARITY_HOST"] = host
    env["VPOD_PARITY_CHECK"] = spec.name
    env["VPOD_PARITY_QUICK"] = "1" if quick else "0"
    env["VPOD_PARITY_NO_BUILD"] = "1" if no_build else "0"
    env["VPOD_OUT_DIR"] = str(build_out)
    env.setdefault("PYTHONUNBUFFERED", "1")
    env.setdefault("PYTHONDONTWRITEBYTECODE", "1")

    started = mx.now_iso()
    t0 = time.monotonic()
    timed_out = False
    output = ""
    rc: int | None = None
    try:
        proc = subprocess.Popen(
            cmd,
            cwd=str(root),
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            start_new_session=True,
        )
        try:
            output, _ = proc.communicate(timeout=timeout)
            rc = proc.returncode
        except subprocess.TimeoutExpired:
            timed_out = True
            _kill_group(proc)
            try:
                output, _ = proc.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                output = ""
            output += f"\n[parity] timed out after {timeout:g}s; process group terminated\n"
    except OSError as exc:
        output = f"[parity] could not start {cmd[0]}: {exc}\n"
        rc = 127
    duration = round(time.monotonic() - t0, 3)

    log_path.write_text(
        f"$ {' '.join(cmd)}\n# started {started}\n# exit {'timeout' if timed_out else rc}\n\n{output}",
        encoding="utf-8",
        errors="replace",
    )

    result = {
        "check": spec.name,
        "host": host,
        "kind": spec.kind,
        "status": "fail",
        "detail": "",
        "evidence": log_rel,
        "at": mx.now_iso(),
        "exit": rc,
        "duration_s": duration,
        "log": log_rel,
        "rows": {},
        "warnings": [],
    }

    if timed_out:
        result["status"] = "fail"
        result["detail"] = f"timed out after {timeout:g}s"
        result["rows"] = {
            rid: {"status": "fail", "detail": result["detail"], "evidence": log_rel, "check": spec.name}
            for rid in mx.rows_for_check_name(spec.name)
        }
        return result

    if not expected.is_file():
        result["status"] = "fail"
        result["detail"] = f"no result JSON at {_rel(root, expected)} (exit {rc})"
        result["rows"] = {
            rid: {"status": "fail", "detail": result["detail"], "evidence": log_rel, "check": spec.name}
            for rid in mx.rows_for_check_name(spec.name)
        }
        return result

    try:
        data = json.loads(expected.read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError) as exc:
        result["status"] = "fail"
        result["detail"] = f"invalid result JSON at {_rel(root, expected)}: {exc}"
        return result

    def fail_contract(msg: str) -> dict:
        result["status"] = "fail"
        result["detail"] = f"invalid result JSON at {_rel(root, expected)}: {msg}"
        result["rows"] = {
            rid: {"status": "fail", "detail": result["detail"], "evidence": log_rel, "check": spec.name}
            for rid in mx.rows_for_check_name(spec.name)
        }
        return result

    if not isinstance(data, dict):
        return fail_contract("top-level value must be an object")
    if data.get("status") not in mx.VALID_STATUSES:
        return fail_contract(f"status must be pass|fail|skip (got {data.get('status')!r})")
    if data.get("host") != host:
        return fail_contract(f"host must be {host!r} (got {data.get('host')!r})")
    if data.get("check") != spec.name:
        return fail_contract(f"check must be {spec.name!r} (got {data.get('check')!r})")

    json_status = data["status"]
    detail = "" if data.get("detail") is None else str(data.get("detail"))
    evidence = mx.evidence_str(data.get("evidence")) or log_rel
    warnings: list[str] = []

    if rc != 0 and json_status != "fail":
        status = "fail"
        note = f"exit {rc} contradicts JSON status {json_status}"
        detail = f"{detail}; {note}" if detail else note
    elif rc == 0 and json_status == "fail":
        status = "fail"
    else:
        status = json_status

    if status == "skip" and not detail:
        detail = "skipped (no reason given)"

    try:
        rows = mx.resolve_rows(data, spec.name, host, status, detail, evidence, log_rel, warnings)
    except ValueError as exc:
        return fail_contract(str(exc))

    result.update(
        {
            "status": status,
            "detail": detail,
            "evidence": evidence,
            "at": str(data.get("at", "") or mx.now_iso()),
            "rows": rows,
            "warnings": warnings,
        }
    )
    return result
