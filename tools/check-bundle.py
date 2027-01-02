#!/usr/bin/env python3
"""check-bundle: enforce the firmware bundling policy on a built artifact.

docs/BUNDLING.md is the policy; tools/bundle-policy.json is the same policy in
machine-readable form. This tool checks one artifact (an app bundle directory,
a zip, an apk or a tar.gz) against a target and variant:

    tools/check-bundle.py --target macos --variant direct   --path vPod.app
    tools/check-bundle.py --target macos --variant appstore --path vPod.app
    tools/check-bundle.py --target android --variant play   --path vPod.apk

Every variant carries the same firmware payload set. A self-installed variant
boots RepriseOS by default. A store variant boots Rockbox 4.0 stable (with its
forks) by default, ships the payloads undisclosed, carries no game or
click-wheel catalog, and its user-facing copy names the guest "RepriseOS"
(never iPod, osos or 2.0.5).
Exit 0 when the artifact conforms, 1 when it does not, 2 when the policy
itself has no such target or variant.

    --json    print one JSON object instead of the line report
    --policy  a different bundle-policy.json (default: beside this tool)
"""

from __future__ import annotations

import argparse
import fnmatch
import gzip
import io
import json
import os
import plistlib
import re
import sys
import tarfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def natural(path: str) -> str:
    """Normalise an archive member or path for matching."""
    p = path.replace("\\", "/")
    while p.startswith("./"):
        p = p[2:]
    return p.lstrip("/")


def matches(rel: str, pattern: str) -> bool:
    """A pattern matches a base name, a path component tail, or the whole path."""
    if fnmatch.fnmatchcase(rel, pattern):
        return True
    if "/" not in pattern and fnmatch.fnmatchcase(rel.rsplit("/", 1)[-1], pattern):
        return True
    if rel.endswith("/" + pattern):
        return True
    return False


