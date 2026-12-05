#!/usr/bin/env python3
"""Summarise and check the vPod USB bridge's SCSI trace.

The bridge writes one line per command block wrapper (CBW), command status
wrapper (CSW) and periodic timing sample to ``/data/podium/logs/usb-bridge.log``.
This tool turns that text into a host-side view: which SCSI commands the host
sent, which blocks it read or wrote, which INQUIRY VPD pages it asked for, and
whether the sequence needed to discover, mount, sync or initialise an iPod was
present.  It reads the bridge log, not a raw USB bus capture; control requests
and bulk payload bytes are outside it.

Usage::

    ssh y2pod 'cat /data/podium/logs/usb-bridge.log' | tools/usb-trace.py
    tools/usb-trace.py --check /tmp/usb-bridge.log
    tools/usb-trace.py --json /tmp/usb-bridge.log
    tools/usb-trace.py --jsonl /tmp/usb-bridge.log > /tmp/usb.jsonl
    tools/usb-trace.py --compare real-ipod.log vpod.log
    tools/usb-trace.py --selftest

Exit status is 0 for a successful parse or selftest, 1 for bad usage or a
failed selftest.  ``--check`` reports coverage but does not fail when a host
has not performed an optional step (most hosts never send FORMAT UNIT).
"""

from __future__ import annotations

import argparse
import io
import json
import re
import statistics
import sys
from collections import Counter
from typing import Any, Dict, List, Optional, TextIO, Tuple

# SCSI operation codes seen from iPod hosts and the kernel's usb-storage path.
OP_NAMES = {
    0x00: "TEST UNIT READY",
    0x03: "REQUEST SENSE",
    0x04: "FORMAT UNIT",
    0x12: "INQUIRY",
    0x15: "MODE SELECT(6)",
    0x1A: "MODE SENSE(6)",
    0x1B: "START STOP UNIT",
    0x1E: "PREVENT ALLOW MEDIUM REMOVAL",
    0x25: "READ CAPACITY(10)",
    0x28: "READ(10)",
    0x2A: "WRITE(10)",
    0x2F: "VERIFY(10)",
    0x35: "SYNCHRONIZE CACHE(10)",
    0x3B: "WRITE BUFFER",
    0x41: "WRITE SAME(10)",
    0x42: "UNMAP",
    0x48: "SANITIZE",
    0x55: "MODE SELECT(10)",
    0x5A: "MODE SENSE(10)",
    0x9E: "READ CAPACITY(16)",
    0xA0: "REPORT LUNS",
    0xA8: "READ(12)",
    0xAA: "WRITE(12)",
    0xAE: "WRITE(16)",
    0x88: "READ(16)",
}

READ_OPS = {0x28, 0x88, 0xA8}
WRITE_OPS = {0x2A, 0xAA, 0xAE}

# The bridge log carries CBW/CSW, data directions and timing, not raw USB
# packets; add a usbmon/pcap source when byte-level payload comparison is needed.

# A bridge line starts with the Unix time of the event.  The payload follows.
RE_LINE = re.compile(r"^(\d{9,})\s+(.*)$")
RE_CBW = re.compile(r"^CBW\s+(.*)$")
RE_INQUIRY = re.compile(
    r"^INQUIRY evpd ([01])(?: page (0x[0-9a-fA-F]+))? alloc (\d+) "
    r"\((\d+) bytes\); tag ([0-9a-fA-F]+)$"
)
RE_OP = re.compile(
    r"^op 0x([0-9a-fA-F]{2})"
    r"(?: lba (\d+) blocks (\d+) \((\d+) bytes\))?"
    r"(?: \((\d+) bytes\))?; tag ([0-9a-fA-F]+)$"
)
RE_INQUIRY_CSW = re.compile(
    r"^INQUIRY page (0x[0-9a-fA-F]+): CSW status (\d+) residue (\d+)$"
)
RE_CSW = re.compile(r"^CSW status (\d+) residue (\d+)$")
RE_TIMING = re.compile(
    r"^scsi timing: (\d+) commands in (\d+) ms"
    r"(?:; avg ms: to first data ([0-9.]+), data ([0-9.]+), "
    r"between commands ([0-9.]+))?$"
)

