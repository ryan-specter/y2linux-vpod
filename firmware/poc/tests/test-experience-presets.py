#!/usr/bin/env python3
"""Every experience preset carries the same complete firmware base.

Builds all nine presets (iridium, ipod, rockbox, desktop, vpod-reprise,
vpod-rockbox, vpod-podbox, vpod-rockpod and vpod-classic) against a small
synthetic release with the shared inputs (all three Classic Rockbox builds,
RepriseOS, Apple's 2.0.5 OS and a desktop root). Checks the experience
contract read back from Y2ROOT.img and the payload written to Y2DATA.img and
Y2ROOT.img: every package must carry RepriseOS, osos 2.0.5, Rockbox 6G,
PodBox, RockPod, the stock /.rockbox placeholder, the extension set, the
Classic firmware partition and the desktop, while only the contract (boot
target, allowed systems, UI feature switches) differs between presets.
"""
from __future__ import annotations

import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
FIRMWARE = ROOT / "firmware"
sys.path.insert(0, str(FIRMWARE))
spec = importlib.util.spec_from_file_location("make_flash_package", FIRMWARE / "make-flash-package.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

# make-flash-package puts Homebrew's e2fsprogs sbin on PATH on macOS.
for tool in ("debugfs", "e2fsck", "mke2fs"):
    if shutil.which(tool) is None:
        print(f"skip: {tool} is not installed")
        raise SystemExit(0)


def sh(argv: list[str], **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run(argv, check=True, capture_output=True, text=True, **kwargs)


def debugfs_cat(image: Path, path: str) -> str:
    return sh(["debugfs", "-R", f'cat "{path}"', str(image)]).stdout


def debugfs_exists(image: Path, path: str) -> bool:
    out = sh(["debugfs", "-R", f'stat "{path}"', str(image)]).stdout
    return "Inode:" in out


def make_boot_image(path: Path) -> None:
    """A tiny Android/MTK boot image with the slow user_debug token in an FDT."""
    page = 2048
    fdt = bytearray(0x80)
    fdt[0:4] = b"\xd0\x0d\xfe\xed"
    struct.pack_into(">I", fdt, 4, len(fdt))
    token = b"console=ttyS0 user_debug=31 root=/dev/mmcblk0p2"
    fdt[0x10:0x10 + len(token)] = token
    kernel = b"\x88\x16\x88\x58" + b"\x00" * 0xfc + bytes(fdt)
    ramdisk = b"R" * 512
    header = bytearray(page)
    header[0:8] = b"ANDROID!"
    struct.pack_into("<8I", header, 8, len(kernel), 0x10008000, len(ramdisk),
                     0x11000000, 0, 0x10F00000, 0x10000100, page)
    digest = hashlib.sha1()
    for part in (kernel, ramdisk, b""):
        digest.update(part)
        digest.update(struct.pack("<I", len(part)))
    header[0x240:0x240 + 20] = digest.digest()
    align = lambda n: (n + page - 1) // page * page
    path.write_bytes(bytes(header) + kernel.ljust(align(len(kernel)), b"\0")
                     + ramdisk.ljust(align(len(ramdisk)), b"\0"))


def make_stub_release(root: Path) -> tuple[Path, Path, Path]:
    """A tiny release with valid ext4 roots and synthetic boot images."""
    release = root / "Y2Linux-1.0.0-test-first-install"
    release.mkdir()
    make_boot_image(release / "BOOTIMG.img")
    make_boot_image(release / "RECOVERY.img")
    rootdir = root / "rootdir"
    (rootdir / "etc" / "y2linux").mkdir(parents=True)
    (rootdir / "etc" / "y2linux" / "versions.json").write_text(
        json.dumps({"release_version": "1.0.0-test", "update_sequence": 200}) + "\n")
    (rootdir / "etc" / "y2linux" / "update-trust.json").write_text(json.dumps({"keys": []}) + "\n")
    (rootdir / "etc" / "y2linux" / "update-compat.json").write_text(
        json.dumps({"schema": 1, "sequence": 200}) + "\n")
    y2root = release / "Y2ROOT.img"
    # Room for the seed with a locally fetched yt-dlp folder (67 MB) in it.
    sh(["mke2fs", "-q", "-t", "ext4", "-F", "-L", "Y2ROOT", "-d", str(rootdir), str(y2root), "192M"])
    y2data = release / "Y2DATA.img"
    sh(["mke2fs", "-q", "-t", "ext4", "-F", "-L", "Y2DATA", str(y2data), "64M"])
    rows = []
    for i, (part, name, addr) in enumerate((
            ("BOOTIMG", "BOOTIMG.img", "0x10000000"),
            ("RECOVERY", "RECOVERY.img", "0x20000000"),
            ("ANDROID", "Y2ROOT.img", "0x30000000"),
            ("USRDATA", "Y2DATA.img", "0x40000000"))):
        rows.append(f"- partition_index: SYS{i}\n"
                    f"  partition_name: {part}\n"
                    f"  file_name: {name}\n"
                    f"  is_download: true\n"
                    f"  linear_start_addr: {addr}\n"
                    f"  partition_size: 0x8000000\n")
    rows.append("- partition_index: SYS4\n"
                "  partition_name: LOGO\n"
                "  file_name: NONE\n"
                "  is_download: false\n"
                "  linear_start_addr: 0x4400000\n"
                "  physical_start_addr: 0x4400000\n"
                "  partition_size: 0x300000\n")
    scatter = "\n".join(rows)
    (release / "MT6582_Android_scatter.txt").write_text(scatter)
    (release / "MT6582_preserve_data_scatter.txt").write_text(scatter)
    install = importlib.util.spec_from_file_location("iv", FIRMWARE / "install-vpod.py")
    iv = importlib.util.module_from_spec(install)
    install.loader.exec_module(iv)
    kmod = next((p for p, _, _ in iv.BUILT if p.suffix == ".ko" and p.is_file()), None)
    if kmod is None:
        print("skip: built kernel modules are not present")
        raise SystemExit(0)
    match = re.search(rb"vermagic=([^\x00 ]+)", kmod.read_bytes())
    if not match:
        raise SystemExit(f"{kmod}: no vermagic")
    kernel_version = match.group(1).decode()
    payloads = []
    for part, name in (("BOOTIMG", "BOOTIMG.img"), ("ANDROID", "Y2ROOT.img"), ("USRDATA", "Y2DATA.img")):
        data = (release / name).read_bytes()
        record = {"file": name, "size_bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
        payloads.append({"target_partition": part, "raw": record, "spft": dict(record)})
    recovery = (release / "RECOVERY.img").read_bytes()
    (release / "manifest.json").write_text(json.dumps({
        "release_version": "1.0.0-test",
        "kernel_version": kernel_version,
        "payloads": payloads,
        "recovery_image": {"file": "RECOVERY.img", "target_partition": "RECOVERY",
                           "size_bytes": len(recovery),
                           "sha256": hashlib.sha256(recovery).hexdigest()},
    }, indent=2) + "\n")
    (release / "recovery.md").write_text("upstream recovery\n")
    return release, y2root, y2data


def make_rockbox_zip(path: Path, payload: bytes = b"stub-rockbox") -> None:
    """A Classic build of one piece: checksum and info file fit the firmware,
    whose text is its version."""
    ipod = (sum(payload) + 71).to_bytes(4, "big") + b"ip6g" + payload
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(".rockbox/rockbox.ipod", ipod)
        z.writestr(".rockbox/rockbox-info.txt",
                   f"Version: {payload.decode()}\nBinary size: {len(ipod)}\n")
        z.writestr(".rockbox/readme.txt", b"stub")
        # A plugin from the stock build gives the add-on stager a reference
        # header, so a matching credits.rock is staged (as on a real Rockbox).
        ref = ROOT / "repriseOS-extensions" / "packages" / "rockbox" / "credits.rock"
        if ref.is_file():
            z.writestr(".rockbox/rocks/apps/reference.rock", ref.read_bytes())


def main() -> None:
    # The stub release skips the real boot-image repack/verification (which
    # needs the platform's real images); everything else is the real builder.
    import iridium_channel
    original_patch_boot = iridium_channel.patch_boot
    original_verify = module.boot_image_check.verify
    original_load = module.load_installer
    iridium_channel.patch_boot = lambda *a, **k: None
    module.boot_image_check.verify = lambda *a, **k: None

    try:
        with tempfile.TemporaryDirectory() as name:
            tmp = Path(name)
            release, y2root_stub, y2data_stub = make_stub_release(tmp)
            rockbox = tmp / "rockbox-ipod6g-4.0.zip"
            make_rockbox_zip(rockbox)
            podbox = tmp / "podbox-rockbox-ipod6g.zip"
            make_rockbox_zip(podbox, b"stub-podbox")
            rockpod = tmp / "rockpod-rockbox-ipod6g.zip"
            make_rockbox_zip(rockpod, b"stub-rockpod")
            ipod_fw = tmp / "Firmware-38.9.0.5"
            ipod_fw.write_bytes(b"\0" * 0x100 + b"]ih[" + b"\0" * (1024 - 0x104))
            radio = tmp / "radio"
            radio.mkdir()
            (radio / "dummy").write_bytes(b"x")

            # The reviewed radio set is replaced with a tiny verified file so
            # the test needs no owner-supplied radio binaries.
            def load_installer():
                inst = original_load()
                def stage_radio(stage, source):
                    folder = stage / "data/podium/radiofw"
                    folder.mkdir(parents=True, exist_ok=True)
                    data = b"stub-radio"
                    (folder / "stub-radio.bin").write_bytes(data)
                    (folder / "SHA256SUMS").write_text(
                        f"{hashlib.sha256(data).hexdigest()}  stub-radio.bin\n")
                inst.stage_radio_firmware = stage_radio
                return inst
            module.load_installer = load_installer

            # A tiny desktop root: one file that belongs in the system image
            # (usr/share) and one in the data image (etc).
            desktop_root = tmp / "desktop-root.tar"
            with tarfile.open(desktop_root, "w") as t:
                for name, data, mode in (
                        ("./desktop/usr/share/iridium-probe.txt", b"probe", 0o644),
                        ("./desktop/etc/iridium-probe.conf", b"probe=1\n", 0o644)):
                    info = tarfile.TarInfo(name)
                    info.size, info.mode, info.uid, info.gid = len(data), mode, 0, 0
                    t.addfile(info, io.BytesIO(data))

            # The shared base every package must carry, whatever its preset.
            base_has = [
                "/podium/guest/classic/reprise.bin",
                "/podium/guest/classic/osos-2.0.5.body",
                "/podium/guest/classic/release/classic-manifest.json",
                "/podium/guest/classic/repriseos-release.pem",
                "/podium/guest/classic/extensions",
                "/podium/guest/classic/REPRISE-VERSION",
                "/podium/guest/classic/image-patches",
                "/podium/rb/ipod6g/rockbox.bin",
                "/podium/rb/ipod6g/label",
                "/podium/rb/ipod6g/url",
                "/podium/rb/ipod6g/classic",
                "/podium/rb/ipod6g/.rockbox/rockbox.ipod",
                "/podium/rb/podbox/rockbox.bin",
                "/podium/rb/podbox/label",
                "/podium/rb/podbox/url",
                "/podium/rb/podbox/classic",
                "/podium/rb/podbox/.rockbox/rockbox.ipod",
                "/podium/rb/rockpod/rockbox.bin",
                "/podium/rb/rockpod/label",
                "/podium/rb/rockpod/url",
                "/podium/rb/rockpod/classic",
                "/podium/rb/rockpod/.rockbox/rockbox.ipod",
                "/podium/disk/.rockbox",
                "/podium/disk/.rockbox/rockbox.ipod",
            ]

            cases = {
                "iridium": {
                    "name": "Iridium-1.0.0-test-r14-first-flash",
                    "contract": {
                        "systems": "reprise,rockbox,classic,desktop",
                        "desktop": "yes", "reborn": "no", "remote": "yes",
                        "packages": "yes", "youtube": "yes", "wireless": "yes",
                    },
                },
                "ipod": {
                    "name": "Iridium-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "reprise", "systems": "reprise",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "rockbox": {
                    "name": "Iridium-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "rockbox", "systems": "rockbox",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "desktop": {
                    "name": "Iridium-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "desktop", "systems": "desktop",
                        "desktop": "yes", "reborn": "no", "remote": "yes",
                        "packages": "yes", "youtube": "yes", "wireless": "yes",
                    },
                },
                "vpod-reprise": {
                    "name": "RepriseOS-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "reprise", "systems": "reprise",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "vpod-rockbox": {
                    "name": "Rockbox-6G-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "rockbox:ipod6g", "systems": "rockbox:ipod6g",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "vpod-podbox": {
                    "name": "PodBox-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "rockbox:podbox", "systems": "rockbox:podbox",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "vpod-rockpod": {
                    "name": "RockPod-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "rockbox:rockpod", "systems": "rockbox:rockpod",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
                "vpod-classic": {
                    "name": "iPod-Classic-1.0.0-test-r14-first-flash",
                    "contract": {
                        "single": "classic", "systems": "classic",
                        "desktop": "no", "reborn": "no", "remote": "yes",
                        "packages": "no", "youtube": "yes", "wireless": "yes",
                    },
                },
            }
            classic_only = ("iridium",) + tuple(module.FIRMWARE_PRESET_SLUGS)
            old_argv = sys.argv
            for experience, case in cases.items():
                out_root = tmp / ("out-" + experience)
                out_root.mkdir()
                argv = [str(FIRMWARE / "make-flash-package.py"), "--release", str(release),
                        "--experience", experience, "--radio-firmware", str(radio),
                        "--classic-rockbox", str(rockbox),
                        "--classic-podbox", str(podbox),
                        "--classic-rockpod", str(rockpod), "--no-owner-key",
                        "--iridium-revision", "14", "--out", str(out_root), "--no-zip",
                        "--classic-fw", str(ipod_fw),
                        "--desktop-root", str(desktop_root)]
                if experience in classic_only:
                    # The Classic-only presets ignore Video inputs even when
                    # they are passed; the others get none.
                    argv += ["--ipsw", str(tmp / "missing-video.ipsw"),
                             "--rockbox", str(tmp / "missing-video-rockbox.zip")]
                try:
                    sys.argv = argv
                    rc = module.main()
                finally:
                    sys.argv = old_argv
                if rc != 0:
                    raise SystemExit(f"{experience}: builder returned {rc}")
                pkg = out_root / case["name"]
                if not pkg.is_dir():
                    raise SystemExit(f"{experience}: package {case['name']} not found")
                y2root = pkg / "Y2ROOT.img"
                y2data = pkg / "Y2DATA.img"
                contract = debugfs_cat(y2root, "/usr/share/podium/seed/podium/experience")
                lines = dict(line.split("=", 1) for line in contract.splitlines()
                             if "=" in line and not line.startswith("#"))
                for key, value in case["contract"].items():
                    if lines.get(key) != value:
                        raise SystemExit(
                            f"{experience}: contract {key}={lines.get(key)!r}, expected {value!r}")
                if experience == "iridium" and "single" in lines:
                    raise SystemExit("iridium: unexpected single line")
                # Every preset carries the same complete firmware base.
                for path in base_has:
                    if not debugfs_exists(y2data, path):
                        raise SystemExit(f"{experience}: missing {path} in Y2DATA.img")
                # The desktop root is staged in every preset, even when the
                # contract hides the desktop from this experience's menu.
                if not debugfs_exists(y2root,
                                      "/opt/iridium/desktop-ro/usr/share/iridium-probe.txt"):
                    raise SystemExit(f"{experience}: desktop ro file missing from Y2ROOT.img")
                if not debugfs_exists(y2data, "/iridium/desktop/etc/iridium-probe.conf"):
                    raise SystemExit(f"{experience}: desktop data file missing from Y2DATA.img")
                # Every staged Classic Rockbox build carries its own label, its
                # published update URL and the Classic-machine marker.
                for fid, (rb_name, rb_detail, rb_url) in module.CLASSIC_ROCKBOX_FORKS.items():
                    if not debugfs_exists(y2data, f"/podium/rb/{fid}/rockbox.bin"):
                        raise SystemExit(f"{experience}: {fid} build is missing")
                    if debugfs_cat(y2data, f"/podium/rb/{fid}/label") != f"{rb_name}\n{rb_detail}\n":
                        raise SystemExit(f"{experience}: {fid} label is wrong")
                    if debugfs_cat(y2data, f"/podium/rb/{fid}/url").strip() != rb_url:
                        raise SystemExit(f"{experience}: {fid} update URL is wrong")
                    if not debugfs_exists(y2data, f"/podium/rb/{fid}/classic"):
                        raise SystemExit(f"{experience}: {fid} Classic marker is missing")
                    if not debugfs_exists(y2data, f"/podium/rb/{fid}/.rockbox/rockbox.ipod"):
                        raise SystemExit(f"{experience}: {fid} .rockbox template is missing")
                    if debugfs_exists(y2data, f"/podium/disk/.rockbox-{fid}"):
                        raise SystemExit(f"{experience}: {fid} created a visible .rockbox-* folder")
                if not debugfs_exists(y2data, "/podium/disk/.rockbox/rockbox.ipod"):
                    raise SystemExit(f"{experience}: visible /.rockbox is missing its build")
                for path in ("/podium/guest/osos.bin", "/podium/guest/firmware.bin",
                             "/podium/rb/rockbox.bin"):
                    if debugfs_exists(y2data, path):
                        raise SystemExit(f"{experience}: Video firmware {path} was staged")
                # The Classic firmware partition is staged in every preset.
                if not debugfs_exists(y2root, "/usr/share/podium/fw-38.9.0.5"):
                    raise SystemExit(f"{experience}: iPod firmware partition is missing")
                # The credits cache and donated-to list ship in the root image.
                for path in ("/usr/share/podium/licenses/donors.csv",
                             "/usr/share/podium/licenses/donated-projects.txt"):
                    if not debugfs_exists(y2root, path):
                        raise SystemExit(f"{experience}: missing {path} in Y2ROOT.img")
                # The staged stock Rockbox build gets the Credits plugin.
                credits_rock = "/podium/rb/ipod6g/.rockbox/rocks/apps/credits.rock"
                if not debugfs_exists(y2data, credits_rock):
                    raise SystemExit(f"{experience}: missing {credits_rock} in Y2DATA.img")
                # The seed in Y2ROOT.img carries the contract, not firmware images.
                for path in ("/usr/share/podium/seed/podium/guest/classic/reprise.bin",
                             "/usr/share/podium/seed/podium/guest/classic/osos-2.0.5.body",
                             "/usr/share/podium/seed/podium/guest/osos.bin",
                             "/usr/share/podium/seed/podium/rb/ipod6g/rockbox.bin"):
                    if debugfs_exists(y2root, path):
                        raise SystemExit(f"{experience}: firmware {path} leaked into Y2ROOT.img")
                # SSH is off (ssh_no), no owner key, and no guest Wi-Fi switch.
                seed = "/usr/share/podium/seed/podium"
                if not debugfs_exists(y2root, f"{seed}/flags/manual/ssh_no"):
                    raise SystemExit(f"{experience}: ssh_no flag is missing")
                if debugfs_exists(y2root, f"{seed}/flags/manual/wifi_ssh_guest"):
                    raise SystemExit(f"{experience}: auth-on Wi-Fi guest switch was staged")
                if debugfs_exists(y2root, "/usr/share/podium/owner_key.pub"):
                    raise SystemExit(f"{experience}: owner key was staged")
                # The packages carry no Updater metadata or icons.
                for name in ("fw_package.ini", "updater.png", "updater.jpg"):
                    if (pkg / name).exists():
                        raise SystemExit(f"{experience}: unexpected {name} in package")
                print(f"PASS {experience}: {pkg.name}")
                shutil.rmtree(out_root)

            # An explicit --systems asking for desktop exposes it even on a
            # preset that hides it by default; the desktop payload is already
            # in the base, so no reflash is needed.
            out_root = tmp / "out-explicit-desktop"
            out_root.mkdir()
            sys.argv = [str(FIRMWARE / "make-flash-package.py"), "--release", str(release),
                        "--experience", "vpod-reprise", "--radio-firmware", str(radio),
                        "--classic-rockbox", str(rockbox), "--classic-podbox", str(podbox),
                        "--classic-rockpod", str(rockpod), "--no-owner-key",
                        "--iridium-revision", "14", "--out", str(out_root), "--no-zip",
                        "--classic-fw", str(ipod_fw), "--desktop-root", str(desktop_root),
                        "--systems", "reprise,desktop"]
            try:
                rc = module.main()
            finally:
                sys.argv = old_argv
            if rc != 0:
                raise SystemExit(f"explicit-desktop: builder returned {rc}")
            pkg = out_root / "RepriseOS-1.0.0-test-r14-first-flash"
            lines = dict(line.split("=", 1) for line in
                         debugfs_cat(pkg / "Y2ROOT.img",
                                     "/usr/share/podium/seed/podium/experience").splitlines()
                         if "=" in line and not line.startswith("#"))
            if lines.get("desktop") != "yes" or lines.get("systems") != "reprise,desktop":
                raise SystemExit(f"explicit-desktop: contract is {lines!r}")
            shutil.rmtree(out_root)
            print("PASS explicit --systems desktop override")

            # Without that partition an iPod package is refused before it is
            # built, whether the file is missing or is something else.
            other = tmp / "not-a-partition"
            other.write_bytes(b"\0" * 1024)
            for bad in (tmp / "missing", other):
                sys.argv = [str(FIRMWARE / "make-flash-package.py"), "--release", str(release),
                            "--experience", "vpod-reprise", "--radio-firmware", str(radio),
                            "--no-owner-key", "--out", str(tmp / "refused"), "--no-zip",
                            "--classic-fw", str(bad),
                            "--classic-rockbox", str(rockbox),
                            "--classic-podbox", str(podbox),
                            "--classic-rockpod", str(rockpod)]
                try:
                    module.main()
                except SystemExit as e:
                    if e.code != 2 or (tmp / "refused").exists():
                        raise
                else:
                    raise SystemExit(f"a package was built with {bad.name}")
                finally:
                    sys.argv = old_argv
            print("PASS refused without the iPod firmware partition")

            # A package missing any part of the shared base is refused too.
            for flag, value in (("--classic-reprise", tmp / "missing-reprise.bin"),
                                ("--classic-osos", tmp / "missing-osos.bin"),
                                ("--classic-rockbox", tmp / "missing-rockbox.zip"),
                                ("--classic-podbox", tmp / "missing-podbox.zip"),
                                ("--classic-rockpod", tmp / "missing-rockpod.zip")):
                refuse_out = tmp / ("refused-base" + flag)
                sys.argv = [str(FIRMWARE / "make-flash-package.py"), "--release", str(release),
                            "--experience", "vpod-rockbox", "--radio-firmware", str(radio),
                            "--no-owner-key", "--out", str(refuse_out), "--no-zip",
                            "--classic-fw", str(ipod_fw),
                            "--classic-rockbox", str(rockbox),
                            "--classic-podbox", str(podbox),
                            "--classic-rockpod", str(rockpod), flag, str(value)]
                try:
                    module.main()
                except SystemExit as e:
                    if e.code != 2 or refuse_out.exists():
                        raise
                else:
                    raise SystemExit(f"a package was built without {flag} {value.name}")
                finally:
                    sys.argv = old_argv
            print("PASS refused with an incomplete shared firmware base")
    finally:
        iridium_channel.patch_boot = original_patch_boot
        module.boot_image_check.verify = original_verify
        module.load_installer = original_load

    print("test-experience-presets: ok")


if __name__ == "__main__":
    main()
