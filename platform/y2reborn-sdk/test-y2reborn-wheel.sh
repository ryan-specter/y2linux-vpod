#!/bin/sh
# test-y2reborn-wheel: host self-test for the Y2Reborn / Y2Linux SDK wheel and
# button input contract (no device or SDK runtime needed).
#
# Checks:
#   - the manifests declare the wheel, touch and keyboard inputs and the
#     physical_wheel / touch / keyboard capabilities;
#   - vpod-y2reborn-input maps every row of the docs/PLATFORMS.md input-bytes
#     table to the exact byte(s) that table names (including NUL release and
#     the \n select press);
#   - the ring positions from docs/CLASSIC-WHEEL.md (top 0, Next 28, Play 60,
#     Previous 92) become @00, @1c, @3c, @5c, with & down/lift edges;
#   - chords (menu+select, menu+play, left+right+play) send the press bytes of
#     every key and then every release byte;
#   - keyboard navigation (W/A/S/D, arrows, Enter, Space, Backspace, Escape)
#     maps to the same contract bytes;
#   - --stdin maps one event per line as it arrives, and an unknown event is
#     refused with exit 2 and no bytes.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
platforms=${VPOD_PLATFORMS_DOC:-$root/docs/PLATFORMS.md}
wheel_doc=${VPOD_CLASSIC_WHEEL_DOC:-$root/docs/CLASSIC-WHEEL.md}
mapper=$here/vpod-y2reborn-input

sh -n "$mapper"

python3 - "$here" "$mapper" "$platforms" "$wheel_doc" <<'PY'
import json, pathlib, re, subprocess, sys

here, mapper, platforms_doc, wheel_doc = (pathlib.Path(p) for p in sys.argv[1:5])

def run(args, data=None):
    return subprocess.run([str(mapper), *args], input=data,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)

def expect(args, want, what, data=None):
    r = run(args, data)
    if r.returncode != 0:
        raise AssertionError(f"{what}: exit {r.returncode}: {r.stderr.decode()}")
    if r.stdout != want:
        raise AssertionError(f"{what}: got {r.stdout!r}, expected {want!r}")

def expect_refused(args, what, data=None):
    r = run(args, data)
    if r.returncode != 2:
        raise AssertionError(f"{what}: exit {r.returncode}, expected 2")
    if r.stdout:
        raise AssertionError(f"{what}: wrote {r.stdout!r} on error")

# 1. Manifests declare the wheel, touch and keyboard inputs.
for name in ("vpod.application.json", "iridium.app.json", "reprise.app.json"):
    d = json.loads((here / name).read_text())
    inputs = d["inputs"]
    for w in ("up", "down", "select", "menu", "back", "left", "right", "play_pause"):
        assert w in inputs["wheel"], (name, "wheel", w)
    for t in ("wheel_gesture_anywhere", "tap_select", "back_swipe"):
        assert t in inputs["touch"], (name, "touch", t)
    for k in ("w", "a", "s", "d", "arrows", "enter", "space", "backspace", "escape"):
        assert k in inputs["keyboard"], (name, "keyboard", k)
    caps = d["capabilities"]["optional"]
    for c in ("physical_wheel", "touch", "keyboard"):
        assert c in caps, (name, "capability", c)
print("PASS: manifests declare wheel, touch and keyboard inputs")

# 2. Parse the Input bytes table from docs/PLATFORMS.md.
text = platforms_doc.read_text()
m = re.search(r"### Input bytes\n(.*?)(?:\n### |\Z)", text, re.S)
assert m, "docs/PLATFORMS.md has no Input bytes section"
rows = {}
for line in m.group(1).splitlines():
    cells = [c.strip() for c in line.strip().strip("|").split("|")]
    if len(cells) != 2 or cells[0] in ("Action", "---"):
        continue
    tokens = re.findall(r"`([^`]+)`", cells[1])
    rows[cells[0]] = tokens
assert "Wheel down / clockwise" in rows, rows

def tok(t):
    return {"\\n": b"\n", "0": b"\x00"}.get(t, t.encode())

# Each row: the mapper events that must produce those bytes, in order.
row_events = {
    "Wheel down / clockwise": [(["wheel_down"], "wheel down")],
    "Wheel up / counter-clockwise": [(["wheel_up"], "wheel up")],
    "Select": [(["select_press"], "select press"), (["select_release"], "select release")],
    "Menu / Back": [(["menu_press"], "menu press"), (["menu_release"], "menu release")],
    "Previous / Left": [(["left_press"], "left press"), (["left_release"], "left release")],
    "Next / Right": [(["right_press"], "right press"), (["right_release"], "right release")],
    "Play / Pause": [(["play_press"], "play press"), (["play_release"], "play release")],
    "Touch surface down / up": [(["touch_wake"], "touch surface down"), (["touch_up"], "touch surface up")],
    "Volume up / down": [(["vol_up_press"], "vol up press"), (["vol_up_release"], "vol up release"),
                         (["vol_down_press"], "vol down press"), (["vol_down_release"], "vol down release")],
    "Hold on / off / toggle": [(["hold_on"], "hold on"), (["hold_off"], "hold off"), (["hold_toggle"], "hold toggle")],
}
for label, pairs in row_events.items():
    tokens = rows[label]
    assert len(tokens) == len(pairs), (label, tokens)
    for (args, what), t in zip(pairs, tokens):
        expect(args, tok(t), f"{what} ({label} = {t})")