# A check item names the operation codes that satisfy it.  Each item is shown
# as one row so a trace can be compared with a known-good iPod capture.
CHECKS: List[Tuple[str, str, Tuple[int, ...]]] = [
    ("discovery", "INQUIRY (0x12)", (0x12,)),
    ("discovery", "TEST UNIT READY (0x00)", (0x00,)),
    ("discovery", "REQUEST SENSE (0x03)", (0x03,)),
    ("discovery", "READ CAPACITY (0x25/0x9e)", (0x25, 0x9E)),
    ("discovery", "MODE SENSE (0x1a/0x5a)", (0x1A, 0x5A)),
    ("discovery", "REPORT LUNS (0xa0)", (0xA0,)),
    ("discovery", "PREVENT/ALLOW (0x1e)", (0x1E,)),
    ("discovery", "START STOP UNIT (0x1b)", (0x1B,)),
    ("data", "READ(10) (0x28)", (0x28,)),
    ("data", "WRITE(10) (0x2a)", (0x2A,)),
    ("data", "SYNCHRONIZE CACHE (0x35)", (0x35,)),
    ("data", "VERIFY(10) (0x2f)", (0x2F,)),
    ("initialise", "FORMAT UNIT (0x04)", (0x04,)),
    ("initialise", "MODE SELECT (0x15/0x55)", (0x15, 0x55)),
    ("initialise", "WRITE SAME / UNMAP / SANITIZE (0x41/0x42/0x48)", (0x41, 0x42, 0x48)),
]

# The partition map lives at the start of the disk.  A write there is how
# Disk Utility and Windows initialise a disk without a SCSI FORMAT UNIT.
PARTITION_LBAS = range(0, 4)


def op_name(op: int) -> str:
    """Return the SCSI name for an operation code, or a vendor label."""
    if op in OP_NAMES:
        return OP_NAMES[op]
    if 0xC0 <= op <= 0xCF:
        return "vendor-specific (Apple)"
    if 0x80 <= op <= 0x9F:
        return "vendor/16-byte command"
    return "unknown"


def parse_line(line: str) -> Optional[Dict[str, Any]]:
    """Parse one bridge log line into an event, or return None.

    The parser is deliberately tolerant: an unrecognised line is ignored so a
    newer bridge can add log lines without breaking an older analyzer.
    """
    m = RE_LINE.match(line.rstrip("\n"))
    if not m:
        return None
    ts = int(m.group(1))
    rest = m.group(2)

    if rest.startswith("CBW "):
        body = RE_CBW.match(rest).group(1)  # type: ignore[union-attr]
        inq = RE_INQUIRY.match(body)
        if inq:
            evpd = int(inq.group(1))
            page = int(inq.group(2), 16) if inq.group(2) else None
            return {
                "kind": "cbw",
                "ts": ts,
                "op": 0x12,
                "inquiry": True,
                "evpd": evpd,
                "page": page,
                "alloc": int(inq.group(3)),
                "bytes": int(inq.group(4)),
                "tag": int(inq.group(5), 16),
            }
        op = RE_OP.match(body)
        if op:
            raw = int(op.group(1), 16)
            lba = int(op.group(2)) if op.group(2) is not None else None
            blocks = int(op.group(3)) if op.group(3) is not None else None
            size = op.group(4) if op.group(4) is not None else op.group(5)
            return {
                "kind": "cbw",
                "ts": ts,
                "op": raw,
                "lba": lba,
                "blocks": blocks,
                "bytes": int(size) if size is not None else 0,
                "tag": int(op.group(6), 16),
            }
        return {"kind": "cbw_other", "ts": ts, "text": body}

    page_csw = RE_INQUIRY_CSW.match(rest)
    if page_csw:
        return {
            "kind": "csw",
            "ts": ts,
            "page": int(page_csw.group(1), 16),
            "status": int(page_csw.group(2)),
            "residue": int(page_csw.group(3)),
        }
    csw = RE_CSW.match(rest)
    if csw:
        return {
            "kind": "csw",
            "ts": ts,
            "status": int(csw.group(1)),
            "residue": int(csw.group(2)),
        }

    timing = RE_TIMING.match(rest)
    if timing:
        first = timing.group(3)
        return {
            "kind": "timing",
            "ts": ts,
            "commands": int(timing.group(1)),
            "window_ms": int(timing.group(2)),
            "first_data_ms": float(first) if first is not None else None,
            "data_ms": float(timing.group(4)) if timing.group(4) else None,
            "between_ms": float(timing.group(5)) if timing.group(5) else None,
        }
    return None


