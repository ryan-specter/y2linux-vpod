#!/usr/bin/env python3
"""Resolve every image path named in the evidence READMEs and the docs against
the files git tracks at HEAD.

Read-only. Prints one line per reference, then a verdict, then the tracked
images that no README mentions. Exit status 0 when nothing is missing.

A reference resolves in three ways: as a repository path, as a path relative to
the README that names it, or as a bare file name that exists somewhere in the
tree. The third case is reported with the path it resolved to, because two
folders can hold files with the same name.
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMAGE = re.compile(r"[A-Za-z0-9_.\-/]+\.(?:png|jpe?g|webp|gif)", re.IGNORECASE)


def tracked():
    out = subprocess.run(["git", "ls-tree", "-r", "--name-only", "HEAD"],
                         cwd=ROOT, capture_output=True, text=True, check=True)
    return [line for line in out.stdout.splitlines() if line]


def docs_to_scan():
    """Every README and docs page that can name a capture: the top-level README,
    every .md under docs/ (including the per-session evidence folders, which is
    where most captures are named) and captures/README.md."""
    found = ["README.md", "captures/README.md"]
    for base in ("docs",):
        for dirpath, _dirs, names in os.walk(os.path.join(ROOT, base)):
            rel = os.path.relpath(dirpath, ROOT)
            for name in sorted(names):
                if name.endswith(".md"):
                    found.append(os.path.join(rel, name))
    return [d for d in dict.fromkeys(found) if os.path.isfile(os.path.join(ROOT, d))]


def main():
    tree = tracked()
    paths = set(tree)
    by_name = {}
    for path in tree:
        by_name.setdefault(os.path.basename(path), []).append(path)

    refs = 0
    missing = []
    ok_lines = []
    for doc in docs_to_scan():
        text = open(os.path.join(ROOT, doc), encoding="utf-8", errors="replace").read()
        # A fenced block is a command example, not a link: its paths are
        # arguments the operator supplies, so they are not resolved here.
        text = re.sub(r"```.*?```", "", text, flags=re.S)
        for token in sorted(set(IMAGE.findall(text))):
            refs += 1
            token = token.lstrip("./")
            if token.startswith("/"):
                token = token[1:]
            if token in paths:
                ok_lines.append(f"OK   {token:<52} {doc}")
            elif os.path.join(os.path.dirname(doc), token) in paths:
                ok_lines.append(f"OK   {os.path.join(os.path.dirname(doc), token):<52} {doc}")
            elif os.path.basename(token) in by_name:
                where = " ".join(by_name[os.path.basename(token)])
                ok_lines.append(f"OK   {token:<52} {doc} (by name: {where})")
            else:
                missing.append(f"MISS {token:<52} {doc}")

    for line in ok_lines:
        print(line)
    for line in missing:
        print(line)

    print(f"\nreferences {refs}, resolved {refs - len(missing)}, missing {len(missing)}")

    mentioned = "\n".join(ok_lines)
    unreferenced = []
    for path in tree:
        if not re.search(r"^(captures|docs/evidence)/", path):
            continue
        if not IMAGE.fullmatch(os.path.basename(path)):
            continue
        if os.path.basename(path) not in mentioned:
            unreferenced.append(path)

    if unreferenced:
        print("\ntracked images no README names:")
        for path in unreferenced:
            print(f"  {path}")

    print("\nVERDICT: clean" if not missing else f"\nVERDICT: {len(missing)} missing")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
