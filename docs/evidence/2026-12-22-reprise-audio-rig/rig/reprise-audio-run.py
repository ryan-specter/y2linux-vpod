#!/usr/bin/env python3
"""RepriseOS playback run on the USB rig (Colima VM, dummy_hcd), cable out.

Run on the VM as user ryan (docker group; no sudo). The runner runs inside an
ubuntu:24.04 container on the VM kernel with the workspace and usbrig mounted
and /dev/raw-gadget passed in. The cable-out run does not touch the host /run.

Boots with a library disk image, accepts English on the first-run language
screen, opens Music, walks the wheel to Songs by watching the blue highlight
row in the guest's captured frames (no wheel code change), opens Songs, plays
the first track and keeps every presented frame and AUDIO_OUT PCM.

usage: NAME=ra-afix RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.audiofix \
       LIBIMG=/home/ryan.guest/usbrig/ra-libgpod.img sh (python3) this file
env: SECS=175 BOOT=75 LANG=1 PLAY=50 GUID=000A2700137F2820
"""
import glob
import os
import shutil
import subprocess
import sys
import time

SRC = "/Users/ryan/Documents/GitHub/vpod-linux"
RIG = "/home/ryan.guest/usbrig"


def newest_frame(frames_dir):
    fs = sorted(glob.glob(os.path.join(frames_dir, "*.ppm")))
    return fs[-1] if fs else None


def blue_row_top(path):
    """Top y of the blue selection bar in the left menu pane, or None."""
    data = open(path, "rb").read()
    if data[:2] != b"P6":
        return None
    # header: P6\nW H\n255\n
    parts = data.split(b"\n", 3)
    if len(parts) < 4 or parts[0] != b"P6":
        return None
    w, h = map(int, parts[1].split())
    px = parts[3]
    ys = []
    for y in range(h):
        base = y * w * 3
        n = 0
        for x in range(0, min(w, 150)):
            i = base + x * 3
            if px[i + 2] > 180 and px[i] < 80 and px[i + 1] < 160:
                n += 1
        if n > 30:
            ys.append(y)
    if not ys:
        return None
    # first contiguous group
    top = ys[0]
    for y in ys[1:]:
        if y == top + 1 or ys.index(y) < 0:
            break
    # ys is strictly increasing: group start is ys[0]; return it
    for y in ys:
        if y > ys[0] + 1:
            break
    return ys[0]


ROW_TOPS = [23, 48, 73, 98, 123, 148, 172, 197, 222]


def row_from_top(top):
    if top is None:
        return None
    return 1 + min(range(len(ROW_TOPS)), key=lambda i: abs(ROW_TOPS[i] - top))


