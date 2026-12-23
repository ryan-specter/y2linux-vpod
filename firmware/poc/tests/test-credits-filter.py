#!/usr/bin/env python3
"""Credits CSV filter: inbound supporters, outbound projects, fixture cases.

A fixture with a negative line, innioasis, a duplicate name and anonymous
Supporter rows must produce the newest-first unique list. The old reader
kept every Name field, so this fixture fails that behaviour.
"""
from __future__ import annotations

import importlib.machinery
import importlib.util
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
GEN = ROOT / "tools" / "gen-credits-data"

loader = importlib.machinery.SourceFileLoader("gen_credits_data", str(GEN))
spec = importlib.util.spec_from_loader(loader.name, loader)
mod = importlib.util.module_from_spec(spec)
loader.exec_module(mod)

FIXTURE = """Name,Amount,Date,URL,Method,Message
Supporter,1,06/01/2026,,Ko-fi,
Ada,2,02/01/2026,,Ko-fi,
innioasis,3,04/01/2026,,PayPal,
Leska,-7,05/01/2026,,Boosty,
Ada,4,01/01/2026,,Ko-fi,
Supporter,5,03/01/2026,,Ko-fi,
Y1,6,07/01/2026,,PayPal,
"""

# Newest first. Both Supporters stay. Later Ada is dropped. Negatives, Innioasis and Y1 go.
EXPECTED = ["Supporter", "Supporter", "Ada"]
OLD_FILTER = ["Supporter", "Ada", "innioasis", "Leska", "Ada", "Supporter", "Y1"]


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "donors.csv"
        path.write_text(FIXTURE, encoding="utf-8")
        got = mod.inbound_names(path)
        if got != EXPECTED:
            raise SystemExit(f"FAIL: inbound {got!r} != {EXPECTED!r}")
        if got == OLD_FILTER:
            raise SystemExit("FAIL: filter still matches the old Name-only reader")
        outbound = mod.outbound_names(path)
        if outbound != ["Leska"]:
            raise SystemExit(f"FAIL: outbound {outbound!r}")

    live = ROOT / "licenses" / "donors.csv"
    names = mod.inbound_names(live)
    if any(n.casefold() in {"innioasis", "y1"} or n.casefold().startswith("innioasis") for n in names):
        raise SystemExit("FAIL: Innioasis or Y1 still in the supporter list")
    if "Leska (Better-Y dev)" in names or "Theme Creator Panda" in names:
        raise SystemExit("FAIL: an outbound recipient is still listed as a supporter")
    named = [n for n in names if not mod.is_anonymous(n)]
    if len(named) != len({n.casefold() for n in named}):
        raise SystemExit("FAIL: a named supporter appears twice")
    if names[0] != "Clemens B":
        raise SystemExit(f"FAIL: newest supporter is {names[0]!r}, expected Clemens B")
    projects = mod.projects()
    if "Rockbox" in projects or "nugget-y1" in projects:
        raise SystemExit(f"FAIL: unproven project still listed: {projects}")
    if "The Solar Project" not in projects:
        raise SystemExit(f"FAIL: proven outbound missing: {projects}")
    print("test-credits-filter: PASS")
    print("fixture:", ", ".join(got))
    print(f"live inbound unique: {len(names)}; projects: {len(projects)}")


if __name__ == "__main__":
    main()