class Summary:
    """Accumulated host-visible shape of one bridge trace."""

    def __init__(self, source: str) -> None:
        self.source = source
        self.lines = 0
        self.cbw = 0
        self.cbw_other = 0
        self.csw = 0
        self.statuses: Counter = Counter()
        self.cmds: Counter = Counter()
        self.cmd_bytes: Counter = Counter()
        self.reads = 0
        self.read_bytes = 0
        self.read_lbas: List[int] = []
        self.writes = 0
        self.write_bytes = 0
        self.write_lbas: List[int] = []
        self.inquiry_std = 0
        self.inquiry_pages: Counter = Counter()
        self.timings: List[Dict[str, Any]] = []
        self.first_ts: Optional[int] = None
        self.last_ts: Optional[int] = None
        self.format_unit = 0
        self.mode_select = 0
        self.other_initialise = 0
        self.partition_writes = 0
        self.lba0_writes = 0

    def add(self, ev: Dict[str, Any]) -> None:
        """Add one parsed event to the counters."""
        ts = ev["ts"]
        self.first_ts = ts if self.first_ts is None else min(self.first_ts, ts)
        self.last_ts = ts if self.last_ts is None else max(self.last_ts, ts)
        kind = ev["kind"]
        if kind == "cbw":
            self.cbw += 1
            op = ev["op"]
            self.cmds[op] += 1
            self.cmd_bytes[op] += ev.get("bytes", 0)
            if ev.get("inquiry"):
                if ev.get("evpd"):
                    self.inquiry_pages[ev["page"]] += 1
                else:
                    self.inquiry_std += 1
            lba = ev.get("lba")
            if op in READ_OPS:
                self.reads += 1
                self.read_bytes += ev.get("bytes", 0)
                if lba is not None:
                    self.read_lbas.append(lba)
            elif op in WRITE_OPS:
                self.writes += 1
                self.write_bytes += ev.get("bytes", 0)
                if lba is not None:
                    self.write_lbas.append(lba)
                    if lba == 0:
                        self.lba0_writes += 1
                    if lba in PARTITION_LBAS:
                        self.partition_writes += 1
            if op == 0x04:
                self.format_unit += 1
            elif op in (0x15, 0x55):
                self.mode_select += 1
            elif op in (0x41, 0x42, 0x48):
                self.other_initialise += 1
        elif kind == "csw":
            self.csw += 1
            self.statuses[ev["status"]] += 1
        elif kind == "timing":
            self.timings.append(ev)
        elif kind == "cbw_other":
            self.cbw_other += 1

    @property
    def host_initialised(self) -> bool:
        """True when the trace contains an explicit disk-initialisation act."""
        return bool(
            self.format_unit
            or self.mode_select
            or self.other_initialise
            or self.partition_writes
        )

    def check_rows(self) -> List[Dict[str, Any]]:
        """Return one row per setup check, with the matching op count."""
        rows = []
        for group, name, ops in CHECKS:
            count = sum(self.cmds[op] for op in ops)
            rows.append(
                {
                    "group": group,
                    "name": name,
                    "count": count,
                    "present": count > 0,
                }
            )
        rows.append(
            {
                "group": "initialise",
                "name": "partition-table write (LBA 0-3)",
                "count": self.partition_writes,
                "present": self.partition_writes > 0,
            }
        )
        return rows

    def timing_summary(self) -> Dict[str, Any]:
        """Collapse periodic timing lines into medians and totals."""
        if not self.timings:
            return {"lines": 0}
        first = [t["first_data_ms"] for t in self.timings if t["first_data_ms"] is not None]
        data = [t["data_ms"] for t in self.timings if t["data_ms"] is not None]
        between = [t["between_ms"] for t in self.timings if t["between_ms"] is not None]
        return {
            "lines": len(self.timings),
            "commands": sum(t["commands"] for t in self.timings),
            "window_ms": sum(t["window_ms"] for t in self.timings),
            "first_data_ms": statistics.median(first) if first else None,
            "data_ms": statistics.median(data) if data else None,
            "between_ms": statistics.median(between) if between else None,
        }

    def as_dict(self) -> Dict[str, Any]:
        """Return a JSON-safe summary."""
        return {
            "source": self.source,
            "lines": self.lines,
            "cbw": self.cbw,
            "cbw_other": self.cbw_other,
            "csw": self.csw,
            "statuses": {str(k): v for k, v in sorted(self.statuses.items())},
            "window": {
                "first_ts": self.first_ts,
                "last_ts": self.last_ts,
                "seconds": (self.last_ts - self.first_ts)
                if self.first_ts is not None and self.last_ts is not None
                else None,
            },
            "commands": [
                {
                    "op": "0x%02x" % op,
                    "name": op_name(op),
                    "count": count,
                    "bytes": self.cmd_bytes[op],
                }
                for op, count in sorted(self.cmds.items(), key=lambda kv: (-kv[1], kv[0]))
            ],
            "read": {
                "count": self.reads,
                "bytes": self.read_bytes,
                "min_lba": min(self.read_lbas) if self.read_lbas else None,
                "max_lba": max(self.read_lbas) if self.read_lbas else None,
            },
            "write": {
                "count": self.writes,
                "bytes": self.write_bytes,
                "min_lba": min(self.write_lbas) if self.write_lbas else None,
                "max_lba": max(self.write_lbas) if self.write_lbas else None,
            },
            "inquiry": {
                "standard": self.inquiry_std,
                "vpd_pages": {
                    "0x%02x" % page: count
                    for page, count in sorted(self.inquiry_pages.items())
                    if page is not None
                },
            },
            "timing": self.timing_summary(),
            "initialise": {
                "format_unit": self.format_unit,
                "mode_select": self.mode_select,
                "write_same_unmap_sanitize": self.other_initialise,
                "partition_writes": self.partition_writes,
                "lba0_writes": self.lba0_writes,
                "host_initialised": self.host_initialised,
            },
            "checks": self.check_rows(),
        }


