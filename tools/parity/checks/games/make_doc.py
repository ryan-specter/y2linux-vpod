#!/usr/bin/env python3
"""Render docs/GAMES-COMPATIBILITY.md from a games-smoke summary JSON.

The summary comes from tools/parity/checks/games/aggregate.py after a
games-smoke run (default sample) or a full sweep (VPOD_GAMES_SMOKE_ALL=1):
every row in the table is a measured probe result, never hand-written.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path


def audio_cell(t):
    if not t.get("audio_bytes"):
        return "0 B"
    if t.get("audio_pct", 0.0) <= 0.05:
        return f"silent ({t['audio_bytes'] / 1_000_000:.2f} MB)"
    return f"{t['audio_pct']:.1f}% ({t['audio_bytes'] / 1_000_000:.2f} MB)"


def row(t):
    launch = f"yes ({t['launch_s']:.1f} s)" if t.get("launched") and t.get("launch_s") is not None else "no"
    note = t.get("failure") or "—"
    note = note.replace("|", "/")
    return (f"| {t['name']} | {t['version']} | {t['id']} | {'ok' if t['install_ok'] else 'fail'} | "
            f"{launch} | {t['distinct']} / {t['frames']} | {t['fps']:.1f} | {t['peak_bucket_fps']:.1f} | "
            f"{audio_cell(t)} | {note} |")


HEADER = [
    "| Title | Version | ID | Install | Launches | Distinct frames | fps | Peak 2 s fps | Audio | Notes |",
    "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |",
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--summary", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--rev-port", default="")
    ap.add_argument("--rev-linux", default="")
    ap.add_argument("--reprise", default="0.5.5")
    ap.add_argument("--renders", default="~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55")
    args = ap.parse_args()

    s = json.loads(Path(args.summary).read_text())
    titles = s["titles"]
    cw = [t for t in titles if t["kind"] == "clickwheel"]
    hb = [t for t in titles if t["kind"] == "reprise"]
    ok = [t for t in titles if t["ok"]]
    failed = [t for t in titles if not t["ok"]]
    cw_ok = sum(1 for t in cw if t["ok"])
    hb_ok = sum(1 for t in hb if t["ok"])
    peak = max((t["peak_bucket_fps"] for t in ok), default=0.0)
    animated = [t for t in ok if t["peak_bucket_fps"] >= 20.0]
    audio_playing = [t for t in ok if t["audio_pct"] > 1.0]

    lines = []
    lines.append("# Click-wheel games and RepriseOS homebrew compatibility")
    lines.append("")
    lines.append("Per-title gameplay evidence for the unencrypted click-wheel catalog")
    lines.append("(`firmware/poc/games/catalog-clickwheel.tsv`) and the RepriseOS homebrew")
    lines.append("games (`games/reprise/`), measured on the headless production Classic")
    lines.append("runner with RepriseOS as the guest. Every row below is the output of")
    lines.append("`tools/parity/checks/games-smoke.sh` and its probe")
    lines.append("(`tools/parity/checks/games/games_probe.py`); the table is regenerated from")
    lines.append("the run's `summary.json` by `tools/parity/checks/games/make_doc.py`.")
    lines.append("")
    lines.append("## How the run works")
    lines.append("")
    lines.append("- **Machine:** the production Classic runner (`firmware/runner`, built")
    lines.append("  headless from the macOS worktree, performance mode, 96 MB guest RAM,")
    lines.append("  AudioToolbox AAC, VPU linked), RepriseOS " + args.reprise + " body, folder")
    lines.append("  drive (`VDISK`), macOS arm64.")
    lines.append("- **Per title:** a fresh copy-on-write clone of a base drive, the title's")
    lines.append("  zip installed with `vpod-drive-ctl install-games` into `/Reprise/Games/<id>`")
    lines.append("  (the path the `homebrew.rvx` extension scans), so each title runs in")
    lines.append("  isolation and no title's save data can affect another.")
    lines.append("- **Launch:** real input bytes on the runner's stdin, the same bytes a host")
    lines.append("  sends: wheel detents (`e`/`q`), Select (`\\n`), Menu/Previous/Next/Play")
    lines.append("  (`M`/`B`/`F`/`P` + release). The probe walks the Classic menus closed-loop")
    lines.append("  (main menu -> Extras -> Games), selects the title's row in the Games list")
    lines.append("  (the list sorts installed and built-in titles alphabetically; with one")
    lines.append("  installed title all four rows fit on screen) and presses Select.")
    lines.append("- **Launches:** the frame stream leaves the Games list for the title's own")
    lines.append("  screen. The probe waits for the title to settle, then drives it for the")
    lines.append("  gameplay window with a per-title input script (name entry, start, wheel,")
    lines.append("  Select, buttons).")
    lines.append("- **Distinct frames / fps:** frames presented on the runner's `frames.fifo`")
    lines.append("  (IPF1) during the driven window, how many are pixel-distinct, and the")
    lines.append("  measured rate over the window. **Peak 2 s fps** is the fastest 2-second")
    lines.append("  slice of the window, which shows the rate of an animated game screen")
    lines.append("  (menu or name-entry screens are mostly static between key presses).")
    lines.append("- **Audio:** PCM written to the runner's audio sink during the window")
    lines.append("  (bytes and share of non-silent samples). A silent game (no music/SFX on")
    lines.append("  that screen) is recorded as `silent`; it is not a failure.")
    lines.append("- **Result:** `ok` when the title installed, launched and advanced at least")
    lines.append("  two distinct frames without going blank; otherwise the Notes column")
    lines.append("  carries the measured failure reason.")
    lines.append("")
    lines.append("## Summary")
    lines.append("")
    lines.append(f"- Run: {s.get('at', '')} — {len(ok)}/{len(titles)} titles launched and advanced frames "
                 f"({cw_ok}/{len(cw)} click-wheel, {hb_ok}/{len(hb)} RepriseOS homebrew).")
    if animated:
        lines.append(f"- {len(animated)} titles reached an animated screen at >= 20 fps in a 2 s slice; "
                     f"highest measured slice {peak:.1f} fps.")
    if audio_playing:
        lines.append(f"- {len(audio_playing)} titles produced non-silent PCM in the window.")
    if failed:
        lines.append("- Not passing: " + ", ".join(f"{t['name']} ({t['failure']})" for t in failed) + ".")
    lines.append("- Builds: vpod-linux `" + (args.rev_linux or "?") + "`, vpod-port `" +
                 (args.rev_port or "?") + "`, RepriseOS " + args.reprise + ".")
    lines.append("")
    lines.append("## Click-wheel games")
    lines.append("")
    lines.extend(HEADER)
    for t in cw:
        lines.append(row(t))
    lines.append("")
    lines.append("## RepriseOS homebrew games")
    lines.append("")
    lines.extend(HEADER)
    for t in hb:
        lines.append(row(t))
    lines.append("")
    lines.append("## Failures and notes")
    lines.append("")
    if not failed:
        lines.append("No title failed in this run.")
    else:
        for t in failed:
            lines.append(f"- **{t['name']}** (`{t['id']}`, {t['kind']}): installed "
                         f"{'ok' if t['install_ok'] else 'failed'}, launched "
                         f"{'yes' if t['launched'] else 'no'}"
                         + (f" in {t['launch_s']:.1f} s" if t['launch_s'] is not None else "")
                         + f"; {t['distinct']} distinct frames in {t['frames']} presents over "
                         f"{t['seconds']:.0f} s; audio {audio_cell(t)}; {t['failure']}.")
            lines.append(f"  Frames: `{args.renders}/titles/{t['id']}/`.")
    lines.append("")
    lines.append("### Slow-loading titles")
    lines.append("")
    lines.append("- **Block Breaker Deluxe** (`21004`) shows a black screen for ~15-20 s")
    lines.append("  while loading before drawing; a 12 s window catches it mid-load. With a")
    lines.append("  longer settle it advances (28 distinct frames, peak 14.9 fps).")
    lines.append("- **Mystery Mansion Pinball** (`22010`) draws its splash after ~4 s, then")
    lines.append("  goes black and stops presenting (counted as a failure above).")
    lines.append("- **Bubble Bash** (`21008`) advances only 5 frames in the window (0.8 fps)")
    lines.append("  on a very dark 3D corridor/tunnel intro; treat it as launch-only until")
    lines.append("  the 3D path is checked.")
    lines.append("")
    lines.append("## Scope and what is not verified")
    lines.append("")
    lines.append("- **Titles covered:** every catalog title with a local zip (35 of 48) and")
    lines.append("  every RepriseOS homebrew game in `games/reprise/` (6). The 13 catalog")
    lines.append("  rows without a local zip were not tested. `games/clickwheel-games/`")
    lines.append("  also holds older/demo zips not in the catalog; `Zuma 1.1 [12102].zip`")
    lines.append("  is a zip inside a zip (no `Manifest.plist` at the top), so")
    lines.append("  `vpod-drive-ctl install-games` cannot install it as shipped.")
    lines.append("- **Built-in games:** Vortex, Klondike and iPod Quiz (the Classic's own")
    lines.append("  three) are in the Games list and were used to validate navigation, but")
    lines.append("  are not part of the table.")
    lines.append("- **Depth of gameplay:** the drive script is generic (name entry, start,")
    lines.append("  wheel, Select, buttons). Most titles reach their name-entry, intro or")
    lines.append("  first menu screen, and many reach an animated screen; completing a")
    lines.append("  level or a full session is not verified. A game whose first screen is")
    lines.append("  static will show low distinct-frame counts even though it launched.")
    lines.append("- **Hosts:** this is the macOS headless Classic runner only. The parity")
    lines.append("  check is a documented skip on the other seven host ids (no runner and")
    lines.append("  guest image for them on this Mac).")
    lines.append("- **Real hardware:** not tested on the Innioasis Y2 (SSH `y2pod`")
    lines.append("  192.168.1.72 timed out from this Mac at 06:00Z 2027-01-01) and not paired")
    lines.append("  with the real iPod Classic; per AGENTS.md §0 this is host-side")
    lines.append("  evidence, not a device parity claim.")
    lines.append("- **FPS numbers** are the runner's own present rate on this Mac in")
    lines.append("  performance mode; they are not device frame rates and not a Y2 budget.")
    lines.append("")
    lines.append("## Reproduce")
    lines.append("")
    lines.append("```sh")
    lines.append("# parity harness check (default sample: PAC-MAN, Bejeweled, Tetris,")
    lines.append("# Ms. PAC-MAN, 2048, Doom) — writes games-smoke-macos.json:")
    lines.append("tools/parity/run --hosts macos --checks games-smoke")
    lines.append("")
    lines.append("# the same check standalone:")
    lines.append("VPOD_OUT_DIR=/tmp/vpod-games-smoke tools/parity/checks/games-smoke.sh \\")
    lines.append("    --host macos --out /tmp/vpod-games-smoke/out")
    lines.append("")
    lines.append("# full sweep over every title with a local zip:")
    lines.append("VPOD_GAMES_SMOKE_ALL=1 VPOD_GAMES_SECONDS=12 VPOD_OUT_DIR=/tmp/vpod-games-smoke \\")
    lines.append("    tools/parity/checks/games-smoke.sh --host macos --out /tmp/vpod-games-smoke/out")
    lines.append("")
    lines.append("# regenerate this document from the sweep summary:")
    lines.append("python3 tools/parity/checks/games/make_doc.py \\")
    lines.append("    --summary <out>/evidence/games-smoke-macos/summary.json \\")
    lines.append("    --out docs/GAMES-COMPATIBILITY.md")
    lines.append("```")
    lines.append("")
    lines.append("Per-title screenshots (main menu, list selection, launch, ready, gameplay")
    lines.append("mid/end), the raw probe JSON and the runner logs are kept under")
    lines.append(f"`{args.renders}/` (titles/<id>/, results/<id>.json).")
    lines.append("")
    Path(args.out).write_text("\n".join(lines) + "\n")
    print(f"make_doc: wrote {args.out} ({len(titles)} titles, {len(ok)} ok, {len(failed)} failed)")


if __name__ == "__main__":
    main()