print("PASS: docs/PLATFORMS.md input-bytes table rows map exactly")

# 3. Ring positions from docs/CLASSIC-WHEEL.md: top 0, Next 28, Play 60, Prev 92.
wtext = wheel_doc.read_text()
zm = re.search(r"top at (\d+), the Next \(right\) side at (\d+), the Play\s*\(bottom\) at (\d+) and the Previous \(left\) at (\d+)", wtext)
assert zm, "docs/CLASSIC-WHEEL.md zone sentence not found"
top, nxt, play, prev = (int(x) for x in zm.groups())
assert (top, nxt, play, prev) == (0, 28, 60, 92), (top, nxt, play, prev)
for pos, label in ((top, "top"), (nxt, "Next"), (play, "Play"), (prev, "Previous")):
    expect(["touch", str(pos)], f"@{pos:02x}".encode(), f"touch {label} {pos} -> @{pos:02x}")
    expect(["touch_down", str(pos)], f"&@{pos:02x}".encode(), f"touch_down {label} {pos}")
expect(["touch", "119"], b"@77", "touch 119 wraps as the last position")
expect(["touch", "008"], b"@08", "touch strips leading zeros")
expect(["touch_pos", "30"], b"@1e", "touch_pos alias")
expect(["wheel_gesture", "60"], b"@3c", "wheel_gesture alias")
expect(["lift"], b"&", "lift alias")
expect_refused(["touch", "120"], "touch 120 refused")
expect_refused(["touch", "abc"], "touch abc refused")
expect_refused(["touch"], "touch without a position refused")
print("PASS: ring positions and touch frames match docs/CLASSIC-WHEEL.md")

# 4. Aliases and single-event forms.
expect(["wheel_cw"], b"e", "wheel_cw alias")
expect(["wheel_ccw"], b"q", "wheel_ccw alias")
expect(["up"], b"q", "up alias")
expect(["down"], b"e", "down alias")
expect(["select"], b"\n", "select alias press")
expect(["ok"], b"\n", "ok alias press")
expect(["menu"], b"M", "menu alias press")
expect(["back_press"], b"M", "back_press alias")
expect(["back_release"], b"m", "back_release alias")
expect(["prev"], b"B", "prev alias press")
expect(["next"], b"F", "next alias press")
expect(["play"], b"P", "play alias press")
expect(["tap"], b"\n\x00", "tap = select press+release")
expect(["click"], b"\n\x00", "click = select press+release")
expect(["swipe_back"], b"Mm", "swipe_back = menu press+release")
print("PASS: aliases, tap and back swipe")

# 5. Chords: every press byte, then every release byte.
expect(["chord", "menu+play"], b"MPmp", "chord menu+play")
expect(["chord", "menu+select"], b"M\nm\x00", "chord menu+select")
expect(["chord", "left+right+play"], b"BFPbfp", "chord left+right+play")
expect(["chord menu+play", "play_release"], b"MPmp" + b"p", "argv sequence of event lines")
expect_refused(["chord", "menu+bogus"], "unknown chord key refused")
expect_refused(["chord"], "empty chord refused")
print("PASS: chords send press bytes then release bytes")

# 6. Keyboard navigation: W/A/S/D, arrows, Enter, Space, Backspace, Escape.
kb = [
    (["key", "w", "press"], b"q"), (["key", "up", "press"], b"q"),
    (["key", "s", "press"], b"e"), (["key", "down", "press"], b"e"),
    (["key", "a", "press"], b"B"), (["key", "a", "release"], b"b"),
    (["key", "left", "press"], b"B"), (["key", "left", "release"], b"b"),
    (["key", "d", "press"], b"F"), (["key", "d", "release"], b"f"),
    (["key", "right", "press"], b"F"), (["key", "right", "release"], b"f"),
    (["key", "enter", "press"], b"\n"), (["key", "enter", "release"], b"\x00"),
    (["key", "space", "press"], b"P"), (["key", "space", "release"], b"p"),
    (["key", "backspace", "press"], b"M"), (["key", "backspace", "release"], b"m"),
    (["key", "escape", "press"], b"M"), (["key", "escape", "release"], b"m"),
    (["key", "h", "press"], b"H"),
    (["key", "a"], b"Bb"), (["key", "enter"], b"\n\x00"),
]
for args, want in kb:
    expect(args, want, "keyboard " + " ".join(args[1:]))
expect_refused(["key", "f13", "press"], "unknown key refused")
print("PASS: keyboard navigation maps to the contract bytes")

# 7. --stdin streams one event per line; comments and blanks are skipped.
stream = b"wheel_down\nwheel_up\nselect_press\nselect_release\n# comment\n\ntouch 28\ntouch_up\n"
expect(["--stdin"], b"eq\n\x00@1c&", "stdin stream", data=stream)
# Each line is mapped as it arrives: the valid line before a bad one is
# written, the bad line writes nothing and the mapper exits 2.
r = run(["--stdin"], data=b"wheel_down\nbogus\n")
if r.returncode != 2 or r.stdout != b"e":
    raise AssertionError(f"stdin bad line: exit {r.returncode}, stdout {r.stdout!r}")
print("PASS: --stdin streams events and refuses unknown ones")

print("test-y2reborn-wheel: ok")
PY
