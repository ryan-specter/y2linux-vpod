"""Row registry, result normalisation, aggregation and Markdown rendering.

The parity matrix has a fixed set of rows and a fixed set of host columns.
Cells are only ever filled from check results produced by a real run; a row a
check did not report stays ``not-run``.
"""

from __future__ import annotations

import datetime as _dt

MATRIX_SCHEMA = "org.vpod.parity-matrix/v1"

HOSTS = [
    "macos",
    "linux",
    "windows",
    "android",
    "ios",
    "iridium-y2",
    "y2reborn-sdk",
    "y1",
    "web",
]

ROWS = [
    ("boot", "Boot"),
    ("wheel", "Click wheel"),
    ("buttons", "Buttons"),
    ("audio", "Audio playback"),
    ("video", "Video playback"),
    ("video-seek", "Video seeking"),
    ("homebrew", "RepriseOS homebrew gameplay"),
    ("games", "Click-wheel games"),
    ("fps", "High FPS"),
    ("save-restore", "Save/restore"),
]

ROW_IDS = [row_id for row_id, _label in ROWS]
ROW_LABELS = dict(ROWS)

VALID_STATUSES = ("pass", "fail", "skip")


def now_iso() -> str:
    """RFC 3339 UTC timestamp without sub-second noise."""
    return (
        _dt.datetime.now(_dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )


def rows_for_check_name(name: str) -> list[str]:
    """Map a check module name to matrix rows when the result has no rows.

    Check modules can always be explicit with ``row`` or ``rows`` in their
    JSON; this mapping covers the conventional names agreed in the sprint
    plan (audio-smoke, fps-gate, wheel-buttons, games-smoke, video-*).
    """
    n = name.lower()
    if n.endswith(".sh"):
        n = n[:-3]
    rows: list[str] = []

    def add(row_id: str) -> None:
        if row_id not in rows:
            rows.append(row_id)

    if "wheel" in n:
        add("wheel")
    if "button" in n:
        add("buttons")
    if "audio" in n:
        add("audio")
    if "fps" in n or "framerate" in n or "frame-rate" in n:
        add("fps")
    if "game" in n or "homebrew" in n:
        add("homebrew")
        add("games")
    if "video" in n:
        add("video")
        if "seek" in n or "scrub" in n:
            add("video-seek")
    if "boot" in n:
        add("boot")
    if "save" in n or "snapshot" in n or "restore" in n:
        add("save-restore")
    return rows


def evidence_str(value) -> str:
    """Normalise an evidence field (string or list of strings) to a string."""
    if value is None:
        return ""
    if isinstance(value, (list, tuple)):
        return ", ".join(str(v).strip() for v in value if str(v).strip())
    return str(value).strip()


def resolve_rows(
    data: dict,
    check: str,
    host: str,
    status: str,
    detail: str,
    evidence: str,
    log_rel: str,
    warnings: list[str],
) -> dict:
    """Return {row_id: {status, detail, evidence, check}} for one check result.

    ``rows`` in the JSON is authoritative; ``row`` assigns a single row; with
    neither, the check name is mapped by :func:`rows_for_check_name`.
    """
    default_ev = evidence or log_rel
    rows: dict[str, dict] = {}

    if isinstance(data, dict) and data.get("rows") is not None:
        raw = data["rows"]
        if not isinstance(raw, dict):
            raise ValueError("'rows' must be an object mapping row id to {status,detail,evidence}")
        for rid, entry in raw.items():
            if rid not in ROW_IDS:
                warnings.append(f"rows: unknown row id {rid!r} ignored")
                continue
            if not isinstance(entry, dict):
                raise ValueError(f"rows[{rid!r}] must be an object")
            st = entry.get("status")
            if st not in VALID_STATUSES:
                raise ValueError(f"rows[{rid!r}].status must be pass|fail|skip (got {st!r})")
            ent_detail = entry.get("detail")
            ent_ev = evidence_str(entry.get("evidence")) or default_ev
            rows[rid] = {
                "status": st,
                "detail": "" if ent_detail is None else str(ent_detail),
                "evidence": ent_ev,
                "check": check,
            }
        return rows

    if isinstance(data, dict) and data.get("row") is not None:
        rid = str(data["row"])
        if rid not in ROW_IDS:
            warnings.append(f"row: unknown row id {rid!r} ignored")
            return rows
        rows[rid] = {
            "status": status,
            "detail": detail,
            "evidence": default_ev,
            "check": check,
        }
        return rows

    for rid in rows_for_check_name(check):
        rows[rid] = {
            "status": status,
            "detail": detail,
            "evidence": default_ev,
            "check": check,
        }
    return rows


def aggregate_cell(results: list[dict]) -> dict:
    """Combine every contributing row result for one cell.

    Precedence: fail > pass > skip. With no contributing result the cell is
    ``not-run`` with no evidence.
    """
    if not results:
        return {
            "status": "not-run",
            "evidence": "",
            "detail": "no check reported this row for this host in this run",
            "checks": [],
        }
    statuses = [r["status"] for r in results]
    if "fail" in statuses:
        status = "fail"
    elif "pass" in statuses:
        status = "pass"
    else:
        status = "skip"

    evidences: list[str] = []
    details: list[str] = []
    checks: list[str] = []
    for r in results:
        ev = r.get("evidence", "")
        if ev and ev not in evidences:
            evidences.append(ev)
        det = r.get("detail", "")
        if det:
            details.append(f"{r.get('check', '?')}: {det}")
        chk = r.get("check", "")
        if chk and chk not in checks:
            checks.append(chk)
    return {
        "status": status,
        "evidence": ", ".join(evidences),
        "detail": "; ".join(details),
        "checks": checks,
    }


def build_matrix(
    check_results: list[dict],
    selected_hosts: list[str],
    options: dict,
    generated_at: str | None = None,
) -> dict:
    """Build the serialisable matrix document from normalised check results."""
    selected = set(selected_hosts)
    matrix: dict[str, dict[str, dict]] = {rid: {} for rid in ROW_IDS}
    for rid in ROW_IDS:
        for host in HOSTS:
            if host not in selected:
                matrix[rid][host] = {
                    "status": "not-run",
                    "evidence": "",
                    "detail": "host not selected in this run (--hosts)",
                    "checks": [],
                }
                continue
            contributing = []
            for result in check_results:
                if result.get("host") != host:
                    continue
                row = result.get("rows", {}).get(rid)
                if row:
                    contributing.append(row)
            matrix[rid][host] = aggregate_cell(contributing)

    checks = []
    for result in check_results:
        entry = {
            "check": result["check"],
            "host": result["host"],
            "kind": result.get("kind", "module"),
            "status": result["status"],
            "detail": result.get("detail", ""),
            "evidence": result.get("evidence", ""),
            "at": result.get("at", ""),
            "exit": result.get("exit"),
            "duration_s": result.get("duration_s", 0.0),
            "log": result.get("log", ""),
            "rows": result.get("rows", {}),
        }
        if result.get("warnings"):
            entry["warnings"] = result["warnings"]
        checks.append(entry)

    return {
        "schema": MATRIX_SCHEMA,
        "generated_at": generated_at or now_iso(),
        "hosts": list(HOSTS),
        "rows": [{"id": rid, "label": ROW_LABELS[rid]} for rid in ROW_IDS],
        "options": options,
        "matrix": matrix,
        "checks": checks,
    }


def _md_escape(text: str) -> str:
    return str(text).replace("\r", " ").replace("\n", " ").replace("|", "\\|").strip()


def _md_code(text: str) -> str:
    return str(text).replace("`", "'").replace("\n", " ").strip()


def _cell_md(cell: dict) -> str:
    status = cell["status"]
    if status == "not-run":
        return "not-run"
    parts = [f"**{status}**"]
    ev = cell.get("evidence", "")
    if ev:
        for piece in [p.strip() for p in ev.split(", ") if p.strip()]:
            parts.append(f"`{_md_code(piece)}`")
    if status in ("skip", "fail") and cell.get("detail"):
        parts.append(_md_escape(cell["detail"])[:180])
    return "<br>".join(parts)


def render_markdown(matrix: dict, doc_rel: str = "docs/PARITY-MATRIX.md") -> str:
    """Render the generated docs/PARITY-MATRIX.md from a matrix document."""
    opts = matrix.get("options", {})
    hosts = matrix.get("hosts", list(HOSTS))
    lines: list[str] = []
    lines.append("# vPod cross-platform parity matrix")
    lines.append("")
    lines.append(
        f"Generated {matrix.get('generated_at', '')} by `tools/parity/run` from the "
        "check results in this document. Do not edit by hand: rerun the harness."
    )
    lines.append("")
    lines.append(f"- Command: `{_md_code(opts.get('command', 'tools/parity/run'))}`")
    lines.append(f"- Hosts selected: {', '.join(opts.get('hosts', [])) or 'none'}")
    if opts.get("checks"):
        lines.append(f"- Checks selected: {', '.join(opts['checks'])}")
    flags = []
    if opts.get("quick"):
        flags.append("quick")
    if opts.get("no_build"):
        flags.append("no-build")
    lines.append(f"- Mode: {', '.join(flags) if flags else 'full'}")
    lines.append(f"- Matrix JSON: `tools/parity/.out/matrix.json` (output dir `{_md_code(opts.get('out', 'tools/parity/.out'))}`)")
    lines.append("")
    lines.append("## Legend")
    lines.append("")
    lines.append("- **pass** — a check ran for that host and passed; the evidence path is the log or result it wrote.")
    lines.append("- **fail** — a check ran and failed, timed out, or broke the check-module JSON contract.")
    lines.append("- **skip** — a check ran (or the host is unreachable) and skipped; the reason is shown in the cell.")
    lines.append("- **not-run** — no check module reported this row for that host in this run.")
    lines.append("")
    lines.append(
        "Cells combine every contributing check with precedence **fail > pass > skip**. "
        "Evidence paths are relative to the repository root unless absolute. "
        "Nothing in this table is inferred: a row with no check stays `not-run`."
    )
    lines.append("")
    lines.append("## Matrix")
    lines.append("")
    lines.append("| Feature | " + " | ".join(hosts) + " |")
    lines.append("| --- | " + " | ".join(["---"] * len(hosts)) + " |")
    for row in matrix.get("rows", []):
        rid = row["id"]
        cells = [_cell_md(matrix["matrix"][rid][h]) for h in hosts]
        lines.append(f"| {_md_escape(row['label'])} | " + " | ".join(cells) + " |")
    lines.append("")

    lines.append("## Coverage")
    lines.append("")
    lines.append("| Host | pass | fail | skip | not-run |")
    lines.append("| --- | --- | --- | --- | --- |")
    for host in hosts:
        counts = {s: 0 for s in ("pass", "fail", "skip", "not-run")}
        for rid in ROW_IDS:
            counts[matrix["matrix"][rid][host]["status"]] += 1
        lines.append(
            f"| {host} | {counts['pass']} | {counts['fail']} | {counts['skip']} | {counts['not-run']} |"
        )
    lines.append("")

    lines.append("## Checks")
    lines.append("")
    lines.append("| Check | Host | Status | Time | Evidence | Detail |")
    lines.append("| --- | --- | --- | --- | --- | --- |")
    checks = matrix.get("checks", [])
    if not checks:
        lines.append("| _(no checks ran)_ | | | | | |")
    for c in checks:
        dur = c.get("duration_s", 0.0)
        try:
            dur_s = f"{float(dur):.1f}s"
        except (TypeError, ValueError):
            dur_s = str(dur)
        ev = c.get("evidence", "")
        ev_md = f"`{_md_code(ev)}`" if ev else ""
        detail = _md_escape(c.get("detail", ""))[:300]
        lines.append(
            f"| {_md_escape(c.get('check', ''))} | {c.get('host', '')} | **{c.get('status', '')}** | "
            f"{dur_s} | {ev_md} | {detail} |"
        )
    lines.append("")
    lines.append("## Reproduce")
    lines.append("")
    lines.append("```sh")
    lines.append(opts.get("command", "tools/parity/run"))
    lines.append("```")
    lines.append("")
    lines.append(f"Contract and host notes: `tools/parity/README.md`.")
    lines.append("")
    return "\n".join(lines)
