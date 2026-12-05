#!/usr/bin/env python3
"""List the application API tables in the retail Video image and what each reaches.

The retail image exports its services to loaded applications (click-wheel
games) as a chain of records. Each record is laid out as:

    +0   name, 32 bytes, NUL padded
    +32  version (1)
    +36  count N
    +40  pointer to the next record's name
    +44  N function pointers
    then a 16-byte hash, N again, and the magic 0x13061973

The chain starts at the "miscTBD" record (file offset 0x793fc) and ends at the
first record whose version is not 1.

For every table the script follows direct `bl`/`blx`/`b` edges in an objdump
listing of the image and counts how many exported functions reach each draw
boundary within DEPTH calls. It does not follow calls through registers, so a
count is a lower bound, and at large depths shared error/UI code links every
table to everything; depth 6 is the discriminating bound.

Usage: api-tables.py OSOS.BIN OBJDUMP.S [DEPTH]
Output: one line per table on stdout. No side effects.
"""
import bisect
import collections
import re
import struct
import sys

# The draw boundaries named in docs/RENDERING-PATHS.md.
TARGETS = {
    '2D flush 0x1650f8': 0x1650f8,
    'present 0x286b6c': 0x286b6c,
    'GL FIFO flush 0x27eefc': 0x27eefc,
    'fill 0xc01a4': 0xc01a4,
    'glyphs 0x1216a0': 0x1216a0,
}
CHAIN_HEAD = 0x793fc
RECORD_MAGIC = 0x13061973


def records(image):
    """Walk the record chain; return [(name, [function addresses])]."""
    word = lambda o: struct.unpack_from('<I', image, o)[0]
    out, o = [], CHAIN_HEAD
    while True:
        version, count, nxt = word(o + 32), word(o + 36), word(o + 40)
        if version != 1 or count > 1000:
            return out
        fns = [word(o + 44 + 4 * i) for i in range(count)]
        # The count is repeated after the 16-byte hash; a mismatch means the layout is wrong.
        assert word(o + 44 + 4 * count + 16) == count, hex(o)
        assert word(o + 44 + 4 * count + 20) == RECORD_MAGIC, hex(o)
        out.append((image[o:o + 32].split(b'\0')[0].decode('latin1'), fns))
        o = nxt


def call_graph(listing, extra_starts):
    """Build caller->callee edges between functions from an objdump listing.

    A function starts at any bl/blx target or exported address; an instruction
    belongs to the nearest start at or below it. Returns (edges, owner).
    """
    ins = []
    for line in open(listing):
        m = re.match(r'\s+([0-9a-f]+):\s+\S+\s+(\S+)\s+(?:0x)?([0-9a-f]+)?', line)
        if m:
            ins.append((int(m.group(1), 16), m.group(2),
                        int(m.group(3), 16) if m.group(3) else None))
    starts = set(extra_starts)
    starts.update(t for _, op, t in ins if op in ('bl', 'blx') and t is not None)
    order = sorted(starts)
    owner = lambda x: order[bisect.bisect_right(order, x) - 1]
    edges = collections.defaultdict(set)
    for a, op, t in ins:
        if op in ('bl', 'blx', 'b') and t is not None and owner(t) != owner(a):
            edges[owner(a)].add(owner(t))
    return edges, owner


def reach(edges, src, depth):
    """Set of functions reachable from src in at most depth direct calls."""
    seen, frontier = {src}, [src]
    for _ in range(depth):
        frontier = [y for x in frontier for y in edges.get(x, ()) if y not in seen]
        seen.update(frontier)
    return seen


def main():
    image = open(sys.argv[1], 'rb').read()
    depth = int(sys.argv[3]) if len(sys.argv) > 3 else 6
    tables = records(image)
    edges, owner = call_graph(sys.argv[2], [f for _, fs in tables for f in fs])
    for name, fns in tables:
        hits = collections.Counter()
        for f in fns:
            seen = reach(edges, owner(f), depth)
            hits.update(k for k, v in TARGETS.items() if owner(v) in seen)
        print('%-12s %3d exports, reach within %d calls: %s'
              % (name, len(fns), depth, dict(hits) or 'none'))


if __name__ == '__main__':
    main()
