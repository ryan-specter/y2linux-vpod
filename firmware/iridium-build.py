#!/usr/bin/env python3
"""Build an Iridium package for one experience, on a desktop computer.

This is the supported front end to `make-flash-package.py`. It picks what the
player is for, then calls that script with the flags its presets need:

    iridium    the full selector: RepriseOS, Rockbox 6G, PodBox, RockPod and
               iPod Classic 2.0.5, plus the Linux desktop when staged, every
               tool (Video OS/Rockbox inputs are ignored)
    ipod       boots straight into the iPod software; the Iridium menu stays
               available for radio, networking and USB, and offers only
               "Restart iPod". Sealed by default: no SSH or VNC, ever
               (pass --remote for a development build)
    rockbox    the same, booting straight into Rockbox (or a named build),
               also sealed by default
    desktop    the same, booting straight into the Linux desktop

A firmware porter builds the `ipod` experience from a decrypted, unpacked
image pair, or from an IPSW; a Rockbox fork builds `rockbox` from its zip. Both
get a flashable package with the Wi-Fi, Bluetooth and FM firmware already in
it, so the player needs no `system.img` copy after flashing. Every experience
carries the same shared Classic firmware base (RepriseOS, Apple's 2.0.5 OS,
Rockbox 6G, PodBox, RockPod, the extension set and, with `--desktop-root`, the
desktop), so the build needs the cached Classic inputs too:
`tools/fetch-first-install-inputs` and `tools/fetch-classic-firmware` set them
up (or pass `--classic-* FILE` straight to `make-flash-package.py`).

Examples (paths are examples; nothing here is downloaded):

    # Retail iPod software, boots straight in, custom 4:3 splash
    python3 firmware/iridium-build.py --experience ipod \\
        --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \\
        --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \\
        --splash artwork/splash.png --out firmware/out/my-ipod-package

    # A Rockbox fork for porting work
    python3 firmware/iridium-build.py --experience rockbox \\
        --release ... --rockbox my-rockbox-ipodvideo.zip \\
        --rockbox-build "fork=my-rockbox-ipodvideo.zip=MyRockbox|A fork" \\
        --label MyRockbox --out firmware/out/my-rockbox-package

    # A firmware porter's own decrypted OS and firmware images
    python3 firmware/iridium-build.py --experience ipod \\
        --release ... --unpacked osos.bin firmware.bin --identity 2.0.5 \\
        --out firmware/out/revision-205

    # The full Iridium build (Classic firmwares only; --classic-* flags go
    # straight to make-flash-package.py)
    python3 firmware/make-flash-package.py --experience iridium \\
        --release ... --classic-reprise ... --classic-osos ... \\
        --classic-rockbox ... --desktop-root ... --out firmware/out/iridium

The GUI (`firmware/iridium-build-gui.py`) asks for the same fields and runs
this program, so a build started from either place is identical.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAKE_FLASH = HERE / "make-flash-package.py"
EXPERIENCES = ("iridium", "ipod", "rockbox", "desktop")


def build_parser() -> argparse.ArgumentParser:
    """The command line: what to build, from which inputs, where it goes."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--experience", choices=EXPERIENCES, default="iridium",
                    help="what the player boots into (default: iridium)")
    ap.add_argument("--release", required=True, type=Path,
                    help="unpacked Y2Linux first-install folder")
    ap.add_argument("--out", type=Path,
                    help="folder for the package folder and zip (required to build; "
                         "not needed with --dry-run)")
    ipod = ap.add_argument_group("iPod software")
    ipod.add_argument("--ipsw", type=Path, help="an iPod Video .ipsw")
    ipod.add_argument("--unpacked", nargs=2, type=Path, metavar=("OSOS", "FIRMWARE"),
                      help="a decrypted, unpacked iPod OS and firmware image pair")
    ipod.add_argument("--identity", metavar="NAME",
                      help="identity for an unpacked pair (default: detected)")
    rockbox = ap.add_argument_group("Rockbox")
    rockbox.add_argument("--rockbox", type=Path,
                         help="the Rockbox zip installed as the stock build")
    rockbox.add_argument("--rockbox-build", action="append", default=[],
                         metavar="ID=ZIP[=LABEL|DESCRIPTION]",
                         help="another Rockbox build for the selector (repeatable)")
    look = ap.add_argument_group("what the player shows and starts")
    look.add_argument("--single", metavar="MODE",
                      help="boot straight into MODE (ipod, rockbox, rockbox:<id>, desktop, linux)")
    look.add_argument("--label", metavar="TEXT",
                      help="name on the Restart row and the boot splash")
    look.add_argument("--package-name", metavar="NAME",
                      help="folder and zip name (default: derived from the release)")
    look.add_argument("--systems", metavar="LIST",
                      help="comma list of modes this package may start")
    look.add_argument("--splash", type=Path,
                      help="a 4:3 240p-360p image shown until the system boots")
    look.add_argument("--no-desktop", action="store_true",
                      help="hide and do not stage the Linux desktop (and its VNC settings)")
    look.add_argument("--no-reborn", action="store_true", help="hide Reborn")
    look.add_argument("--desktop-root", type=Path, metavar="TAR",
                      help="the desktop root tar; giving it includes the desktop even in a "
                           "preset that hides it")
    ap.add_argument("--radio-firmware", type=Path, metavar="DIR",
                    help="reviewed Wi-Fi/BT/FM files with SHA256SUMS "
                         "(default: firmware/.cache/radiofw)")
    ap.add_argument("--no-radio-firmware", action="store_true",
                    help="development only: build without the radio firmware")
    ap.add_argument("--youtube-oauth", type=Path, metavar="JSON",
                    help="owner OAuth client for YouTube Music sign-in (staged 0600)")
    feat = ap.add_argument_group("features (what the finished player may do)")
    remote = feat.add_mutually_exclusive_group()
    remote.add_argument("--no-remote", action="store_true",
                        help="seal the firmware: SSH and VNC can never be turned on")
    remote.add_argument("--remote", action="store_true",
                        help="allow SSH and VNC in an ipod or rockbox build")
    feat.add_argument("--no-packages", action="store_true",
                      help="hide the desktop's package keeper")
    feat.add_argument("--no-youtube", action="store_true", help="hide the YouTube downloader")
    feat.add_argument("--no-wireless-audio", action="store_true",
                      help="hide AirPlay/DLNA/Cast audio streaming")
    ap.add_argument("--ssh-on", action="store_true", help="keep SSH enabled at first boot")
    ap.add_argument("--wifi-ssh-guest", action="store_true",
                    help="keep Wi-Fi SSH up while a vPod guest owns USB (implied by --ssh-on)")
    ap.add_argument("--no-owner-key", action="store_true", help="do not install any SSH key")
    ap.add_argument("--update-key", type=Path, metavar="PRIVATE_KEY",
                    help="also sign an over-the-air update package")
    ap.add_argument("--update-notes", default="", help="notes shown with the update")
    ap.add_argument("--no-zip", action="store_true", help="leave the package folder only")
    ap.add_argument("--dry-run", action="store_true",
                    help="check the inputs and print the builder command, build nothing")
    return ap


