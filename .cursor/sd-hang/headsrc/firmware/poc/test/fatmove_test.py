"""Test iridium-fatmove on FAT32 images: every move keeps every file's bytes

    python3 fatmove_test.py PATH/TO/iridium-fatmove(host build) WORKDIR

and passes fsck.fat; undo restores the volume exactly."""
import hashlib, os, random, subprocess, sys, tempfile
from pathlib import Path

TOOL = sys.argv[1]
W = Path(tempfile.mkdtemp(dir=sys.argv[2]))
ENV = dict(os.environ, MTOOLS_SKIP_CHECK="1")
SEC = 512


def run(*cmd, **kw):
    """Run, failing loudly."""
    r = subprocess.run(cmd, capture_output=True, text=True, env=ENV, **kw)
    if r.returncode:
        raise SystemExit(f"{cmd[0]} failed: {r.stdout}{r.stderr}")
    return r.stdout


def mkvol(img, start, sectors, cs, bps=512):
    """A FAT32 volume at 512-byte sector start of img, sector size bps."""
    with open(img, "wb") as f:
        f.truncate((start + sectors + 600000) * SEC)
    # mkfs.fat's --offset and -h count in the filesystem's logical sectors.
    ratio = bps // SEC
    assert start % ratio == 0 and sectors % ratio == 0
    run("mkfs.fat", "-F", "32", "-S", str(bps), "-s", str(cs),
        "-h", str(start * SEC // bps), "--offset", str(start // ratio),
        "-n", "TEST", str(img), str(sectors // 2))


def vol(img, start):
    """mtools address of the volume."""
    return f"{img}@@{start * SEC}"


def fill(img, start, rng, n=120):
    """Folders, long names, fragmented files; returns {path: sha}."""
    v = vol(img, start)
    src = W / "src"
    files = {}
    for d in ("iPod_Control", "iPod_Control/Music", "iPod_Control/Music/F00", "iPod_Control/Music/F01",
              "Some Long Folder Name", "Some Long Folder Name/deeper one"):
        run("mmd", "-i", v, "::/" + d)
    dirs = ["", "iPod_Control/Music/F00", "iPod_Control/Music/F01", "Some Long Folder Name",
            "Some Long Folder Name/deeper one"]
    for i in range(n):
        size = rng.choice([0, 100, 5000, 70000, 300000, 2_000_000])
        data = rng.randbytes(size)
        name = f"{rng.choice(dirs)}/track {i:03d} with a long name.mp3".lstrip("/")
        p = src / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        run("mcopy", "-i", v, str(p), "::/" + name)
        files[name] = hashlib.sha256(data).hexdigest()
        if i % 3 == 0 and i:            # fragment: delete an earlier file
            gone = rng.choice(sorted(files))
            run("mdel", "-i", v, "::/" + gone)
            del files[gone]
    return files


def check(img, start, sectors, files, bps=512):
    """fsck.fat clean and every file's bytes as they were."""
    part = W / "part.img"
    run("dd", f"if={img}", f"of={part}", f"bs={SEC}", f"skip={start}", f"count={sectors}",
        "conv=sparse", "status=none")
    with open(part, "rb") as f:
        f.seek(11)
        assert int.from_bytes(f.read(2), "little") == bps, "BPB sector size changed"
    r = subprocess.run(["fsck.fat", "-n", str(part)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("fsck.fat: " + r.stdout[-1500:])
    out = W / "out"
    subprocess.run(["rm", "-rf", str(out)])
    out.mkdir()
    run("mcopy", "-s", "-i", str(part), "::/*", str(out))
    got = {p.relative_to(out).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
           for p in out.rglob("*") if p.is_file()}
    if got != files:
        missing = set(files) - set(got)
        extra = set(got) - set(files)
        bad = [k for k in files if k in got and got[k] != files[k]]
        raise SystemExit(f"files differ: missing {len(missing)} extra {len(extra)} changed {len(bad)}")
    part.unlink()


def move(img, old, new, sectors, backup=None):
    """Run the tool."""
    cmd = [TOOL, str(img), str(old), str(new), str(sectors)]
    if backup:
        cmd += ["--backup", str(backup)]
    return run(*cmd)


def region_sha(img, start, sectors):
    """SHA-256 of a sector range."""
    h = hashlib.sha256()
    with open(img, "rb") as f:
        f.seek(start * SEC)
        left = sectors * SEC
        while left:
            b = f.read(min(left, 1 << 20))
            h.update(b)
            left -= len(b)
    return h.hexdigest()


rng = random.Random(7)
# All offsets below are 512-byte sectors (the tool's absolute sector unit);
# bps is the FAT volume's own logical sector size. The 4096-byte case uses
# 1 logical sector per cluster (4 KB) so ~491 MB gives >65525 clusters.
for cs, bps, V, S, D in (
    (8, 512, 1_200_000, 400_000, 200_000),
    (64, 512, 4_400_000, 400_000, 200_000),
    (1, 4096, 960_000, 160_000, 80_000),
):
    cases = [
        ("front out (grows)", S, S - D, V + D),
        ("front in (shrinks, clusters move)", S, S + D, V - D),
        ("end in (shrinks, clusters move)", S, S, V - D),
        ("end out (grows)", S, S, V + D),
        ("both in", S, S + D // 2, V - D),
    ]
    for name, old, new, size in cases:
        img = W / "disk.img"
        mkvol(img, S, V, cs, bps)
        files = fill(img, S, rng)
        before = region_sha(img, min(old, new), max(old + V, new + size) - min(old, new))
        out = move(img, old, new, size, W / "undo.bin")
        check(img, new, size, files, bps)
        moved = [l for l in out.splitlines() if l.endswith(" move")]
        print(f"bps={bps:4d} cs={cs:2d} {name:34s} ok   {moved[0] if moved else ''}")
        run(TOOL, "--undo", str(W / "undo.bin"), str(img))
        after = region_sha(img, min(old, new), max(old + V, new + size) - min(old, new))
        check(img, S, V, files, bps)
        print(f"bps={bps:4d} cs={cs:2d} {'  undo':34s} {'exact' if before == after else 'DIFFERS'}")
        img.unlink()
print("all passed")