def summarize(stream: TextIO, source: str) -> Summary:
    """Read a bridge log from any text stream and return its summary."""
    s = Summary(source)
    for line in stream:
        s.lines += 1
        ev = parse_line(line)
        if ev is not None:
            s.add(ev)
    return s


def open_source(path: str) -> TextIO:
    """Open a log path, with '-' meaning standard input."""
    if path == "-":
        return sys.stdin
    return open(path, "r", encoding="utf-8", errors="replace")


def fmt_bytes(n: int) -> str:
    """Format a byte count with a compact binary suffix."""
    value = float(n)
    for unit in ("B", "KiB", "MiB", "GiB", "TiB"):
        if value < 1024 or unit == "TiB":
            return "%.0f %s" % (value, unit) if unit == "B" else "%.1f %s" % (value, unit)
        value /= 1024.0
    return "%d B" % n


def print_summary(s: Summary) -> None:
    """Print a human-readable summary table."""
    print("trace:  %s" % s.source)
    print(
        "lines:  %d   CBW: %d   CSW: %d   other CBW: %d"
        % (s.lines, s.cbw, s.csw, s.cbw_other)
    )
    if s.first_ts is not None and s.last_ts is not None:
        print(
            "window: %d .. %d  (%d s)"
            % (s.first_ts, s.last_ts, s.last_ts - s.first_ts)
        )
    if s.statuses:
        statuses = ", ".join(
            "status %s x%d" % (k, v) for k, v in sorted(s.statuses.items())
        )
        print("CSW status: %s" % statuses)
    print("")
    print("commands")
    print("  op     name                                      count       bytes")
    for op, count in sorted(s.cmds.items(), key=lambda kv: (-kv[1], kv[0])):
        print(
            "  %-6s %-40s %7d %11s"
            % ("0x%02x" % op, op_name(op), count, fmt_bytes(s.cmd_bytes[op]))
        )
    print("")
    print(
        "reads:  %d commands, %s, LBA %s .. %s"
        % (
            s.reads,
            fmt_bytes(s.read_bytes),
            min(s.read_lbas) if s.read_lbas else "-",
            max(s.read_lbas) if s.read_lbas else "-",
        )
    )
    print(
        "writes: %d commands, %s, LBA %s .. %s"
        % (
            s.writes,
            fmt_bytes(s.write_bytes),
            min(s.write_lbas) if s.write_lbas else "-",
            max(s.write_lbas) if s.write_lbas else "-",
        )
    )
    if s.inquiry_pages or s.inquiry_std:
        pages = " ".join(
            "0x%02x(%d)" % (p, c)
            for p, c in sorted(s.inquiry_pages.items())
            if p is not None
        )
        print("INQUIRY: standard %d; VPD %s" % (s.inquiry_std, pages or "(none)"))
    t = s.timing_summary()
    if t.get("lines"):
        print(
            "timing: %d samples, %d commands, %d ms; median first-data %.1f ms, "
            "data %.1f ms, between %.1f ms"
            % (
                t["lines"],
                t["commands"],
                t["window_ms"],
                t["first_data_ms"] or 0.0,
                t["data_ms"] or 0.0,
                t["between_ms"] or 0.0,
            )
        )
    print("")
    print(
        "host initialisation: %s"
        % (
            "OBSERVED (FORMAT UNIT %d, MODE SELECT %d, WRITE SAME/UNMAP/SANITIZE %d, "
            "partition-table writes %d)"
            % (
                s.format_unit,
                s.mode_select,
                s.other_initialise,
                s.partition_writes,
            )
            if s.host_initialised
            else "not observed (no FORMAT UNIT, MODE SELECT, WRITE SAME/UNMAP/SANITIZE "
            "or write to LBA 0-3; reads of LBA 0-3 do not count)"
        )
    )


