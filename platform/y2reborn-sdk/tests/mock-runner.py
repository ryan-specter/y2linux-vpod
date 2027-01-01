#!/usr/bin/env python3
"""Mock vPod Classic engine for the host simulator tests.

Speaks the same wire contract as firmware/runner: stdin key bytes, stdout PCM
when AUDIO_OUT=-, frames on FRAMES_FIFO (IPF1, 320x240 RGB565) and events
(IPE1). It reads the Play Launcher request file from the drive like the
extension would (one shot), reports GAME_LIFE 1 when a requested game starts,
and reports GAME_LIFE 0 when Menu/Back is pressed while in a game. Its frames
are distinct solid colours per state so screenshots show what the app renders.
"""
import fcntl
import os
import select
import struct
import sys
import time
from pathlib import Path

W, H = 320, 240
FRAME_MAGIC = 0x31465049
EVENT_MAGIC = 0x31455049
EVENT_GAME_LIFE = 7


def log(text):
    path = os.environ.get("MOCK_LOG")
    if path:
        with open(path, "a") as f:
            f.write(text + "\n")


def fifo_write(fd, data):
    view = memoryview(data)
    while view:
        try:
            n = os.write(fd, view)
            if n <= 0:
                return False
            view = view[n:]
        except BlockingIOError:
            _, w, _ = select.select([], [fd], [], 0.2)
            if not w:
                return False
        except (BrokenPipeError, OSError):
            return False
    return True


def frame(fd, state, tick):
    if state == "game":
        bg = (0x30, 0x70, 0x30)
        bar = (0xF2, 0xEF, 0xE9)
    elif state == "games":
        bg = (0x20, 0x30, 0x60)
        bar = (0xE8, 0xB8, 0x6A)
    else:
        bg = (0x18, 0x1C, 0x24)
        bar = (0x9A, 0xA1, 0xAC)
    def rgb565(r, g, b):
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    bgp = rgb565(*bg)
    barp = rgb565(*bar)
    row_bg = struct.pack("<H", bgp) * W
    rows = []
    for y in range(H):
        if state == "game":
            # a moving bright block: proves frames update over time
            x0 = 20 + (tick * 6) % (W - 100)
            line = [bgp] * W
            for x in range(x0, x0 + 60):
                line[x] = barp
            rows.append(struct.pack("<%dH" % W, *line))
        elif state == "games":
            if 40 <= y < 70 or 100 <= y < 130 or 160 <= y < 190:
                rows.append(struct.pack("<H", barp) * W)
            else:
                rows.append(row_bg)
        else:
            if y < 34:
                rows.append(struct.pack("<H", barp) * W)
            else:
                rows.append(row_bg)
    payload = b"".join(rows)
    header = struct.pack("<IHHII", FRAME_MAGIC, W, H, tick, 0)
    fifo_write(fd, header + payload)


def event(fd, kind, value):
    header = struct.pack("<IHHII", EVENT_MAGIC, kind, 0, value, 0)
    fifo_write(fd, header)


def main():
    body = sys.argv[1] if len(sys.argv) > 1 else ""
    log("args=" + " ".join(sys.argv[1:]))
    vdisk = os.environ.get("VDISK", "")
    log("VDISK=" + vdisk)
    for name in ("VPOD_MACHINE", "VPOD_EMU_MODE", "VPOD_CLASSIC_RAM_MB", "RUNNER_TMP", "FRAMES_FIFO",
                 "AUDIO_OUT", "HIBERNATE_ON_EOF"):
        log(f"{name}={os.environ.get(name, '')}")
    fifo_path = os.environ.get("FRAMES_FIFO") or os.path.join(os.environ.get("RUNNER_TMP", "/tmp"), "frames.fifo")
    try:
        os.unlink(fifo_path)
    except FileNotFoundError:
        pass
    os.mkfifo(fifo_path, 0o600)
    fd = os.open(fifo_path, os.O_RDWR | os.O_NONBLOCK)

    request = ""
    req_path = Path(vdisk) / "Reprise/Data/Extensions/play-launcher/request"
    if req_path.is_file():
        request = req_path.read_text().strip()
        req_path.unlink()
        log("request=" + request)

    state = "menu"
    pending_game = bool(request) and not request.startswith("@")
    if request == "@games":
        state = "games"
    if not request:
        state = "menu"
    started_at = time.time()
    tick = 0
    audio_fd = 1 if os.environ.get("AUDIO_OUT") == "-" else None
    stdin_fd = 0
    fl = fcntl.fcntl(stdin_fd, fcntl.F_GETFL)
    fcntl.fcntl(stdin_fd, fcntl.F_SETFL, fl | os.O_NONBLOCK)
    last_frame = 0.0
    last_audio = 0.0
    last_game_life = 0.0
    running = True
    while running:
        now = time.time()
        if pending_game and now - started_at > 0.4:
            pending_game = False
            state = "game"
            event(fd, EVENT_GAME_LIFE, 1)
            log("event=GAME_LIFE:1")
        if now - last_frame > 0.05:
            frame(fd, state, tick)
            tick += 1
            last_frame = now
        if audio_fd is not None and now - last_audio > 0.05:
            try:
                os.write(audio_fd, b"\x00\x00\x00\x00" * 1024)
            except (BlockingIOError, BrokenPipeError, OSError):
                pass
            last_audio = now
        r, _, _ = select.select([stdin_fd], [], [], 0.01)
        if r:
            try:
                data = os.read(stdin_fd, 64)
            except BlockingIOError:
                data = b""
            if data == b"":
                if os.environ.get("HIBERNATE_ON_EOF"):
                    log("eof=hibernate")
                    break
                continue
            for ch in data.decode("latin1"):
                log("key=" + repr(ch))
                if ch == "Z":
                    running = False
                    break
                if ch == "M" and state == "game" and now - last_game_life > 0.2:
                    state = "games"
                    last_game_life = now
                    event(fd, EVENT_GAME_LIFE, 0)
                    log("event=GAME_LIFE:0")
        if running is False:
            break
    try:
        os.close(fd)
    except OSError:
        pass
    log("exit=0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
