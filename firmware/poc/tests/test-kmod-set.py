#!/usr/bin/env python3
"""Check that build-modules.sh and install-vpod.py agree on the module set.

The builder's copy list is the set it produces; KMOD plus UNSHIPPED in
firmware/install-vpod.py is the set the package knows about. A module on only
one side is a drift error: built but never shipped, or required but never
built. No kernel build and no network access is needed.
"""
import importlib.util
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
BUILDER = ROOT / "firmware/poc/kmod/kernel/build-modules.sh"
INSTALLER = ROOT / "firmware/install-vpod.py"

spec = importlib.util.spec_from_file_location("install_vpod", INSTALLER)
iv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(iv)

text = BUILDER.read_text()
copy = re.search(r"^cp ((?:[^\n]|\\\n)+?)\s*\"\$WORK/out/\"", text, re.M)
if copy is None:
    sys.exit("FAIL: the builder's copy list into $WORK/out/ was not found")
built = {pathlib.Path(p).name for p in re.findall(r"[\w./-]+\.ko", copy.group(1))}
known = {name for name, _ in iv.KMOD} | set(iv.UNSHIPPED)

fail = False
for name in sorted(built - known):
    print(f"FAIL: {name} is built but missing from KMOD/UNSHIPPED in {INSTALLER}")
    fail = True
for name in sorted(known - built):
    print(f"FAIL: {name} is in KMOD/UNSHIPPED but is not built by {BUILDER}")
    fail = True
if fail:
    sys.exit(1)
print(f"ok: builder and installer agree on {len(built)} modules")
