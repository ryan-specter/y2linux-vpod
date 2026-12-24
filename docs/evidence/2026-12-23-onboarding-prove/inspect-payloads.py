#!/usr/bin/env python3
"""debugfs first-install zips: flavour guest, addons, runner/conduit/radio."""
from __future__ import annotations

import glob
import hashlib
import json
import os
import shutil
import subprocess
import zipfile

REPO = "/Users/ryan/Documents/GitHub/vpod-linux"
ZDIR = REPO + "/firmware/out/first-install-20261223"
OUT = os.environ.get("INSPECT_OUT", "/tmp/onboard-prove")
DEBUGFS = os.environ.get("DEBUGFS", "/usr/sbin/debugfs")


def dcat(img: str, path: str) -> bytes:
    r = subprocess.run([DEBUGFS, "-R", "cat " + path, img], capture_output=True)
    return r.stdout


def exists(img: str, path: str) -> bool:
    r = subprocess.run([DEBUGFS, "-R", "stat " + path, img], capture_output=True, text=True)
    return "Inode:" in (r.stdout + r.stderr)


def ls(img: str, path: str) -> str:
    r = subprocess.run([DEBUGFS, "-R", "ls -l " + path, img], capture_output=True, text=True)
    return r.stdout


def main() -> None:
    os.makedirs(OUT, exist_ok=True)
    report = []
    for zp in sorted(glob.glob(ZDIR + "/*.zip")):
        name = os.path.basename(zp)
        print("====", name, flush=True)
        work = os.path.join(OUT, "cur")
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        with zipfile.ZipFile(zp) as zf:
            members = [
                i.filename
                for i in zf.infolist()
                if i.filename.endswith(("Y2DATA.img", "Y2ROOT.img"))
            ]
            for m in members:
                zf.extract(m, work)
        data = glob.glob(work + "/**/Y2DATA.img", recursive=True)[0]
        root = glob.glob(work + "/**/Y2ROOT.img", recursive=True)[0]
        rec: dict = {"zip": name}
        rec["experience"] = dcat(root, "/usr/share/podium/seed/podium/experience").decode(
            "utf-8", "replace"
        )
        rec["root_files"] = {
            p: exists(root, p)
            for p in (
                "/usr/bin/podium-conduit",
                "/usr/bin/podium-radio",
                "/usr/bin/podium-emulator",
                "/usr/share/podium/seed/podium/experience",
                "/usr/share/podium/fw-38.9.0.5",
            )
        }
        bins = {}
        for label, img, path in (
            ("conduit", root, "/usr/bin/podium-conduit"),
            ("radio", root, "/usr/bin/podium-radio"),
            ("emulator", root, "/usr/bin/podium-emulator"),
            ("runner", data, "/podium/guest/runner-y2"),
            ("split", root, "/usr/bin/iridium-split"),
            ("reprise_update", root, "/usr/bin/iridium-reprise-update.sh"),
            ("rbupdate", root, "/usr/bin/iridium-rbupdate"),
        ):
            blob = dcat(img, path)
            bins[label] = hashlib.md5(blob).hexdigest() if blob else None
            bins[label + "_n"] = len(blob)
        rec["md5"] = bins
        conduit = dcat(root, "/usr/bin/podium-conduit")
        rec["dbg_hang"] = b"dbg_hang" in conduit
        rec["has_dont_connect"] = b"Don't connect" in conduit
        rec["has_use_this_version"] = b"Use this version" in conduit
        rec["emulator_extents_w"] = b"classic.extents.w" in dcat(root, "/usr/bin/podium-emulator")
        data_paths = [
            "/podium/guest/classic/reprise.bin",
            "/podium/guest/classic/osos-2.0.5.body",
            "/podium/guest/classic/extensions",
            "/podium/rb/ipod6g/rockbox.bin",
            "/podium/rb/podbox/rockbox.bin",
            "/podium/rb/rockpod/rockbox.bin",
            "/podium/disk/.rockbox",
            "/podium/disk/.rockbox-ipod6g",
            "/podium/disk/.rockbox-podbox",
            "/podium/disk/.rockbox-rockpod",
            "/podium/classic-view/real/classic.extents",
            "/podium/classic-view/real/classic.extents.w",
            "/podium/classic-view/real/classic-view.size",
        ]
        rec["data"] = {p: exists(data, p) for p in data_paths}
        rec["ext_ls"] = (
            ls(data, "/podium/guest/classic/extensions")
            if rec["data"]["/podium/guest/classic/extensions"]
            else ""
        )
        rec["ext_count"] = rec["ext_ls"].count(".rvx")
        rec["power_off_rvx"] = exists(data, "/podium/guest/classic/extensions/power-off.rvx")
        rec["wifi_rvx"] = exists(data, "/podium/guest/classic/extensions/wifi.rvx")
        for fork, folder in (
            ("ipod6g", ".rockbox-ipod6g"),
            ("podbox", ".rockbox-podbox"),
            ("rockpod", ".rockbox-rockpod"),
        ):
            rec[fork + "_power_off"] = exists(
                data, f"/podium/disk/{folder}/rocks/apps/power_off.rock"
            )
            rec[fork + "_wifi"] = exists(data, f"/podium/disk/{folder}/rocks/apps/wi-fi.rock")
        rec["seed_runner"] = exists(root, "/usr/share/podium/seed/podium/guest/runner-y2")
        rec["radio_fw_root"] = exists(root, "/lib/firmware")
        if rec["data"]["/podium/classic-view/real/classic.extents"]:
            rec["extents"] = dcat(data, "/podium/classic-view/real/classic.extents").decode(
                "utf-8", "replace"
            )
            rec["view_size"] = dcat(data, "/podium/classic-view/real/classic-view.size").decode(
                "utf-8", "replace"
            )
        else:
            rec["extents"] = ""
            rec["view_size"] = ""
        report.append(rec)
        shutil.rmtree(work, ignore_errors=True)

    path = os.path.join(OUT, "payloads.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=2)
    print("WROTE", path)
    for rec in report:
        print("---", rec["zip"])
        print(rec["experience"].strip())
        print("md5", rec["md5"])
        print(
            "dbg_hang",
            rec["dbg_hang"],
            "dont_connect",
            rec["has_dont_connect"],
            "use_this",
            rec["has_use_this_version"],
        )
        print("data", rec["data"])
        print(
            "ext",
            rec["ext_count"],
            "power-off.rvx",
            rec["power_off_rvx"],
            "wifi.rvx",
            rec["wifi_rvx"],
        )
        print(
            "plugins",
            {
                k: rec[k]
                for k in rec
                if k.endswith("_power_off") or k.endswith("_wifi")
            },
        )
        print("view_size", rec["view_size"].strip())
        print("extents:\n", rec["extents"])


if __name__ == "__main__":
    main()
