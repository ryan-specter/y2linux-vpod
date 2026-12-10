#!/usr/bin/env python3
"""Resolve every image reference in every markdown file in the tree the way
GitHub does.

The gate covers all of it: `git ls-tree -r HEAD` lists the markdown files, and
every one of them is scanned, including `README.md`, `docs/`, `captures/`,
`journal/`, `comms/`, `AGENTS.md` and any page added later. Nothing is excluded
because of which folder it lives in.

Strict by design: a reference must name a path that is relative to the directory
of the file that contains it, and that path must exist in `git ls-tree -r HEAD`.
There is no fallback that matches a bare file name somewhere else in the tree, so
a wrong directory is reported instead of hidden.

What counts as a reference:

* a markdown image target, `![alt](target)` or `![alt](<target>)`;
* a markdown link whose target ends in an image extension, `[text](target)`;
* an inline code span that names one image file, `` `target` ``.

A fenced block is skipped: a command example names paths the operator supplies
and is not a link. Inside a fenced block, a line that embeds an image with
`![](...)` is still counted, because that does render as text an operator can
follow.

A target may carry an optional `"title"` or `'title'`, may be wrapped in
`<...>`, may carry a `#fragment` or a query, and may be percent-encoded; all are
removed before the path is resolved, which is the order GitHub applies them in.
Absolute URLs, paths starting at the repository root, paths that climb above it,
and globs are reported, because GitHub renders none of them.

Usage: check-evidence-links.py [--all]
  --all   also print every resolved reference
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


def git_paths():
    out = subprocess.run(["git", "ls-tree", "-r", "--name-only", "HEAD"],
                         cwd=ROOT, capture_output=True, text=True, check=True)
    return [line for line in out.stdout.splitlines() if line]


def group_of(path):
    """The file group a reference is counted in, for the per-group report."""
    if "/" not in path:
        return "root"
    head = path.split("/", 1)[0]
    if head == "docs" and path.startswith("docs/evidence/"):
        return "docs/evidence"
    return head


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
        found = []
        for pattern in (MD_IMAGE, MD_LINK):
            for match in pattern.finditer(line):
                clean = strip_target(match.group(1))
                if clean.lower().endswith(IMAGE_EXT):
                    found.append(clean)
        if not in_fence:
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
    paths = git_paths()
    tree = set(paths)
    docs = [p for p in paths if p.endswith(".md")]

    per_group = {}
    resolved = []
    problems = []
    for doc in docs:
        group = group_of(doc)
        for number, target in references_in(doc):
            per_group.setdefault(group, {"total": 0, "bad": 0})["total"] += 1
            status, path = classify(doc, target, tree)
            where = f"{doc}:{number}"
            if status == "OK":
                resolved.append(f"OK       {path:<60} {where}")
            else:
                per_group[group]["bad"] += 1
                problems.append(f"{status:<8} {target:<60} {where}")

    if show_all:
        for line in resolved:
            print(line)
    for line in problems:
        print(line)

    print(f"\nscanned {len(docs)} markdown files at HEAD")
    for group in sorted(per_group):
        counts = per_group[group]
        print(f"  {group:<14} references {counts['total']:>4}  unresolved {counts['bad']:>3}")
    total = sum(c["total"] for c in per_group.values())
    print(f"\nreferences {total}, resolved {len(resolved)}, unresolved {len(problems)}")

    named = "\n".join(resolved)
    unnamed = [p for p in sorted(tree)
               if re.match(r"^(captures|docs/evidence)/", p)
               and p.lower().endswith(IMAGE_EXT)
               and p not in named]
    if unnamed:
        print(f"\ntracked images no resolved reference names ({len(unnamed)}):")
        for path in unnamed:
            print(f"  {path}")

    print("\nVERDICT: clean" if not problems else f"\nVERDICT: {len(problems)} unresolved")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