def describe(args: argparse.Namespace) -> str:
    """One line for the log: the experience and what it will start."""
    single = args.single or ({"ipod": "reprise", "rockbox": "rockbox",
                              "desktop": "desktop"}.get(args.experience, ""))
    if single:
        return (f"experience {args.experience}: boots straight into {single}"
                + (f" (menu: Restart {args.label})" if args.label else ""))
    return (f"experience {args.experience}: the full selector"
            + (" without the desktop" if args.no_desktop else ""))


def make_flash_args(args: argparse.Namespace) -> list[str]:
    """Translate this command line into make-flash-package.py arguments.

    Only flags the caller actually set are forwarded, so every default stays in
    one place (make-flash-package.py) and the GUI cannot drift from the CLI.
    The unpacked pair is passed as two flags because argparse consumes exactly
    two values for `--unpacked`.
    """
    cmd = [sys.executable, str(MAKE_FLASH),
           "--release", str(args.release),
           "--experience", args.experience]
    if args.out:
        cmd[4:4] = ["--out", str(args.out)]
    if args.ipsw:
        cmd += ["--ipsw", str(args.ipsw)]
    if args.unpacked:
        cmd += ["--osos", str(args.unpacked[0]), "--firmware", str(args.unpacked[1])]
    if args.identity:
        cmd += ["--identity", args.identity]
    if args.rockbox:
        cmd += ["--rockbox", str(args.rockbox)]
    for build in args.rockbox_build:
        cmd += ["--rockbox-build", build]
    if args.single:
        cmd += ["--single", args.single]
    if args.label:
        cmd += ["--label", args.label]
    if args.package_name:
        cmd += ["--package-name", args.package_name]
    if args.systems:
        cmd += ["--systems", args.systems]
    if args.splash:
        cmd += ["--splash", str(args.splash)]
    if args.no_desktop:
        cmd += ["--no-desktop"]
    if args.no_reborn:
        cmd += ["--no-reborn"]
    if args.desktop_root and not args.no_desktop:
        cmd += ["--desktop-root", str(args.desktop_root)]
    if args.radio_firmware:
        cmd += ["--radio-firmware", str(args.radio_firmware)]
    if args.no_radio_firmware:
        cmd += ["--no-radio-firmware"]
    if args.youtube_oauth:
        cmd += ["--youtube-oauth", str(args.youtube_oauth)]
    for flag in ("no_remote", "remote", "no_packages", "no_youtube", "no_wireless_audio"):
        if getattr(args, flag):
            cmd += ["--" + flag.replace("_", "-")]
    if args.ssh_on:
        cmd += ["--ssh-on"]
    if args.wifi_ssh_guest:
        cmd += ["--wifi-ssh-guest"]
    if args.no_owner_key:
        cmd += ["--no-owner-key"]
    if args.update_key:
        cmd += ["--update-key", str(args.update_key)]
    if args.update_notes:
        cmd += ["--update-notes", args.update_notes]
    if args.no_zip:
        cmd += ["--no-zip"]
    return cmd


