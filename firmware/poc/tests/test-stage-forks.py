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


def make_zip(path: Path, payload: bytes, model: bytes = MODEL, extra=None) -> dict[str, bytes]:
    """Write a Rockbox-style zip and return {relative path: bytes}."""
    files = {
        "rockbox.ipod": b"\1\2\3\4" + model + payload,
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
    return {"rocks/apps/" + name for name in installer.rockbox_plugins.PLUGINS}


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

        # Each build's folder holds exactly its own files plus the shims.
        for ident, files in (("podbox", files1), ("rockpod", files2)):
            folder = disk / f".rockbox-{ident}"
            if not folder.is_dir():
                fail(f"{ident}: no .rockbox-{ident} folder was staged")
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
            for name in ("iridium.rock", "wireless.rock", "bluetooth.rock",
                         "wi-fi.rock", "wifi-setup.rock", "audio_output.rock",
                         "youtube_music.rock"):
                data = (folder / "rocks/apps" / name).read_bytes()
                words = struct.unpack("<7I", data[:28])
                if words[0] != 0x526F634B or words[1] != 0x01020304 or words[2] != 0x40000000:
                    fail(f"{ident}: {name} does not carry the build's plugin header")
                if not (words[3] == words[2] + 56 and words[4] == words[2] + 32 and
                        words[5] == words[2] + 28 and words[6] == 0x100):
                    fail(f"{ident}: {name} has a malformed hypercall plugin header")

        # Staging forks must not create or overwrite the stock folder: the
        # stock build's files come from its own zip.
        if (disk / ".rockbox").exists():
            fail("staging forks wrote a stock .rockbox folder")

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

    print("test-stage-forks: ok")


if __name__ == "__main__":
    main()
