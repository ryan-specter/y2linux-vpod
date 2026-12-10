#!/usr/bin/env python3
"""Resolve every image reference in the documentation the way GitHub does.

Strict by design: a reference must name a path that is relative to the directory
of the file that contains it, and that path must exist in `git ls-tree -r HEAD`.
There is no fallback that matches a bare file name somewhere else in the tree, so
a wrong directory is reported instead of hidden.

The scanned surface is the documentation a reader opens on GitHub: `README.md`,
every `.md` under `docs/`, and every `.md` under `captures/`. `journal/` and
`comms/` are append-only logs in which a file name is a citation in the text and
not a link; they are reported separately by `--logs` and do not fail the check.

What counts as a reference:

* a markdown image target, `![alt](target)` or `![alt](<target>)`;
* a markdown link whose target ends in an image extension, `[text](target)`;
* an inline code span that names one image file, `` `target` ``, which is how the
  evidence READMEs list their captures.

Fenced blocks are skipped: a command example names paths the operator supplies
and is not a link. A target may carry an optional `"title"` or `'title'`, may be
wrapped in `<...>`, may carry a `#fragment` or query, and may be
percent-encoded; all are removed before the path is resolved. Targets that are
absolute URLs, start at the repository root (`/`), or point above it are
reported, because GitHub renders them against a different base, and a glob
(`*`, `{a,b}`) is reported because GitHub does not expand one.

Usage: check-evidence-links.py [--all] [--logs]
  --all    also print every resolved reference
  --logs   also report journal/, comms/ and AGENTS.md, without failing on them
"""

import os
import re
import subprocess
import sys
import urllib.parse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMAGE_EXT = (".png", ".jpg", ".jpeg", ".webp", ".gif")
IMAGE_PATH = re.compile(r"[^\s()<>\[\]`'\"]+\.(?:png|jpe?g|webp|gif)", re.IGNORECASE)
MD_IMAGE = re.compile(r"!\[[^\]]*\]\(\s*(<[^>]*>|[^\s)]+)(?:\s+[\"'][^\"']*[\"'])?\s*\)")
MD_LINK = re.compile(r"(?<!!)\[[^\]]*\]\(\s*(<[^>]*>|[^\s)]+)(?:\s+[\"'][^\"']*[\"'])?\s*\)")
CODE_SPAN = re.compile(r"`([^`\n]+)`")
FENCE = re.compile(r"^\s*(```|~~~)")
LOG_DIRS = ("journal/", "comms/")


def git_paths():
    out = subprocess.run(["git", "ls-tree", "-r", "--name-only", "HEAD"],
                         cwd=ROOT, capture_output=True, text=True, check=True)
    return [line for line in out.stdout.splitlines() if line]


def surface(paths):
    """The documentation files the strict gate covers, and the logs it reports."""
    docs = [p for p in paths
            if p.endswith(".md") and (p == "README.md"
                                      or p.startswith("docs/")
                                      or p.startswith("captures/"))]
    logs = [p for p in paths
            if p.endswith(".md") and (p.startswith(LOG_DIRS) or p == "AGENTS.md")]
    return docs, logs


def strip_target(raw):
    """Reduce a markdown target to the path it names, as GitHub reads it."""
    target = raw.strip()
    if target.startswith("<") and target.endswith(">"):
        target = target[1:-1].strip()
    target = target.split("#", 1)[0].split("?", 1)[0]
    return urllib.parse.unquote(target.strip())


def references_in(path):
    """Yield (line number, target) for every image reference in one file."""
    text = open(os.path.join(ROOT, path), encoding="utf-8", errors="replace").read()
    in_fence = False
    for number, line in enumerate(text.splitlines(), 1):
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        found = []
        for pattern in (MD_IMAGE, MD_LINK):
            for match in pattern.finditer(line):
                clean = strip_target(match.group(1))
                if clean.lower().endswith(IMAGE_EXT):
                    found.append(clean)
        for match in CODE_SPAN.finditer(line):
            span = match.group(1).strip()
            if IMAGE_PATH.fullmatch(span):
                found.append(strip_target(span))
        for target in found:
            yield number, target


def classify(doc, target, tree):
    """Return (status, resolved path or None) for one reference."""
    if re.match(r"^[a-z]+:", target, re.IGNORECASE) or target.startswith("//"):
        return "ABSOLUTE", None
    if any(ch in target for ch in "*{"):
        return "GLOB", None
    if target.startswith("/"):
        return "ROOTED", None
    relative = os.path.normpath(os.path.join(os.path.dirname(doc), target))
    if relative.startswith(".."):
        return "OUTSIDE", None
    if relative in tree:
        return "OK", relative
    return "MISS", None


def main():
    show_all = "--all" in sys.argv[1:]
    show_logs = "--logs" in sys.argv[1:]
    paths = git_paths()
    tree = set(paths)
    docs, logs = surface(paths)

    total = 0
    resolved = []
    problems = []
    for doc in docs:
        for number, target in references_in(doc):
            total += 1
            status, path = classify(doc, target, tree)
            where = f"{doc}:{number}"
            if status == "OK":
                resolved.append(f"OK       {path:<60} {where}")
            else:
                problems.append(f"{status:<8} {target:<60} {where}")

    if show_all:
        for line in resolved:
            print(line)
    for line in problems:
        print(line)
    print(f"\ndocumentation references {total}, resolved {len(resolved)}, "
          f"unresolved {len(problems)}")

    named = "\n".join(resolved)
    unnamed = [p for p in sorted(tree)
               if re.match(r"^(captures|docs/evidence)/", p)
               and p.lower().endswith(IMAGE_EXT)
               and p not in named]
    if unnamed:
        print(f"\ntracked images no resolved reference names ({len(unnamed)}):")
        for path in unnamed:
            print(f"  {path}")

    if show_logs:
        log_problems = 0
        for doc in logs:
            for number, target in references_in(doc):
                status, _path = classify(doc, target, tree)
                if status != "OK":
                    log_problems += 1
        print(f"\nlogs (not gated): {len(logs)} files, {log_problems} names that are "
              f"citations rather than links")

    print("\nVERDICT: clean" if not problems else f"\nVERDICT: {len(problems)} unresolved")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