def _tar_entries(blob: bytes) -> list[tuple[str, int]] | None:
    """Tar members from raw bytes, walking the concatenated archives by hand so
    that a zero end-of-archive block in one member does not hide the next
    (Alpine apk = signature tar + control tar + data tar in one gzip stream).
    None when the bytes hold no tar header at all."""
    out: list[tuple[str, int]] = []
    off, n, seen = 0, len(blob), False
    while off + 512 <= n:
        hdr = blob[off:off + 512]
        if hdr == b"\0" * 512:
            off += 512
            continue
        try:
            ti = tarfile.TarInfo.frombuf(hdr, "utf-8", "surrogateescape")
        except (tarfile.TarError, ValueError):
            off += 512
            continue
        seen = True
        if ti.isfile():
            out.append((natural(ti.name), ti.size))
        off += 512 + ((ti.size + 511) // 512) * 512
    return out if seen else None


def _alpine_tar(path: Path) -> list[tuple[str, int]] | None:
    """An Alpine apk is concatenated gzip members (signature, control, data);
    read every member as one stream so the control member's end marker does
    not hide the data member."""
    try:
        with gzip.open(path, "rb") as gz:
            blob = gz.read()
    except (OSError, EOFError):
        return None
    return _tar_entries(blob)


def collect(path: Path) -> list[tuple[str, int]]:
    """Every (path, size) inside a directory, zip or tar archive. The format
    is detected from content, not the file name: an Alpine apk ends in .apk
    but is a gzip tar, while Android apks are zips."""
    if path.is_dir():
        out: list[tuple[str, int]] = []
        for root, _dirs, files in os.walk(path):
            for name in files:
                full = Path(root) / name
                try:
                    size = full.stat().st_size
                except OSError:
                    continue
                out.append((natural(str(full.relative_to(path))), size))
        return out
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as zf:
            return [(natural(i.filename), i.file_size) for i in zf.infolist() if not i.is_dir()]
    entries = _alpine_tar(path)
    if entries is None:
        try:
            entries = _tar_entries(path.read_bytes())
        except OSError:
            entries = None
    if entries is None:
        raise SystemExit(f"{path}: not a directory, zip or tar archive")
    return entries


def check(policy: dict, target: str, variant: str, entries: list[tuple[str, int]],
          flavour: str = "vpod") -> dict:
    """Evaluate the policy against the collected entries."""
    targets = policy.get("targets", {})
    if target not in targets:
        print(f"unknown target {target!r}; policy has {', '.join(sorted(targets))}", file=sys.stderr)
        raise SystemExit(2)
    tinfo = targets[target]
    variants = tinfo.get("variants", {})
    if variant not in variants:
        print(f"unknown variant {variant!r} for {target}; policy has {', '.join(sorted(variants))}", file=sys.stderr)
        raise SystemExit(2)
    klass_name = variants[variant]
    if flavour == "vpod-play" and klass_name == "store":
        klass_name = "store-play"
    klass = policy["classes"][klass_name]

    requirements = list(klass.get("require", []))
    requirements += list(tinfo.get("extra_require", []))
    forbidden = list(klass.get("forbid", [])) + list(tinfo.get("extra_forbid", []))

    failures: list[dict] = []
    passed: list[dict] = []

    for req in requirements:
        hits = [(rel, size) for rel, size in entries
                if any(matches(rel, pat) for pat in req["match"])
                and size >= int(req.get("min_bytes", 0))]
        need = int(req.get("min_count", 1))
        item = {"id": req["id"], "what": req.get("what", req["id"]), "found": len(hits),
                "needed": need,
                "sample": sorted(rel for rel, _ in hits)[:3]}
        if len(hits) >= need:
            passed.append(item)
        else:
            item["expected"] = req["match"]
            failures.append(item)

    for rule in forbidden:
        hits = sorted(rel for rel, _ in entries if any(matches(rel, pat) for pat in rule["match"]))
        if hits:
            failures.append({"id": rule["id"], "forbidden": True,
                             "why": rule.get("why", "not allowed in this variant"),
                             "found": hits[:8], "count": len(hits)})

    warnings: list[dict] = []
    if klass_name in ("store", "store-play"):
        strict = target in policy.get("store_copy", {}).get("strict_targets", [])
        copy_failures, copy_warnings = check_store_copy(
            policy, entries, strict,
            klass.get("default_guest") if klass_name == "store-play" else None)
        failures += copy_failures
        warnings += copy_warnings

    return {"schema": 1, "target": target, "variant": variant, "class": klass_name,
            "flavour": flavour, "default_guest": klass.get("default_guest", ""),
            "ok": not failures, "passed": passed, "failures": failures,
            "warnings": warnings, "files": len(entries)}


# Store variants ship a store-copy.json built from tools/store-copy.json: the
# listing description and the guest labels a person sees. The same terms
# (iPod, osos, 2.0.5) must never reach a store build's Info.plist either.
COPY_KEYS = ("description", "default_guest")


def check_store_copy(policy: dict, entries: list[tuple[str, int]],
                     strict: bool = True, want_guest: str | None = None) -> tuple[list[dict], list[dict]]:
    """Store copy must carry the mandated description, boot the class's default
    guest and stay free of iPod / Apple / osos / 2.0.5 in app metadata. A vPod
    store variant boots Rockbox; a vPod Play store variant boots RepriseOS.
    App Store targets are strict (a hit fails the build); a Play Store variant
    may name them, so a hit is a warning there and the in-app copy stays clean."""
    copy = policy.get("store_copy", {})
    want_desc = copy.get("description", "")
    want_guest = want_guest or copy.get("default_guest", "Rockbox")
    terms = [str(t).lower() for t in copy.get("forbid_terms", [])]
    failures: list[dict] = []
    warnings: list[dict] = []

    data = None
    for rel, size in entries:
        if rel.rsplit("/", 1)[-1] == "store-copy.json":
            data = _read_small(rel, size)
            break
    try:
        copy_json = json.loads(data) if data else {}
    except ValueError:
        copy_json = {}
    if data is not None:
        if copy_json.get("description") != want_desc:
            failures.append({"id": "store-copy-description", "what": "store listing description",
                             "expected": want_desc, "found": copy_json.get("description", "(missing)")})
        if copy_json.get("default_guest") != want_guest:
            failures.append({"id": "store-copy-default-guest", "what": "default guest",
                             "expected": want_guest, "found": copy_json.get("default_guest", "(missing)")})
        play = copy_json.get("play")
        if want_guest == "RepriseOS" and isinstance(play, dict) and play.get("default_guest") != want_guest:
            failures.append({"id": "store-copy-play-default-guest", "what": "vPod Play default guest",
                             "expected": want_guest, "found": play.get("default_guest", "(missing)")})

    blobs = []
    if data:
        blobs.append(("store-copy.json", _plist_text(data)))
    for rel, _size in entries:
        base = rel.rsplit("/", 1)[-1]
        if base in ("Info.plist", "AndroidManifest.xml", "strings.xml") or base.endswith(".xcconfig"):
            text = _read_small(rel, 0)
            if text:
                blobs.append((rel, _plist_text(text)))
    for rel, text in blobs:
        low = text.lower()
        for term in terms:
            if term in low:
                item = {"id": "store-copy-term", "forbidden": True,
                        "why": f"a store build must not show '{term}' to the user",
                        "found": [rel], "count": 1}
                (failures if strict else warnings).append(item)
                break
    return failures, warnings


def _plist_text(text: str) -> str:
    """User-visible values only: for a plist (XML or binary) the string values,
    never the Apple DOCTYPE/DTD boilerplate or com.apple.* identifiers; for XML
    manifests the element text and attribute values without namespace URLs."""
    try:
        obj = plistlib.loads(text.encode("utf-8"))
    except Exception:
        obj = None
    if isinstance(obj, dict):
        out: list[str] = []
        def walk(o: object) -> None:
            if isinstance(o, str):
                out.append(o)
            elif isinstance(o, dict):
                for k, v in o.items():
                    if not str(k).startswith("com.apple."):
                        walk(v)
            elif isinstance(o, (list, tuple)):
                for v in o:
                    walk(v)
        walk(obj)
        return "\n".join(out)
    # Not a plist: strip DOCTYPE/namespace boilerplate, keep text and attributes.
    text = re.sub(r"<!DOCTYPE[^>]*>", " ", text)
    text = re.sub(r"xmlns(?::\w+)?=\"[^\"]*\"", " ", text)
    return text


# Files are read from the artifact itself: store-copy.json and Info.plist are
# tiny, so a bounded read of the real member keeps the check honest.
_ARTIFACT = None


def _read_small(rel: str, size: int) -> str | None:
    path = _ARTIFACT
    if path is None or size > 4_000_000:
        return None
    try:
        if path.is_dir():
            return (path / rel).read_text(encoding="utf-8", errors="replace")
        if zipfile.is_zipfile(path):
            with zipfile.ZipFile(path) as zf:
                for info in zf.infolist():
                    if natural(info.filename) == rel:
                        return zf.read(info).decode("utf-8", errors="replace")
            return None
        blob = None
        with gzip.open(path, "rb") as gz:
            blob = gz.read()
        if blob is not None:
            off, n = 0, len(blob)
            while off + 512 <= n:
                hdr = blob[off:off + 512]
                try:
                    ti = tarfile.TarInfo.frombuf(hdr, "utf-8", "surrogateescape")
                except (tarfile.TarError, ValueError):
                    off += 512
                    continue
                start = off + 512
                if ti.isfile() and natural(ti.name) == rel:
                    return blob[start:start + ti.size].decode("utf-8", errors="replace")
                off = start + ((ti.size + 511) // 512) * 512
    except (OSError, KeyError, EOFError, zipfile.BadZipFile, tarfile.TarError):
        return None
    return None


def report(result: dict) -> None:
    """Human lines for a build log: one line per requirement plus the verdict."""
    head = f"{result['target']}/{result['variant']} ({result['class']})"
    for p in result["passed"]:
        sample = ", ".join(p["sample"])
        print(f"  ok    {head}: {p['id']} — {p['found']} x {p['what']} ({sample})")
    for f in result["failures"]:
        if f.get("forbidden"):
            print(f"  FAIL  {head}: {f['id']} — {f['count']} forbidden file(s): "
                  f"{', '.join(f['found'])} ({f['why']})")
        elif "needed" in f:
            print(f"  FAIL  {head}: {f['id']} — {f['what']} needs {f['needed']}, "
                  f"found {f['found']} (expected one of {', '.join(f['expected'])})")
        else:
            print(f"  FAIL  {head}: {f['id']} — {f['what']}: expected {f['expected']!r}, "
                  f"found {f['found']!r}")
    for w in result.get("warnings", []):
        print(f"  WARN  {head}: {w['id']} — {', '.join(w['found'])} ({w['why']})")
    print(f"{'PASS' if result['ok'] else 'FAIL'} {head}: "
          f"{len(result['passed'])} requirements met, {len(result['failures'])} failed, "
          f"{result['files']} files")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--target", required=True)
    parser.add_argument("--variant", default="direct")
    parser.add_argument("--flavour", default="vpod", choices=["vpod", "vpod-play"])
    parser.add_argument("--path", required=True, type=Path)
    parser.add_argument("--policy", type=Path, default=HERE / "bundle-policy.json")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    policy = json.loads(args.policy.read_text(encoding="utf-8"))
    if not args.path.exists():
        raise SystemExit(f"{args.path}: no such artifact")
    global _ARTIFACT
    _ARTIFACT = args.path
    result = check(policy, args.target, args.variant, collect(args.path), args.flavour)
    if args.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    else:
        report(result)
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