def main():
    name = os.environ.get("NAME", "ra")
    runner = os.environ.get("RUNNER_BIN", RIG + "/runner-host.audiofix")
    libimg = os.environ.get("LIBIMG", RIG + "/ra-libgpod.img")
    secs = int(os.environ.get("SECS", "175"))
    boot = float(os.environ.get("BOOT", "75"))
    lang = os.environ.get("LANG", "1") == "1"
    play = float(os.environ.get("PLAY", "50"))
    guid = os.environ.get("GUID", "000A2700137F2820")

    frames_dir = f"{RIG}/{name}-frames"
    frames_json = f"{RIG}/{name}-frames.json"
    run_log = f"{RIG}/{name}-run.log"
    pcm = f"{RIG}/{name}.pcm"
    keylog = f"{RIG}/{name}-keys.log"
    ratmp = f"{RIG}/ratmp"
    for p in (frames_dir, ratmp):
        shutil.rmtree(p, ignore_errors=True)
        os.makedirs(p)
    for p in (frames_json, run_log, pcm, keylog):
        try:
            os.unlink(p)
        except FileNotFoundError:
            pass
    # Own runner name and disk copy, so a sibling agent's pkill pattern
    # (^/home/ryan.guest/usbrig/runner-host) or disk.img copy cannot disturb
    # this run. The binary bytes (and md5) are the same as RUNNER_BIN.
    runner_copy = f"{RIG}/fb-runner-{name}"
    shutil.copy2(runner, runner_copy)
    os.chmod(runner_copy, 0o755)
    disk_copy = f"{RIG}/fb-disk-{name}.img"
    shutil.copyfile(libimg, disk_copy)
    def log(msg):
        line = f"{time.strftime('%H:%M:%S', time.gmtime())}Z {msg}"
        print(line, flush=True)
        with open(keylog, "a") as f:
            f.write(line + "\n")

    def press(ch):
        runner_p.stdin.write(ch.encode())
        runner_p.stdin.flush()
        time.sleep(0.05)
        runner_p.stdin.write(ch.lower().encode())
        runner_p.stdin.flush()

    cname = f"ra-{os.getpid()}"
    docker = [
        "docker", "run", "--rm", "-i", "--name", cname,
        "--device", "/dev/raw-gadget",
        "-e", f"RUNNER_TMP={ratmp}/",
        "-e", "VPOD_MACHINE=classic", "-e", "VPOD_CLASSIC_RAM_MB=96",
        "-e", "PODIUM_USB_CABLE=0",
        "-e", "PODIUM_UDC_DRIVER=dummy_udc",
        "-e", "PODIUM_UDC_DEVICE=dummy_udc.0",
        "-e", f"PODIUM_GUID={guid}",
        "-e", f"IMAGE_PATCHES={SRC}/firmware/.cache/usbrig-exp/patch10.patch",
        "-e", f"AUDIO_OUT={pcm}",
        "-e", f"RUN_SECS={secs}",
        "-v", f"{RIG}:{RIG}", "-v", f"{SRC}:{SRC}", "-w", RIG,
        "ubuntu:24.04", "bash", "-c",
        "mkdir -p /run/podium; touch /run/podium-usb-bridge; "
        "end=$(( $(date +%s) + RUN_SECS )); "
        "while :; do left=$(( end - $(date +%s) )); [ $left -gt 0 ] || break; "
        "timeout $left \"$1\" \"$2\" \"$3\"; rc=$?; echo \"runner exit $rc\"; "
        "[ $rc = 75 ] || break; done",
        "rig", runner_copy, f"{SRC}/firmware/guest/classic-2.0.5/reprise.bin",
        disk_copy,
    ]
    for k in ("ITDB_TRACE", "VPOD_ATA_TRACE", "DISP_TRACE", "VPOD_PC_HIT"):
        if os.environ.get(k):
            docker[7:7] = ["-e", f"{k}={os.environ[k]}"]
    lfd = open(run_log, "w")
    runner_p = subprocess.Popen(docker, stdin=subprocess.PIPE, stdout=lfd,
                                stderr=subprocess.STDOUT)

    # wait for the frames FIFO from the runner
    fifo = os.path.join(ratmp, "frames.fifo")
    for _ in range(250):
        if os.path.exists(fifo):
            break
        time.sleep(0.2)
    fc_log = open(f"{RIG}/{name}-capture.txt", "w")
    fc_p = subprocess.Popen(
        ["python3", f"{SRC}/tools/frame-capture", "read", fifo,
         "--frames", "6000", "--timeout", str(secs - 5),
         "--out", frames_dir, "--json", frames_json],
        stdout=fc_log, stderr=subprocess.STDOUT)

    log(f"boot wait {boot}s runner={runner} (copy {runner_copy}) img={libimg} guid={guid}")
    time.sleep(boot)
    if lang:
        log("language: press C (English)")
        press("C")
        time.sleep(8)
    log("main menu: press C (Music)")
    press("C")
    time.sleep(4)

    # closed-loop wheel walk to Songs (row 7)
    target = 7
    reached = False
    for step in range(20):
        f = newest_frame(frames_dir)
        top = blue_row_top(f) if f else None
        row = row_from_top(top)
        log(f"step {step}: frame {os.path.basename(f) if f else None} blue_top {top} row {row}")
        if row == target:
            reached = True
            break
        if row is None:
            time.sleep(1.5)
            continue
        press("e" if row < target else "q")
        time.sleep(2.0)
    if not reached:
        log("did not reach Songs row; aborting keys")
    log("Songs selected: press C")
    press("C")
    time.sleep(4)
    f = newest_frame(frames_dir)
    log(f"Songs screen frame {os.path.basename(f) if f else None} blue_top {blue_row_top(f) if f else None}")
    log("play: press C")
    press("C")
    time.sleep(play)

    subprocess.run(["docker", "kill", cname],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        runner_p.wait(timeout=15)
    except subprocess.TimeoutExpired:
        runner_p.kill()
    try:
        fc_p.terminate()
        fc_p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        fc_p.kill()
    lfd.close()
    fc_log.close()
    try:
        runner_p.stdin.close()
    except Exception:
        pass
    md5 = subprocess.check_output(["md5sum", runner_copy], text=True).split()[0]
    text = open(run_log, errors="replace").read()
    faults = sum(1 for l in text.splitlines() if "FATAL" in l or "data abort" in l)
    playing = text.count("audio: guest now playing")
    pcm_size = os.path.getsize(pcm) if os.path.exists(pcm) else 0
    nframes = len(glob.glob(os.path.join(frames_dir, "*.ppm")))
    print(f"runner {md5}; pcm {pcm_size} bytes; frames {nframes}; "
          f"faults {faults}; now_playing_lines {playing}; reached_songs {reached}")


if __name__ == "__main__":
    main()
