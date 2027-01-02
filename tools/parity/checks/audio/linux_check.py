#!/usr/bin/env python3
"""audio-smoke linux: what can be verified from this Mac.

The Linux desktop host (platform/linux/vpod-host.c) compiles and runs its
self-test on macOS, which is a real host build check; its self-test covers the
shell rasterizer, theme, input and capabilities, not audio, and there is no
Linux ALSA/Pulse sink or guest playback on this machine. So the result is
`skip` with the self-test evidence attached, never a pass: the audio path
needs a Linux runtime.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from emit import write_result  # noqa: E402

CHECK = "audio-smoke"
HOST = "linux"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--root", required=True)
    ap.add_argument("--port", default="")
    ap.add_argument("--out", required=True)
    args = ap.parse_args(argv)
    root = Path(args.root).resolve()
    out = Path(args.out).resolve()
    evdir = out / "evidence" / f"{CHECK}-{HOST}"
    evdir.mkdir(parents=True, exist_ok=True)
    log: list[str] = []

    def emit(msg: str) -> None:
        print(msg, flush=True)
        log.append(msg)

    tree = os.environ.get("VPOD_LINUX_TREE")
    cands = [Path(tree)] if tree else []
    cands += [root / ".cache/wt-linux", root / "../vpod-port"]
    host_c = None
    for base in cands:
        p = base / "platform/linux/vpod-host.c"
        if p.is_file():
            host_c = p
            break

    def done(status: str, detail: str) -> int:
        report = evdir / "report.txt"
        report.write_text("\n".join(log) + f"\n\nresult: {status}: {detail}\n", encoding="utf-8")
        write_result(out, CHECK, HOST, status, detail, str(report))
        print(f"audio-smoke linux: {status}: {detail}", flush=True)
        return 0 if status in ("pass", "skip") else 1

    if host_c is None:
        return done("skip", "no Linux host tree (platform/linux/vpod-host.c) on this Mac; Linux audio needs a Linux runtime")
    cc = shutil.which("cc") or shutil.which("clang")
    if not cc:
        return done("skip", "no C compiler on this Mac; Linux host self-test not run")

    scratch = Path(tempfile.mkdtemp(prefix="audio-smoke-linux-", dir="/tmp"))
    try:
        exe = scratch / "vpod-host"
        cmd = [cc, "-O2", "-std=gnu99", "-Wall", "-Wextra", str(host_c), "-lm", "-lpthread", "-o", str(exe)]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
        emit(f"$ {' '.join(cmd)}\nrc={r.returncode}\n{r.stdout}{r.stderr}")
        if r.returncode != 0 or not exe.is_file():
            return done("fail", f"Linux host vpod-host.c failed to build on macOS: {(r.stderr or r.stdout).strip().splitlines()[-1][:160] if (r.stderr or r.stdout).strip() else 'cc rc=' + str(r.returncode)}")
        results = []
        for theme in ("light", "dark"):
            env = dict(os.environ)
            env["VPOD_ROOT"] = str(host_c.parents[2])
            env["VPOD_THEME"] = theme
            rr = subprocess.run([str(exe), "--self-test"], env=env, capture_output=True, text=True, timeout=120)
            emit(f"$ VPOD_THEME={theme} vpod-host --self-test\nrc={rr.returncode}\n{rr.stdout}{rr.stderr}")
            results.append((theme, rr.returncode, (rr.stdout.strip().splitlines() or [""])[-1]))
        ok = all(rc == 0 for _, rc, _ in results)
        if not ok:
            return done("fail", "Linux host self-test failed on macOS: " + "; ".join(f"{t} rc={rc}" for t, rc, _ in results))
        last = results[-1][2]
        return done("skip", "Linux host vpod-host.c builds and --self-test passes on macOS (light+dark; " + last[:120] + "), "
                            "but its self-test does not exercise audio and no Linux ALSA/Pulse sink or guest playback exists on this Mac; "
                            "audio-smoke needs a Linux runtime")
    finally:
        if not os.environ.get("VPOD_AUDIO_KEEP"):
            shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
