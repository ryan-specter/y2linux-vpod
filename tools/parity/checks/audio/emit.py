#!/usr/bin/env python3
"""Write one parity check result JSON following the tools/parity contract.

Self-contained (does not import the harness lib) so the audio-smoke module can
be run on its own as well as from tools/parity/run.
"""
from __future__ import annotations

import argparse
import datetime as _dt
import json
import os
import sys
from pathlib import Path

VALID = ("pass", "fail", "skip")


def now() -> str:
    return (
        _dt.datetime.now(_dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )


def write_result(
    out_dir: str | Path,
    check: str,
    host: str,
    status: str,
    detail: str,
    evidence: str = "",
    at: str = "",
) -> Path:
    if status not in VALID:
        raise ValueError(f"invalid status {status!r}")
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    data = {
        "check": check,
        "host": host,
        "status": status,
        "detail": detail,
        "evidence": evidence,
        "at": at or now(),
    }
    path = out / f"{check}-{host}.json"
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    os.replace(tmp, path)
    return path


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", required=True, help="check output directory")
    ap.add_argument("--check", default="audio-smoke")
    ap.add_argument("--host", required=True)
    ap.add_argument("--status", required=True, choices=VALID)
    ap.add_argument("--detail", default="")
    ap.add_argument("--evidence", default="")
    ap.add_argument("--at", default="")
    args = ap.parse_args(argv)
    write_result(args.out, args.check, args.host, args.status, args.detail, args.evidence, args.at)
    return 0


if __name__ == "__main__":
    sys.exit(main())
