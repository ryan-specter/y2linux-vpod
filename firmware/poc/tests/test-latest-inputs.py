#!/usr/bin/env python3
"""tools/latest-inputs: pin check, upstream-first fetch and backup fallback.

Uses a throwaway root and manifest so no network or real firmware input is
needed. The upstream download points at a closed local port, so the tool must
fall back to the repo backup; a tampered file must fail check and be repaired
by fetch; a backup whose digest does not match must not land at the destination.
"""
from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOL = ROOT / "tools" / "latest-inputs"


def run(*args: str) -> subprocess.CompletedProcess:
    """Run the tool and capture what it prints."""
    return subprocess.run([sys.executable, str(TOOL), *args],
                          capture_output=True, text=True)


def main() -> None:
    """Every case on one throwaway manifest."""
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        root = tmp / "root"
        cache = root / "firmware" / ".cache" / "ci-inputs"
        cache.mkdir(parents=True)
        backup = root / "firmware" / "backup.bin"
        payload = b"good firmware payload\n"
        backup.write_bytes(payload)
        digest = hashlib.sha256(payload).hexdigest()
        tracked = root / "firmware" / "guest" / "tracked.bin"
        tracked.parent.mkdir(parents=True)
        tracked.write_bytes(payload)

        manifest = tmp / "manifest.json"
        manifest.write_text(json.dumps({
            "schema": 1,
            "inputs": {
                "cached": {
                    "name": "Cached", "version": "1.0", "sha256": digest,
                    "file": "firmware/.cache/ci-inputs/cached.zip",
                    "download": "http://127.0.0.1:1/cached.zip",
                    "backup": "firmware/backup.bin",
                },
                "tracked": {
                    "name": "Tracked", "version": "2.0", "sha256": digest,
                    "file": "firmware/guest/tracked.bin",
                    "backup": "firmware/guest/tracked.bin",
                },
            },
        }))
        base = ["--manifest", str(manifest), "--root", str(root)]

        # Before fetching, the cache entry is missing and check fails.
        r = run("check", *base)
        assert r.returncode == 1, r
        assert "missing" in r.stdout, r.stdout

        # fetch tries upstream (closed port) and falls back to the repo backup.
        r = run("fetch", "cached", "--timeout", "2", *base)
        assert r.returncode == 0, (r.stdout, r.stderr)
        assert "from tracked backup" in r.stdout, r.stdout
        dest = cache / "cached.zip"
        assert dest.read_bytes() == payload
        assert not dest.with_name(dest.name + ".part").exists()

        # A second fetch reuses the verified copy and does not hit the network.
        r = run("fetch", "cached", *base)
        assert r.returncode == 0 and r.stdout.startswith("ok"), r.stdout

        # Now both entries verify; aliases resolve to the same keys.
        r = run("check", *base)
        assert r.returncode == 0, (r.stdout, r.stderr)
        r = run("list", *base)
        assert r.returncode == 0 and "cached" in r.stdout and "tracked" in r.stdout

        # Tampering is caught, and fetch repairs it from the backup.
        dest.write_bytes(b"tampered")
        r = run("check", "cached", *base)
        assert r.returncode == 1 and "changed" in r.stdout, r.stdout
        r = run("fetch", "cached", "--timeout", "2", *base)
        assert r.returncode == 0, (r.stdout, r.stderr)
        assert dest.read_bytes() == payload

        # A backup with the wrong digest never reaches the destination.
        bad = root / "firmware" / "bad.bin"
        bad.write_bytes(b"wrong")
        manifest.write_text(json.dumps({
            "schema": 1,
            "inputs": {
                "bad": {
                    "name": "Bad", "version": "1", "sha256": digest,
                    "file": "firmware/.cache/ci-inputs/bad.zip",
                    "download": "http://127.0.0.1:1/bad.zip",
                    "backup": "firmware/bad.bin",
                },
            },
        }))
        r = run("fetch", "bad", "--timeout", "2", *base)
        assert r.returncode == 1, (r.stdout, r.stderr)
        bad_dest = cache / "bad.zip"
        assert not bad_dest.exists(), "a mismatched backup was left at the destination"
        assert not bad_dest.with_name(bad_dest.name + ".part").exists()

        print("test-latest-inputs: ok")


if __name__ == "__main__":
    main()
