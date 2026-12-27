#!/usr/bin/env python3
"""test-stage-forks: every --rockbox-build gets its own complete folder.

Why: the drive carries one folder per Rockbox build (/.rockbox for the stock
build, /.rockbox-<id> for each other one) and the installer is the only thing
that fills them. A change that stages a fork into the stock folder, drops a
nested file, or shares one folder between two forks leaves a build that boots
and then cannot find its codecs, themes or plugins — and nothing on the host
would say so. This stages two synthetic builds on a temporary tree and checks
the result, so that failure shows up here instead of on the player.
"""

import importlib.util
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent.parent
MODEL = b"ipvd"          # the iPod Video model tag rockbox.ipod carries
HEADER = 8               # 4-byte checksum + 4-byte model tag


def load_installer():
    spec = importlib.util.spec_from_file_location("install_vpod", FIRMWARE / "install-vpod.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def ipod_file(payload: bytes, model: bytes = MODEL) -> bytes:
    """rockbox.ipod: the checksum (body plus the model's number), the tag, the body."""
    number = {b"ipvd": 5, b"ip6g": 71}[model]
    return struct.pack(">I", sum(payload) + number) + model + payload


def info_file(version: bytes, ipod: bytes) -> bytes:
    """rockbox-info.txt as a build writes it, as far as the checks read it."""
    return b"Target: test\nVersion: %s\nBinary: rockbox.ipod\nBinary size: %d\n" % (version, len(ipod))


def make_zip(path: Path, payload: bytes, model: bytes = MODEL, extra=None) -> dict[str, bytes]:
    """Write a Rockbox-style zip and return {relative path: bytes}. The
    payload doubles as the build's version text."""
    ipod = ipod_file(payload, model)
    files = {
        "rockbox.ipod": ipod,
        "rockbox-info.txt": info_file(payload, ipod),
        "codecs/a.codec": b"codec-a",
        "codecs/deep/b.codec": b"codec-b",
        # A plugin header ("RocK" magic) the shim copies its API fields from.
        "rocks/apps/tool.rock": struct.pack("<7I", 0x526F634B, 0x01020304, 0x40000000,
                                           0, 0, 0, 0x100) + b"\0" * 36,
        "wps/theme.cfg": payload + b".cfg",
        "fonts/f.fnt": b"font",
    }
    files.update(extra or {})
    with zipfile.ZipFile(path, "w") as z:
        for rel, data in files.items():
            z.writestr(".rockbox/" + rel, data)
        z.writestr(".rockbox/", b"")            # a bare directory entry is skipped
        z.writestr("readme.txt", b"not part of the build")
    return files


def shims(installer, files: dict[str, bytes]) -> set[str]:
    """The plugin shims from_rockbox adds when the build has a plugin to copy."""
    if "rocks/apps/tool.rock" not in files:
        return set()
    return {"rocks/apps/" + name for name in {*installer.rockbox_plugins.PLUGINS, *installer.ROCKBOX_GENERATED_FALLBACK}}


def read_tree(root: Path) -> set[str]:
    return {str(p.relative_to(root)) for p in root.rglob("*") if p.is_file()}


def fail(msg: str) -> None:
    print(f"FAIL: {msg}", file=sys.stderr)
    raise SystemExit(1)


def main() -> None:
    installer = load_installer()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        zip1, zip2 = tmp / "podbox.zip", tmp / "rockpod.zip"
        files1 = make_zip(zip1, b"PODBOX")
        files2 = make_zip(zip2, b"ROCKPOD", extra={
            "themes/Themify_2.cfg": b"wps: /.rockbox/wps/Themify_2.wps\n",
        })

        stage = tmp / "stage"
        installer.stage_rockbox_builds(stage, [f"podbox={zip1}=PodBox|A FORK", f"rockpod={zip2}"])
        disk = stage / "data/podium/disk"

        # Each build's template holds exactly its own files plus the shims.
        for ident, files in (("podbox", files1), ("rockpod", files2)):
            folder = stage / f"data/podium/rb/{ident}/.rockbox"
            if not folder.is_dir():
                fail(f"{ident}: no internal .rockbox template was staged")
            got = read_tree(folder)
            want = set(files) | shims(installer, files)
            # RockPod's zip has no config of its own: its bundled theme is
            # selected as the new folder's config.
            if ident == "rockpod":
                want.add("config.cfg")
            if got != want:
                fail(f"{ident}: staged {sorted(got)} want {sorted(want)}")
            if ident == "rockpod":
                if (folder / "config.cfg").read_bytes() != files["themes/Themify_2.cfg"]:
                    fail("rockpod: bundled theme was not selected as config")
            if (folder / "rockbox.ipod").read_bytes()[HEADER:] != files["rockbox.ipod"][HEADER:]:
                fail(f"{ident}: the folder's rockbox.ipod is not the build's")

        # The firmware beside the folder is the same file without the 8-byte
        # header, and the two builds are not each other's.
        for ident, files in (("podbox", files1), ("rockpod", files2)):
            binary = (stage / f"data/podium/rb/{ident}/rockbox.bin").read_bytes()
            if binary != files["rockbox.ipod"][HEADER:]:
                fail(f"{ident}: rockbox.bin is not the build without its header")
        if (stage / "data/podium/rb/podbox/rockbox.bin").read_bytes() == \
                (stage / "data/podium/rb/rockpod/rockbox.bin").read_bytes():
            fail("the two builds staged the same firmware")

        # The selector reads a label per build; a description is optional.
        if (stage / "data/podium/rb/podbox/label").read_text() != "PodBox\nA FORK\n":
            fail("podbox's label lost its name or description")
        if (stage / "data/podium/rb/rockpod/label").read_text() != "rockpod\nROCKBOX BUILD\n":
            fail("rockpod's default label is wrong")

            # The build's synthetic plugin ABI matches no native add-on, so
            # every visible add-on must be a generated hypercall plugin with
            # the synthetic build's own header.
            for name in ("bluetooth.rock", "wi-fi.rock", "audio_output.rock",
                         "youtube_music.rock", "report_bug.rock"):
                data = (folder / "rocks/apps" / name).read_bytes()
                words = struct.unpack("<7I", data[:28])
                if words[0] != 0x526F634B or words[1] != 0x01020304 or words[2] != 0x40000000:
                    fail(f"{ident}: {name} does not carry the build's plugin header")
                if not (words[3] == words[2] + 56 and words[4] == words[2] + 32 and
                        words[5] == words[2] + 28 and words[6] == 0x100):
                    fail(f"{ident}: {name} has a malformed hypercall plugin header")

        # Staging forks must not put per-build folders on the visible drive.
        if (disk / ".rockbox").exists() or list(disk.glob(".rockbox-*")) if disk.exists() else False:
            fail("staging forks wrote a Rockbox folder on the visible drive")

        # A zip for another iPod model is refused instead of half-staged.
        wrong = tmp / "wrong.zip"
        make_zip(wrong, b"X", model=b"ip6g")
        try:
            installer.from_rockbox(wrong, tmp / "wrong-stage")
        except SystemExit:
            pass
        else:
            fail("a build for another iPod model was accepted")
        if (tmp / "wrong-stage").exists() and any((tmp / "wrong-stage").rglob("*")):
            fail("a refused build left files behind")

        # Files of two builds in one zip are refused, whichever file is the
        # odd one: such a folder starts and then skips every song. A damaged
        # firmware and a zip that does not name its build are refused too.
        own, release = ipod_file(b"..BUILD-261222.."), ipod_file(b"..BUILD-260801..")
        good = info_file(b"BUILD-261222", own)
        for what, ipod, info in (
                ("the firmware of another build", release, good),
                ("a firmware of another size", ipod_file(b"..BUILD-261222....."), good),
                ("a damaged firmware", own[:-1] + b"!", good),
                ("no version", own, b"Target: test\n"),
                ("no rockbox-info.txt", own, None)):
            mixed = tmp / "mixed.zip"
            with zipfile.ZipFile(mixed, "w") as z:
                z.writestr(".rockbox/rockbox.ipod", ipod)
                z.writestr(".rockbox/codecs/a.codec", b"codec")
                if info is not None:
                    z.writestr(".rockbox/rockbox-info.txt", info)
            try:
                installer.from_rockbox(mixed, tmp / "mixed-stage")
            except SystemExit:
                pass
            else:
                fail(f"a zip with {what} was accepted")
            if (tmp / "mixed-stage").exists():
                fail(f"a zip with {what} left files behind")
        with zipfile.ZipFile(tmp / "whole.zip", "w") as z:
            z.writestr(".rockbox/rockbox.ipod", own)
            z.writestr(".rockbox/rockbox-info.txt", good)
        if installer.from_rockbox(tmp / "whole.zip", tmp / "whole-stage") != own[HEADER:]:
            fail("a whole build was not staged")

    print("test-stage-forks: ok")


if __name__ == "__main__":
    main()
