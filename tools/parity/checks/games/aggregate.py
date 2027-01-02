#!/usr/bin/env python3
"""Aggregate games_probe.py per-title results into the parity check JSON rows,
a summary JSON and the markdown table used by docs/GAMES-COMPATIBILITY.md."""
from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path


def load_plan(path: Path):
    rows = []
    for line in path.read_text().splitlines():
        if not line.strip():
            continue
        kind, tid, name, ver, fname = line.split("\t")[:5]
        rows.append({"kind": kind, "id": tid, "name": name, "version": ver, "file": fname})
    return rows


def peak_bucket_fps(g):
    if not g:
        return 0.0
    buckets = g.get("buckets") or []
    fps = [b.get("fps", 0.0) for b in buckets if b.get("frames", 0) >= 2]
    return max(fps) if fps else 0.0


def blank_tail(g):
    """True when the last frames shown in the window were blank (<=2 colours)."""
    if not g:
        return False
    buckets = [b for b in (g.get("buckets") or []) if b.get("frames", 0) > 0]
    return bool(buckets and buckets[-1].get("colors_max", 99) <= 2)


def failure_of(r):
    if not r:
        return "no result"
    if r.get("failure"):
        return r["failure"]
    if blank_tail(r.get("gameplay")):
        return "screen went blank (<=2 colours) after launch"
    return ""


def title_ok(r):
    if not r:
        return False
    g = r.get("gameplay") or {}
    return bool((r.get("install") or {}).get("ok") and r.get("launched")
                and g.get("distinct", 0) >= 2 and not failure_of(r))


def fmt_audio(a):
    if not a:
        return "—"
    if not a.get("samples"):
        return "0 B"
    pct = a.get("nonzero_pct", 0.0)
    mb = a.get("bytes", 0) / 1_000_000.0
    if pct <= 0.05:
        return f"silent ({mb:.2f} MB)"
    return f"{pct:.1f}% ({mb:.2f} MB)"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--plan", required=True)
    ap.add_argument("--results", required=True)
    ap.add_argument("--summary", required=True)
    ap.add_argument("--markdown", required=True)
    ap.add_argument("--rows", required=True)
    ap.add_argument("--seconds", type=float, default=0.0)
    args = ap.parse_args()

    plan = load_plan(Path(args.plan))
    resdir = Path(args.results)
    items = []
    for p in plan:
        rp = resdir / f"{p['id']}.json"
        try:
            r = json.loads(rp.read_text())
        except (OSError, ValueError):
            r = None
        items.append((p, r))

    by_kind = {"clickwheel": [], "reprise": []}
    for p, r in items:
        by_kind.setdefault(p["kind"], []).append(title_ok(r))

    def row_for(kind, label):
        flags = by_kind.get(kind) or []
        if not flags:
            return {"status": "skip", "detail": f"no {label} titles selected", "evidence": ""}
        passed = sum(1 for f in flags if f)
        if passed == len(flags):
            return {"status": "pass",
                    "detail": f"{passed}/{len(flags)} {label} titles installed, launched and advanced frames"}
        failed = [p["name"] for (p, r) in items if p["kind"] == kind and not title_ok(r)]
        return {"status": "fail",
                "detail": f"{passed}/{len(flags)} {label} titles launched and advanced; failed: {', '.join(failed[:6])}"}

    rows = {
        "games": row_for("clickwheel", "click-wheel"),
        "homebrew": row_for("reprise", "RepriseOS homebrew"),
    }
    passed = sum(1 for p, r in items if title_ok(r))
    total = len(items)
    status = "pass" if total and passed == total else "fail"
    if not total:
        status = "skip"
    failures = [f"{p['name']} ({failure_of(r) or 'failed'})" for p, r in items if not title_ok(r)]
    parts = [f"{passed}/{total} titles installed, launched and advanced frames over the driven window"]
    cw = by_kind.get("clickwheel", [])
    hb = by_kind.get("reprise", [])
    if cw or hb:
        parts.append(f"click-wheel {sum(cw)}/{len(cw)}, RepriseOS homebrew {sum(hb)}/{len(hb)}")
    if failures:
        parts.append("failed: " + "; ".join(failures[:4]))
    detail = "; ".join(parts)
    if len(detail) > 320:
        detail = detail[:317] + "..."

    summary = {
        "check": "games-smoke",
        "at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "status": status,
        "detail": detail,
        "counts": {"total": total, "passed": passed,
                   "clickwheel": [sum(cw), len(cw)], "homebrew": [sum(hb), len(hb)]},
        "titles": [],
    }
    for p, r in items:
        g = (r or {}).get("gameplay") or {}
        a = (r or {}).get("audio") or {}
        summary["titles"].append({
            "id": p["id"], "name": (r or {}).get("list_name") or p["name"],
            "catalog_name": p["name"], "kind": p["kind"], "version": p["version"],
            "file": p["file"],
            "install_ok": bool((r or {}).get("install") and (r or {}).get("install", {}).get("ok")),
            "launched": bool((r or {}).get("launched")),
            "launch_s": (r or {}).get("launch_s"),
            "frames": g.get("frames", 0),
            "distinct": g.get("distinct", 0),
            "fps": g.get("fps", 0.0),
            "peak_bucket_fps": round(peak_bucket_fps(g), 2),
            "seconds": g.get("seconds", 0.0),
            "colors_max": g.get("colors_max", 0),
            "audio_pct": a.get("nonzero_pct", 0.0),
            "audio_bytes": a.get("bytes", 0),
            "responsive_inputs": (r or {}).get("responsive_inputs", ""),
            "failure": failure_of(r),
            "blank_tail": blank_tail(g),
            "notable_log": (r or {}).get("notable_log", []),
            "frames_saved": (r or {}).get("frames", {}),
            "ok": title_ok(r),
        })

    out = Path(args.summary)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(summary, indent=2) + "\n")

    rowsfile = Path(args.rows)
    rowsfile.write_text(json.dumps(rows, indent=2) + "\n")

    # Markdown table (used verbatim in docs/GAMES-COMPATIBILITY.md).
    lines = [
        "| Title | Kind | Version | ID | Install | Launches | Distinct frames | fps | Peak 2 s fps | Audio | Notes |",
        "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |",
    ]
    for t in summary["titles"]:
        note = t["failure"] if t["failure"] else "—"
        if not t["failure"] and t["notable_log"]:
            extra = [n for n in t["notable_log"] if "mmap DRAM" not in n and "mmap IRAM0_HI" not in n]
            if extra:
                note = extra[0][:120].replace("|", "/")
        launch = f"yes ({t['launch_s']:.1f} s)" if t["launched"] and t["launch_s"] is not None else "no"
        install = "ok" if t["install_ok"] else "fail"
        audio = fmt_audio({"samples": 1 if t["audio_bytes"] else 0, "nonzero_pct": t["audio_pct"], "bytes": t["audio_bytes"]})
        lines.append(
            f"| {t['name']} | {t['kind']} | {t['version']} | {t['id']} | {install} | {launch} | "
            f"{t['distinct']} / {t['frames']} | {t['fps']:.1f} | {t['peak_bucket_fps']:.1f} | {audio} | {note} |"
        )
    Path(args.markdown).write_text("\n".join(lines) + "\n")
    print(f"aggregate: {status} — {detail}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
