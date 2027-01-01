#!/usr/bin/env python3
"""Write one parity check result JSON following the tools/parity contract.

Used by the built-in host checks under tools/parity/hosts/, and available to
any check module that wants to emit the contract JSON without hand-rolling it.
"""

from __future__ import annotations

import argparse
import datetime as _dt
import json
import os
import sys
from pathlib import Path

VALID = ("pass", "fail", "skip")


def _now() -> str:
    return (
        _dt.datetime.now(_dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, help="check output directory")
    parser.add_argument("--check", required=True, help="check name")
    parser.add_argument("--host", required=True, help="host id")
    parser.add_argument("--status", required=True, choices=VALID)
    parser.add_argument("--detail", default="")
    parser.add_argument("--evidence", default="")
    parser.add_argument("--row", default="", help="single matrix row id for this result")
    parser.add_argument("--rows", default="", help="JSON file with per-row results")
    parser.add_argument("--at", default="")
    args = parser.parse_args(argv)

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    data = {
        "check": args.check,
        "host": args.host,
        "status": args.status,
        "detail": args.detail,
        "evidence": args.evidence,
        "at": args.at or _now(),
    }
    if args.row:
        data["row"] = args.row
    if args.rows:
        try:
            rows = json.loads(Path(args.rows).read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            print(f"emit.py: cannot read --rows {args.rows}: {exc}", file=sys.stderr)
            return 2
        if not isinstance(rows, dict):
            print("emit.py: --rows file must contain a JSON object", file=sys.stderr)
            return 2
        data["rows"] = rows

    path = out / f"{args.check}-{args.host}.json"
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    os.replace(tmp, path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