def print_check(s: Summary) -> None:
    """Print host-setup coverage rows grouped by purpose."""
    print("host setup coverage: %s" % s.source)
    last_group = None
    for row in s.check_rows():
        if row["group"] != last_group:
            print("\n%s:" % row["group"])
            last_group = row["group"]
        mark = "present" if row["present"] else "missing"
        print("  %-7s %-52s %d" % (mark, row["name"], row["count"]))
    print("")
    if s.host_initialised:
        print(
            "This trace contains host initialisation; the host wrote the partition "
            "map or issued an initialisation command."
        )
    else:
        print(
            "This trace does not contain host initialisation.  A Finder/Music setup "
            "of an already formatted iPod does not need it; an erase from Disk "
            "Utility or a Windows initialise prompt would add a write to LBA 0-3 "
            "and/or FORMAT UNIT/MODE SELECT."
        )
    print(
        "Discovery and mount coverage are evidence of the host's command path, not "
        "of the guest's answers; compare the CBW/CSW statuses and the identity "
        "pages with a real iPod capture before claiming equivalence."
    )


def print_compare(a: Summary, b: Summary) -> None:
    """Print the differences between two traces."""
    print("A: %s" % a.source)
    print("B: %s" % b.source)
    print("")
    print("command counts")
    print("  op     name                                      A       B     delta")
    for op in sorted(set(a.cmds) | set(b.cmds), key=lambda x: (-(a.cmds[x] + b.cmds[x]), x)):
        ac, bc = a.cmds[op], b.cmds[op]
        print(
            "  %-6s %-40s %7d %7d %+8d"
            % ("0x%02x" % op, op_name(op), ac, bc, bc - ac)
        )
    print("")
    a_pages, b_pages = set(a.inquiry_pages), set(b.inquiry_pages)
    print(
        "INQUIRY VPD: only A %s; only B %s; common %d pages"
        % (
            " ".join("0x%02x" % p for p in sorted(a_pages - b_pages)) or "-",
            " ".join("0x%02x" % p for p in sorted(b_pages - a_pages)) or "-",
            len(a_pages & b_pages),
        )
    )
    print(
        "read:  A %d cmds %s; B %d cmds %s"
        % (a.reads, fmt_bytes(a.read_bytes), b.reads, fmt_bytes(b.read_bytes))
    )
    print(
        "write: A %d cmds %s; B %d cmds %s"
        % (a.writes, fmt_bytes(a.write_bytes), b.writes, fmt_bytes(b.write_bytes))
    )
    print(
        "host initialised: A %s; B %s"
        % (a.host_initialised, b.host_initialised)
    )


def json_compare(a: Summary, b: Summary) -> Dict[str, Any]:
    """Return a JSON-safe comparison of two traces."""
    ops = sorted(set(a.cmds) | set(b.cmds))
    return {
        "a": a.as_dict(),
        "b": b.as_dict(),
        "commands": [
            {
                "op": "0x%02x" % op,
                "name": op_name(op),
                "a": a.cmds[op],
                "b": b.cmds[op],
                "delta": b.cmds[op] - a.cmds[op],
            }
            for op in ops
        ],
        "inquiry": {
            "only_a": ["0x%02x" % p for p in sorted(set(a.inquiry_pages) - set(b.inquiry_pages))],
            "only_b": ["0x%02x" % p for p in sorted(set(b.inquiry_pages) - set(a.inquiry_pages))],
        },
    }


SAMPLE = """\
1796431135 CBW INQUIRY evpd 1 page 0xe9 alloc 255 (255 bytes); tag 83190000
1796431135 INQUIRY page 0xe9: CSW status 0 residue 230
1796431135 CBW op 0x00 (0 bytes); tag 00000000
1796431135 CBW op 0x28 lba 0 blocks 1 (512 bytes); tag 0d000000
1796431136 CBW op 0x2a lba 262210 blocks 1 (512 bytes); tag 8d190000
1796431136 CSW status 0 residue 0
1796431137 scsi timing: 2 commands in 42 ms; avg ms: to first data 3.5, data 4.0, between commands 10.7
"""