def check_inputs(args: argparse.Namespace) -> list[str]:
    """Problems that would waste a long build, named before it starts."""
    problems = []
    if not (args.release / "manifest.json").is_file():
        problems.append(f"{args.release}: no manifest.json (not an unpacked first-install folder)")
    if not (args.release / "MT6582_Android_scatter.txt").is_file():
        problems.append(f"{args.release}: no MT6582_Android_scatter.txt")
    if args.ipsw and not args.ipsw.is_file():
        problems.append(f"{args.ipsw}: not a file")
    if args.unpacked:
        for p in args.unpacked:
            if not p.is_file():
                problems.append(f"{p}: not a file")
    if args.rockbox and not args.rockbox.is_file():
        problems.append(f"{args.rockbox}: not a file")
    if args.experience == "ipod" and not args.ipsw and not args.unpacked and not args.seed_dir:
        problems.append("the ipod experience needs --ipsw or --unpacked OSOS FIRMWARE "
                        "(or a seed that carries guest/classic/reprise.bin)")
    if args.experience == "rockbox" and not args.rockbox:
        problems.append("the rockbox experience needs --rockbox")
    if args.splash:
        if not args.splash.is_file():
            problems.append(f"{args.splash}: not a file")
        else:
            try:
                from PIL import Image
            except ImportError:
                problems.append("a splash needs Pillow: python3 -m pip install pillow")
            else:
                with Image.open(args.splash) as im:
                    w, h = im.size
                if abs(w * 3 - h * 4) > 4 or not 240 <= h <= 360:
                    problems.append(f"{args.splash}: {w}x{h} is not a 4:3 image 240-360 lines tall")
    radio = args.radio_firmware or HERE / ".cache" / "radiofw"
    if not args.no_radio_firmware:
        if not (radio / "SHA256SUMS").is_file():
            problems.append(f"{radio}: no SHA256SUMS (pass --radio-firmware DIR "
                            "or --no-radio-firmware for a development build)")
    if not args.no_owner_key and not (Path.home() / ".ssh" / "y2_ed25519.pub").is_file() \
            and not (HERE / "iridium-release.pub").is_file():
        problems.append("no owner key found; pass --no-owner-key for a public package")
    return problems


def main() -> int:
    """Check the inputs, say what will be built, then run the builder."""
    ap = build_parser()
    args = ap.parse_args()
    problems = check_inputs(args)
    if problems:
        for p in problems:
            print(f"iridium-build: {p}", file=sys.stderr)
        return 2
    if not args.dry_run and args.out is None:
        ap.error("--out is required to build a package (it is optional with --dry-run)")
    print(describe(args))
    if args.splash:
        print(f"splash: {args.splash} -> 480x360 raw frame")
    cmd = make_flash_args(args)
    if args.dry_run:
        print("would run:", " ".join(str(c) for c in cmd))
        if not args.out:
            print("add --out DIR to build this package")
        return 0
    print("building; the package is written under", args.out, flush=True)
    import subprocess
    return subprocess.call(cmd)


if __name__ == "__main__":
    sys.exit(main())
