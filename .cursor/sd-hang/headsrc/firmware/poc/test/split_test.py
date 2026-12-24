"""End-to-end test of iridium-split on a card image laid out like the Y2's.

    python3 split_test.py iridium-split PATH/TO/iridium-fatmove(host build) WORKDIR"""

import hashlib, os, random, struct, subprocess, sys
from pathlib import Path

SPLIT, FATMOVE, W = sys.argv[1], sys.argv[2], Path(sys.argv[3])
W.mkdir(parents=True, exist_ok=True)
ENV = dict(os.environ, MTOOLS_SKIP_CHECK="1", IRIDIUM_FATMOVE=FATMOVE,
           IRIDIUM_SPLIT_STATE=str(W / "state"))
CARD = W / "card.img"
ENV["IRIDIUM_SPLIT_CARD"] = str(CARD)
SECTORS = 8_388_608              # 4 GiB
B = 2048 + 2_097_152             # Y2Linux 1 GiB, the vPod the rest
rng = random.Random(11)


def run(*cmd, ok=True):
    """Run with the test environment."""
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=ENV)
    if ok and r.returncode:
        raise SystemExit(f"{cmd[0]}: {r.stdout}{r.stderr}")
    return r.stdout


def table():
    """(start, size) of the card's two partitions."""
    out = run("sfdisk", "-d", CARD)
    rows = [l for l in out.splitlines() if "start=" in l]
    return [tuple(int(x.split("=")[1]) for x in l.split(":")[1].split(",")[:2]) for l in rows]


def fill(start, label):
    """Some files on the volume at start; their hashes."""
    v, files = f"{CARD}@@{start * 512}", {}
    run("mmd", "-i", v, "::/Music")
    for i in range(40):
        data = rng.randbytes(rng.choice([1000, 90_000, 3_000_000]))
        p = W / "f.bin"
        p.write_bytes(data)
        name = f"Music/{label} track {i:02d}.mp3"
        run("mcopy", "-i", v, p, "::/" + name)
        files[name] = hashlib.sha256(data).hexdigest()
    return files


def verify(start, size, files):
    """fsck.fat clean and the files intact."""
    part = W / "part.img"
    run("dd", f"if={CARD}", f"of={part}", "bs=512", f"skip={start}", f"count={size}", "conv=sparse", "status=none")
    r = subprocess.run(["fsck.fat", "-n", str(part)], capture_output=True, text=True)
    assert r.returncode == 0, r.stdout[-800:]
    for name, sha in files.items():
        out = W / "o.bin"
        run("mcopy", "-n", "-i", part, "::/" + name, out)
        assert hashlib.sha256(out.read_bytes()).hexdigest() == sha, name
        out.unlink()
    part.unlink()


def inner(b):
    """The iPod disk's partition 2 (start, size) and firmware hash."""
    with open(CARD, "rb") as f:
        f.seek(b * 512)
        mbr = f.read(512)
        f.seek((b + 63) * 512)
        fw = f.read(4096)
    return struct.unpack_from("<II", mbr, 446 + 16 + 8), hashlib.sha256(fw).hexdigest()


# the card
with open(CARD, "wb") as f:
    f.truncate(SECTORS * 512)
run("sh", "-c", f"printf 'label: dos\\nstart=2048, size={B - 2048}, type=c\\nstart={B}, size={SECTORS - B}, type=da\\n' | sfdisk -q {CARD}")
run("mkfs.fat", "-F", "32", "-s", "8", "-h", "2048", "--offset", "2048", "-n", "Y2", CARD, (B - 2048) // 2)
# the iPod disk inside the second partition
ipod = W / "ipod.img"
with open(ipod, "wb") as f:
    f.truncate((SECTORS - B) * 512)
run("sh", "-c", f"printf 'label: dos\\nstart=63, size={32768 - 63}, type=0\\nstart=32768, size={SECTORS - B - 32768}, type=b\\n' | sfdisk -q {ipod}")
with open(ipod, "r+b") as f:
    f.seek(63 * 512)
    f.write(rng.randbytes(4096))           # a stand-in firmware partition
run("dd", f"if={ipod}", f"of={CARD}", "bs=512", f"seek={B}", "count=32768", "conv=notrunc", "status=none")
run("mkfs.fat", "-F", "32", "-S", "4096", "-s", "1", "-h", "4096", "--offset", str((B + 32768) // 8), "-n", "IPOD", CARD,
    (SECTORS - B - 32768) // 2)
lin, vp = fill(2048, "linux"), fill(B + 32768, "ipod")
fw0 = inner(B)[1]
print("status:", run("sh", SPLIT, "status").split())


def check_all(tag):
    """Both sides and the iPod disk's head as the table says."""
    (ls, lsz), (vs, vsz) = table()
    assert ls == 2048 and ls + lsz == vs and vs + vsz == SECTORS
    (p2s, p2z), fw = inner(vs)
    assert p2s == 32768 and p2z == vsz - 32768 and fw == fw0, (p2s, p2z, vsz)
    with open(CARD, "rb") as f:
        f.seek(ls * 512 + 11)
        assert struct.unpack("<H", f.read(2))[0] == 512, "Y2Linux BPB sector size"
        f.seek(ls * 512 + 28)
        assert struct.unpack("<I", f.read(4))[0] == 2048, "Y2Linux hidden sectors"
        f.seek((vs + 32768) * 512 + 11)
        assert struct.unpack("<H", f.read(2))[0] == 4096, "vPod BPB sector size"
        f.seek((vs + 32768) * 512 + 28)
        assert struct.unpack("<I", f.read(4))[0] == 4096, "vPod hidden sectors"
    verify(2048, lsz, lin)
    verify(vs + 32768, vsz - 32768, vp)
    print(f"{tag}: Y2Linux {lsz // 2048} MB, vPod {vsz // 2048} MB: files, firmware, tables ok")


for pct in (85, 40):
    print(run("sh", SPLIT, "plan", pct).split())
    run("sh", SPLIT, "apply", pct)
    check_all(f"apply {pct}%")
before = table()
run("sh", SPLIT, "undo")
check_all("undo")
print("all passed" if table() != before else "undo left the table")