SAMPLE_INIT = """\
1796431200 CBW op 0x04 (0 bytes); tag 04000000
1796431200 CSW status 0 residue 0
1796431201 CBW op 0x2a lba 0 blocks 1 (512 bytes); tag 2a000000
1796431201 CBW op 0x2a lba 1 blocks 1 (512 bytes); tag 2b000000
1796431202 CBW op 0x35 (0 bytes); tag 35000000
"""


def selftest() -> int:
    """Parse the embedded sample and assert the known counts."""
    s = summarize(io.StringIO(SAMPLE), "<selftest>")
    assert s.lines == 7, s.lines
    assert s.cbw == 4, s.cbw
    assert s.csw == 2, s.csw
    assert s.cmds[0x00] == 1 and s.cmds[0x28] == 1 and s.cmds[0x2A] == 1
    assert s.inquiry_pages[0xE9] == 1 and s.inquiry_std == 0
    assert s.reads == 1 and s.read_bytes == 512
    assert s.writes == 1 and s.write_bytes == 512
    assert s.partition_writes == 0 and not s.host_initialised
    assert s.timing_summary()["lines"] == 1
    assert s.timing_summary()["commands"] == 2
    assert s.timing_summary()["window_ms"] == 42
    rows = {row["name"]: row for row in s.check_rows()}
    assert rows["INQUIRY (0x12)"]["present"]
    assert rows["FORMAT UNIT (0x04)"]["present"] is False
    ev = parse_line(SAMPLE.splitlines()[2])
    assert ev is not None and ev["kind"] == "cbw" and ev["op"] == 0x00

    init = summarize(io.StringIO(SAMPLE_INIT), "<selftest-init>")
    assert init.format_unit == 1, init.format_unit
    assert init.partition_writes == 2, init.partition_writes
    assert init.writes == 2, init.writes
    assert init.host_initialised
    init_rows = {row["name"]: row for row in init.check_rows()}
    assert init_rows["FORMAT UNIT (0x04)"]["present"]
    assert init_rows["partition-table write (LBA 0-3)"]["count"] == 2
    assert init_rows["SYNCHRONIZE CACHE (0x35)"]["present"]
    print("usb-trace selftest: ok")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    """Command-line entry point."""
    parser = argparse.ArgumentParser(
        description="Summarise the vPod USB bridge's SCSI trace."
    )
    parser.add_argument(
        "paths",
        nargs="*",
        default=["-"],
        help="bridge log files (default: stdin; '-' is stdin)",
    )
    parser.add_argument(
        "--check", action="store_true", help="show host discovery/mount/initialise coverage"
    )
    parser.add_argument("--json", action="store_true", help="print the summary as JSON")
    parser.add_argument(
        "--jsonl", action="store_true", help="print one JSON object per parsed event"
    )
    parser.add_argument(
        "--compare",
        metavar="LOG",
        help="compare the first input with this log (for a real-iPod capture)",
    )
    parser.add_argument(
        "--selftest", action="store_true", help="run the built-in parser test"
    )
    args = parser.parse_args(argv)

    if args.selftest:
        return selftest()

    paths = args.paths or ["-"]
    if args.jsonl:
        for path in paths:
            with open_source(path) as stream:
                for line in stream:
                    ev = parse_line(line)
                    if ev is not None:
                        print(json.dumps(ev, sort_keys=True))
        return 0

    summaries = []
    for path in paths:
        with open_source(path) as stream:
            summaries.append(summarize(stream, "<stdin>" if path == "-" else path))

    if args.compare:
        if len(summaries) != 1:
            parser.error("--compare takes exactly one input log")
        with open_source(args.compare) as stream:
            other = summarize(stream, args.compare)
        if args.json:
            print(json.dumps(json_compare(summaries[0], other), indent=2, sort_keys=True))
        else:
            print_compare(summaries[0], other)
        return 0

    for i, s in enumerate(summaries):
        if i:
            print("")
        if args.json:
            print(json.dumps(s.as_dict(), indent=2, sort_keys=True))
        else:
            print_summary(s)
            if args.check:
                print("")
                print_check(s)
    return 0


if __name__ == "__main__":
    sys.exit(main())
