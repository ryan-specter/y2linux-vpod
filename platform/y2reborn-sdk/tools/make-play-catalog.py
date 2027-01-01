#!/usr/bin/env python3
"""Write the vPod Play catalog asset from the shared game catalogs.

The rows are the ones vpod-install-ctl serves for vPod Play (VPOD-33's
contract): RepriseOS homebrew games (games/reprise/catalog.tsv, kind "game")
and the unencrypted Apple click-wheel games (firmware/poc/games/
catalog-clickwheel.tsv, kind "clickwheel"), normalized to the same fields
vpod-install-ctl's --list/--info use: kind, id, name, version, author,
description, bytes, url, media_url, sha256, file, requires.

Only rows whose package is present in this tree are listed, so every entry in
the picker's Add more list can actually be downloaded.

Usage: tools/make-play-catalog.py [--out FILE] [--repo-base URL] [--media-base URL]
"""
from __future__ import annotations

import argparse
import json
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parents[1]
RAW_BASE = "https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main"
MEDIA_BASE = "https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main"


def read_tsv(path: Path) -> list[dict]:
    rows = []
    if not path.is_file():
        return rows
    header = None
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        if line.startswith("#"):
            header = [c.strip() for c in line.lstrip("#").strip().split("\t")]
            continue
        if header is None:
            continue
        parts = line.split("\t")
        if len(parts) < len(header):
            parts += [""] * (len(header) - len(parts))
        rows.append(dict(zip(header, parts)))
    return rows


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=Path, default=HERE / "vpod/assets/catalog.json")
    ap.add_argument("--repo-base", default=RAW_BASE)
    ap.add_argument("--media-base", default=MEDIA_BASE)
    args = ap.parse_args()

    items: list[dict] = []

    reprise_dir = ROOT / "games/reprise"
    for r in read_tsv(reprise_dir / "catalog.tsv"):
        f = r.get("file", "").strip()
        if not f or not (reprise_dir / f).is_file():
            continue
        rel = "games/reprise/" + urllib.parse.quote(f)
        items.append({
            "kind": "game",
            "id": r["id"].strip(),
            "name": r.get("name", "").strip() or r["id"].strip(),
            "version": r.get("version", "").strip() or "1.0",
            "author": "",
            "description": "A RepriseOS homebrew game, built with the eApp SDK.",
            "bytes": int(r.get("size") or 0),
            "url": f"{args.repo_base}/{rel}",
            "media_url": f"{args.media_base}/{rel}",
            "sha256": r.get("sha256", "").strip(),
            "file": f,
            "requires": ["homebrew"],
        })

    for r in read_tsv(ROOT / "firmware/poc/games/catalog-clickwheel.tsv"):
        if r.get("kind", "").strip() != "clickwheel":
            continue
        f = r.get("file", "").strip()
        if not f:
            continue
        rel = "games/clickwheel-games/" + urllib.parse.quote(f)
        released = r.get("released", "").strip()
        when = f", released {released}" if released else ""
        items.append({
            "kind": "clickwheel",
            "id": r["id"].strip(),
            "name": r.get("name", "").strip() or r["id"].strip(),
            "version": r.get("version", "").strip() or "1.0",
            "author": r.get("publisher", "").strip() or "iTunes Store",
            "description": f"A click-wheel game from the iTunes Store{when}. You play it with the wheel and the buttons.",
            "bytes": int(r.get("size") or 0),
            "url": f"{args.repo_base}/{rel}",
            "media_url": f"{args.media_base}/{rel}",
            "sha256": r.get("sha256", "").strip(),
            "file": f,
            "requires": ["homebrew"],
        })

    items.sort(key=lambda x: (x["kind"], x["name"].casefold()))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(items, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{args.out}: {len(items)} games ({sum(1 for i in items if i['kind'] == 'game')} RepriseOS, "
          f"{sum(1 for i in items if i['kind'] == 'clickwheel')} click-wheel)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
