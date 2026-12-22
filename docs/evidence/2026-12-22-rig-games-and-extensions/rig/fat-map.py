#!/usr/bin/env python3
"""Map files in a FAT32 volume inside a disk image to absolute 512-byte LBAs.

usage: fat-map.py DISK.img VOLUME_START_LBA PATH...
Each PATH is a directory (its entries are listed) or a file. Prints one line
per file: name, size, first LBA and last LBA of each contiguous run, so an ATA
read trace can be matched against them. Read-only; long names supported.
"""
import struct
import sys


def main():
    img, vol_lba = sys.argv[1], int(sys.argv[2])
    f = open(img, "rb")

    def rd(lba, n=1):
        f.seek(lba * 512)
        return f.read(512 * n)

    bs = rd(vol_lba)
    bps, spc, rsv, nfat = struct.unpack_from("<HBHB", bs, 11)
    k = bps // 512  # 512-byte LBAs per FAT sector (the guest volume uses 4096)
    fatsz, root = struct.unpack_from("<I", bs, 36)[0], struct.unpack_from("<I", bs, 44)[0]
    fat_lba = vol_lba + rsv * k
    data_lba = fat_lba + nfat * fatsz * k
    spc *= k  # cluster size in 512-byte LBAs from here on

    def nxt(c):
        off = c * 4
        return struct.unpack_from("<I", rd(fat_lba + off // 512), off % 512)[0] & 0x0FFFFFFF

    def chain(c):
        out = []
        while 2 <= c < 0x0FFFFFF8 and len(out) < 1 << 20:
            out.append(c)
            c = nxt(c)
        return out

    def clu_lba(c):
        return data_lba + (c - 2) * spc

    def entries(c):
        raw = b"".join(rd(clu_lba(x), spc) for x in chain(c))
        lfn = {}
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = {}
                continue
            if e[11] == 0x0F:
                seq = e[0] & 0x1F
                part = e[1:11] + e[14:26] + e[28:32]
                lfn[seq] = part.decode("utf-16le", "ignore").split("\x00")[0].rstrip("\uffff")
                continue
            short = e[0:8].decode("ascii", "replace").rstrip() + (
                "." + e[8:11].decode("ascii", "replace").rstrip() if e[8:11].strip() else "")
            name = "".join(lfn[k] for k in sorted(lfn)) or short
            lfn = {}
            first = struct.unpack_from("<H", e, 20)[0] << 16 | struct.unpack_from("<H", e, 26)[0]
            yield name, e[11], first, struct.unpack_from("<I", e, 28)[0]

    def find(path):
        c, attr = root, 0x10
        for part in [p for p in path.split("/") if p]:
            for name, a, first, _ in entries(c):
                if name.lower() == part.lower():
                    c, attr = first, a
                    break
            else:
                return None, None
        return c, attr

    def runs(c):
        out, start, prev = [], None, None
        for x in chain(c):
            if prev is not None and x == prev + 1:
                prev = x
                continue
            if start is not None:
                out.append((clu_lba(start), clu_lba(prev) + spc - 1))
            start = prev = x
        if start is not None:
            out.append((clu_lba(start), clu_lba(prev) + spc - 1))
        return out

    print(f"volume lba {vol_lba} fat {fat_lba} data {data_lba} spc {spc} root {root}")
    for path in sys.argv[3:]:
        c, attr = find(path)
        if c is None:
            print(f"{path}: missing")
            continue
        print(f"{path}/ dir runs {runs(c)}" if attr & 0x10 else f"{path}: runs {runs(c)}")
        if attr & 0x10:
            for name, a, first, size in entries(c):
                if name in (".", ".."):
                    continue
                print(f"  {name} {'dir' if a & 0x10 else size} {runs(first) if first else []}")


main()
