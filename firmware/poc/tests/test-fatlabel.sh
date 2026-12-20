#!/bin/sh
# test-fatlabel: check iridium-fatlabel derive/get/set/name against small FAT32
# and HFS+ images (bare volumes and MBR/GPT/APM whole iPod disks).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -Wall -Wextra -Werror -o "$tmp/fatlabel" "$here/../iridium-fatlabel.c"
tool=$tmp/fatlabel
fail() { echo "FAIL: $*" >&2; exit 1; }

# Build a FAT32 image with a label in the boot sector, backup boot sector and
# root-directory volume entry. MODE "bare" starts at sector 0; MODE "mbr" puts
# the volume at LBA 32 behind an MBR entry of type 0x0b. ROOTLABEL "none"
# leaves the root directory empty (no volume entry).
python3 - "$tmp" <<'PY'
import sys, os
tmp = sys.argv[1]

def boot(label, totsec=128, bps=512, spc=1, reserved=32, nfats=2, fatsz=1):
    b = bytearray(bps)
    b[0:3] = b"\xeb\x58\x90"
    b[3:11] = b"MSWIN4.1"
    b[11:13] = bps.to_bytes(2, "little")
    b[13] = spc
    b[14:16] = reserved.to_bytes(2, "little")
    b[16] = nfats
    b[21] = 0xF8
    b[32:36] = totsec.to_bytes(4, "little")
    b[36:40] = fatsz.to_bytes(4, "little")
    b[44:48] = (2).to_bytes(4, "little")      # root cluster
    b[48:50] = (1).to_bytes(2, "little")      # FSInfo
    b[50:52] = (6).to_bytes(2, "little")      # backup boot
    b[64] = 0x80
    b[66] = 0x29
    b[67:71] = (0x12345678).to_bytes(4, "little")
    b[71:82] = label.ljust(11).encode()[:11]
    b[82:90] = b"FAT32   "
    b[510:512] = b"\x55\xaa"
    return b

def make(path, label="IPOD", root_label=True, mbr=False):
    bps = 512
    reserved, nfats, fatsz, spc = 32, 2, 1, 1
    totsec = 128
    heap = reserved + nfats * fatsz
    base = 32 * bps if mbr else 0
    total = base + totsec * bps
    img = bytearray(total)
    b = boot(label, totsec)
    img[base:base + bps] = b
    img[base + 6 * bps:base + 7 * bps] = b      # backup boot sector
    # FATs: media/EOC entries and root cluster 2 marked EOC.
    fat = bytearray(fatsz * bps)
    fat[0:4] = (0x0FFFFFF8).to_bytes(4, "little")
    fat[4:8] = (0x0FFFFFFF).to_bytes(4, "little")
    fat[8:12] = (0x0FFFFFFF).to_bytes(4, "little")
    for i in range(nfats):
        off = base + (reserved + i * fatsz) * bps
        img[off:off + len(fat)] = fat
    root = base + heap * bps
    if root_label:
        ent = bytearray(32)
        ent[0:11] = label.ljust(11).encode()[:11]
        ent[11] = 0x08
        img[root:root + 32] = ent
    if mbr:
        m = bytearray(512)
        off = 446
        m[off + 4] = 0x0B
        m[off + 8:off + 12] = (32).to_bytes(4, "little")
        m[off + 12:off + 16] = (totsec).to_bytes(4, "little")
        m[510:512] = b"\x55\xaa"
        img[0:512] = m
    with open(path, "wb") as f:
        f.write(img)

make(f"{tmp}/bare.img", "IPOD")
make(f"{tmp}/mbr.img", "IPOD", mbr=True)
make(f"{tmp}/empty.img", "NO NAME", root_label=False)
PY

[ "$("$tool" derive "Ryan's iPod Classic")" = "RYAN'S IPOD" ] || fail "derive name"
[ "$("$tool" derive "a/b:c")" = "A B C" ] || fail "derive invalid chars"
[ "$("$tool" derive "!!!")" = "IPOD" ] || fail "derive empty fallback"
[ "$("$tool" derive "lower-1234567890")" = "LOWER-12345" ] || fail "derive truncation"

[ "$("$tool" get "$tmp/bare.img")" = "IPOD" ] || fail "initial get"
"$tool" set "My Music!" "$tmp/bare.img"
[ "$("$tool" get "$tmp/bare.img")" = "MY MUSIC!" ] || fail "set get"
python3 - "$tmp/bare.img" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
want = b"MY MUSIC!  "
assert d[71:82] == want, (d[71:82], want)
assert d[6*512+71:6*512+82] == want, "backup boot label not updated"
root = (32 + 2*1) * 512
assert d[root:root+11] == want and d[root+11] == 0x08, "root volume entry not updated"
PY

"$tool" name "Ryan's iPod Classic" "$tmp/bare.img"
[ "$("$tool" get "$tmp/bare.img")" = "RYAN'S IPOD" ] || fail "name get"

[ "$("$tool" get "$tmp/mbr.img")" = "IPOD" ] || fail "mbr get"
"$tool" set "Mbr Drive" "$tmp/mbr.img"
[ "$("$tool" get "$tmp/mbr.img")" = "MBR DRIVE" ] || fail "mbr set"
python3 - "$tmp/mbr.img" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
base = 32 * 512
want = b"MBR DRIVE  "
assert d[base+71:base+82] == want
assert d[base+6*512+71:base+6*512+82] == want
root = base + (32 + 2) * 512
assert d[root:root+11] == want and d[root+11] == 0x08
PY

# Root directory without a volume-label entry: set must add one.
"$tool" set "NEWLABEL" "$tmp/empty.img"
[ "$("$tool" get "$tmp/empty.img")" = "NEWLABEL" ] || fail "empty root get"
python3 - "$tmp/empty.img" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
root = 34 * 512
assert d[root:root+11] == b"NEWLABEL   " and d[root+11] == 0x08, "root entry not added"
PY

# An HFS+ style volume must be refused.
python3 - "$tmp/hfs.img" <<'PY'
import sys
with open(sys.argv[1], "wb") as f:
    f.write(b"\0" * 4096)
PY
if "$tool" get "$tmp/hfs.img" >/dev/null 2>&1; then fail "accepted non-FAT volume"; fi

# iridium-vpod label + name-driven label integration with a stub helper.
cat > "$tmp/vpod-fatlabel" <<'SH'
#!/bin/sh
case "$1" in
derive) printf '%s\n' "$2" | tr 'a-z' 'A-Z' | cut -c1-11 ;;
set) printf '%s\n' "$2" | tr 'a-z' 'A-Z' > "$VPOD_FAT_STATE" ;;
name) label=$(printf '%s\n' "$2" | tr 'a-z' 'A-Z' | cut -c1-11); printf '%s\n' "$label" > "$VPOD_FAT_STATE"; printf '%s\n' "$label" ;;
get) cat "$VPOD_FAT_STATE" 2>/dev/null || echo IPOD ;;
esac
SH
chmod +x "$tmp/vpod-fatlabel"
VPOD_FAT_STATE=$tmp/vpod.fat
[ "$(VPOD_FAT_STATE="$VPOD_FAT_STATE" IRIDIUM_FATLABEL="$tmp/vpod-fatlabel" sh "$here/../iridium-vpod" label --from-name "Ryan's iPod Classic")" = "RYAN'S IPOD" ] || fail "iridium-vpod label --from-name"
[ "$(cat "$VPOD_FAT_STATE")" = "RYAN'S IPOD" ] || fail "label --from-name did not set helper"
[ "$(VPOD_FAT_STATE="$VPOD_FAT_STATE" IRIDIUM_FATLABEL="$tmp/vpod-fatlabel" sh "$here/../iridium-vpod" label "Custom Drive")" = "CUSTOM DRIVE" ] || fail "iridium-vpod label set"
[ "$(VPOD_FAT_STATE="$VPOD_FAT_STATE" IRIDIUM_FATLABEL="$tmp/vpod-fatlabel" sh "$here/../iridium-vpod" label)" = "CUSTOM DRIVE" ] || fail "iridium-vpod label get"
# ---- HFS+ ---------------------------------------------------------------
# Build small HFS+ volumes (volume header, alternate header, catalog header
# node, catalog leaf node with root folder key + folder thread) in bare, MBR,
# GPT and APM containers, plus journal/dirty/corrupt/full variants.
python3 - "$tmp" <<'PY'
import sys, os
tmp = sys.argv[1]
BS, TOTAL, CAT_START, CAT_BLOCKS = 4096, 64, 10, 8

def key(parent, name):
    nb = name if isinstance(name, bytes) else name.encode("utf-16-be")
    return (6 + len(nb)).to_bytes(2, "big") + parent.to_bytes(4, "big") + (len(nb) // 2).to_bytes(2, "big") + nb

def folder_rec(name):
    body = bytearray(88)
    body[0:2] = (1).to_bytes(2, "big")
    body[8:12] = (2).to_bytes(4, "big")
    return key(1, name) + body

def thread_rec(name):
    nb = name.encode("utf-16-be")
    body = ((3).to_bytes(2, "big") + b"\0\0" + (1).to_bytes(4, "big") +
            (len(nb) // 2).to_bytes(2, "big") + nb)
    return key(2, b"") + body

def leaf_node(name, fillers):
    recs = [folder_rec(name), thread_rec(name)]
    for i in range(fillers):
        recs.append(key(3 + i, b"") + (4).to_bytes(2, "big"))
    node = bytearray(BS)
    node[8] = 0xFF
    node[9] = 1
    node[10:12] = len(recs).to_bytes(2, "big")
    pos = 14
    offs = []
    for r in recs:
        offs.append(pos)
        node[pos:pos + len(r)] = r
        pos += len(r)
    for i, o in enumerate(offs):
        node[BS - 2 * (i + 1):BS - 2 * i] = o.to_bytes(2, "big")
    node[BS - 2 * (len(recs) + 1):BS - 2 * len(recs)] = pos.to_bytes(2, "big")
    return node

def header_node(leaf_records):
    node = bytearray(BS)
    node[8] = 1
    node[10:12] = (3).to_bytes(2, "big")
    node[14:16] = (1).to_bytes(2, "big")       # treeDepth
    node[16:20] = (2).to_bytes(4, "big")       # rootNode
    node[20:24] = leaf_records.to_bytes(4, "big")
    node[24:28] = (1).to_bytes(4, "big")       # firstLeafNode
    node[28:32] = (1).to_bytes(4, "big")       # lastLeafNode
    node[32:34] = BS.to_bytes(2, "big")        # nodeSize
    node[36:40] = (8).to_bytes(4, "big")       # totalNodes
    return node

def volume(label="IPOD", attrs=0x100, journal=None, fillers=0):
    vol = bytearray(BS * TOTAL)
    h = bytearray(512)
    h[0:2] = b"H+"
    h[2:4] = (4).to_bytes(2, "big")
    h[4:8] = attrs.to_bytes(4, "big")
    h[40:44] = BS.to_bytes(4, "big")
    h[44:48] = TOTAL.to_bytes(4, "big")
    h[272:280] = (BS * CAT_BLOCKS).to_bytes(8, "big")
    h[284:288] = CAT_BLOCKS.to_bytes(4, "big")
    h[288:292] = CAT_START.to_bytes(4, "big")
    h[292:296] = CAT_BLOCKS.to_bytes(4, "big")
    if journal is not None:
        jib_block = 20
        h[12:16] = jib_block.to_bytes(4, "big")
        jib = bytearray(512)
        jflags = journal.get("flags", 1)
        joff, jsize = 40 * BS, BS
        jib[0:4] = jflags.to_bytes(4, "big")
        jib[36:44] = joff.to_bytes(8, "big")
        jib[44:52] = jsize.to_bytes(8, "big")
        vol[jib_block * BS:jib_block * BS + 512] = jib
        if not (jflags & 4):
            jh = bytearray(32)
            jh[0:4] = (0x4a4e4c78).to_bytes(4, "little")
            jh[4:8] = (0x12345678).to_bytes(4, "little")
            jh[8:16] = journal.get("start", 0x100).to_bytes(8, "little")
            jh[16:24] = journal.get("end", 0x100).to_bytes(8, "little")
            jh[24:32] = jsize.to_bytes(8, "little")
            vol[joff:joff + 32] = jh
    vol[1024:1536] = h
    vol[len(vol) - 1024:len(vol) - 512] = h
    cat = CAT_START * BS
    vol[cat:cat + BS] = header_node(2 + fillers)
    vol[cat + BS:cat + 2 * BS] = leaf_node(label, fillers)
    return bytes(vol)

def write_image(path, vol, wrap="bare"):
    if wrap == "bare":
        base = 0
        img = bytearray(vol)
    elif wrap == "mbr":
        base = 32 * 512
        img = bytearray(base + len(vol))
        img[base:base + len(vol)] = vol
        m = 446
        img[m + 4] = 0xAF
        img[m + 8:m + 12] = (base // 512).to_bytes(4, "little")
        img[m + 12:m + 16] = (len(vol) // 512).to_bytes(4, "little")
        img[510:512] = b"\x55\xaa"
    elif wrap == "gpt":
        base = 64 * 512
        img = bytearray(base + len(vol))
        img[base:base + len(vol)] = vol
        m = 446
        img[m + 4] = 0xEE
        img[510:512] = b"\x55\xaa"
        g = bytearray(512)
        g[0:8] = b"EFI PART"
        g[72:80] = (2).to_bytes(8, "little")
        g[80:84] = (128).to_bytes(4, "little")
        g[84:88] = (128).to_bytes(4, "little")
        img[512:1024] = g
        e = bytearray(128)
        e[0:16] = bytes.fromhex("005346480000aa11aa1100306543ecac")
        e[32:40] = (base // 512).to_bytes(8, "little")
        e[40:48] = ((base + len(vol)) // 512 - 1).to_bytes(8, "little")
        img[1024:1152] = e
    elif wrap == "apm":
        base = 64 * 512
        img = bytearray(base + len(vol))
        img[base:base + len(vol)] = vol
        img[0:2] = b"ER"
        img[2:4] = (512).to_bytes(2, "big")
        pm = 512
        img[pm:pm + 2] = b"PM"
        img[pm + 4:pm + 8] = (1).to_bytes(4, "big")
        img[pm + 8:pm + 12] = (base // 512).to_bytes(4, "big")
        img[pm + 12:pm + 16] = (len(vol) // 512).to_bytes(4, "big")
        img[pm + 48:pm + 57] = b"Apple_HFS"
    else:
        raise ValueError(wrap)
    with open(path, "wb") as f:
        f.write(img)

write_image(f"{tmp}/hf-bare.img", volume())
write_image(f"{tmp}/hf-mbr.img", volume(), "mbr")
write_image(f"{tmp}/hf-gpt.img", volume(), "gpt")
write_image(f"{tmp}/hf-apm.img", volume(), "apm")
write_image(f"{tmp}/hf-utf8.img", volume("Mac Drive"))
write_image(f"{tmp}/hf-journal.img", volume("JRNL", attrs=0x2100,
            journal={"flags": 1, "start": 0x400, "end": 0x400}))
write_image(f"{tmp}/hf-needinit.img", volume("INIT", attrs=0x2100,
            journal={"flags": 5}))
write_image(f"{tmp}/hf-pending.img", volume("PEND", attrs=0x2100,
            journal={"flags": 1, "start": 0x100, "end": 0x800}))
write_image(f"{tmp}/hf-notunmounted.img", volume("DIRTY", attrs=0x2000,
            journal={"flags": 1, "start": 0x100, "end": 0x100}))
write_image(f"{tmp}/hf-inconsistent.img", volume("BAD", attrs=0x100 | (1 << 11)))
write_image(f"{tmp}/hf-full.img", volume("IPOD", fillers=328))
PY

[ "$("$tool" get "$tmp/hf-bare.img")" = "IPOD" ] || fail "hfs initial get"
[ "$("$tool" set "Magic Mac" "$tmp/hf-bare.img")" = "Magic Mac" ] || fail "hfs set output"
[ "$("$tool" get "$tmp/hf-bare.img")" = "Magic Mac" ] || fail "hfs set get"
[ "$("$tool" name "Ryan's iPod Classic" "$tmp/hf-bare.img")" = "Ryan's iPod Classic" ] || fail "hfs name keeps full case"
[ "$("$tool" get "$tmp/hf-bare.img")" = "Ryan's iPod Classic" ] || fail "hfs name get"
[ "$("$tool" set "  My/iPod:Test  " "$tmp/hf-bare.img")" = "My iPod Test" ] || fail "hfs sanitize set"
[ "$("$tool" get "$tmp/hf-bare.img")" = "My iPod Test" ] || fail "hfs sanitize get"

# UTF-16 labels (2- and 4-byte UTF-8 input).
[ "$("$tool" set "Café ☕" "$tmp/hf-utf8.img")" = "Café ☕" ] || fail "hfs UTF-8 set"
[ "$("$tool" get "$tmp/hf-utf8.img")" = "Café ☕" ] || fail "hfs UTF-8 get"

# Growth to the 255-unit limit, shrink, and refusal past 255.
long=$(python3 -c 'print("A" * 255)')
too_long=$(python3 -c 'print("B" * 256)')
[ "$("$tool" set "$long" "$tmp/hf-utf8.img")" = "$long" ] || fail "hfs 255-char set"
[ "$("$tool" get "$tmp/hf-utf8.img")" = "$long" ] || fail "hfs 255-char get"
if "$tool" set "$too_long" "$tmp/hf-utf8.img" >/dev/null 2>&1; then fail "hfs accepted 256-char label"; fi
[ "$("$tool" get "$tmp/hf-utf8.img")" = "$long" ] || fail "hfs label changed after 256-char refusal"
[ "$("$tool" set "Short" "$tmp/hf-utf8.img")" = "Short" ] || fail "hfs shrink"
[ "$("$tool" get "$tmp/hf-utf8.img")" = "Short" ] || fail "hfs shrink get"

# The root record lives in one leaf node; verify both key and thread bytes.
python3 - "$tmp/hf-bare.img" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
leaf = (10 + 1) * 4096
name = "My iPod Test".encode("utf-16-be")
assert name in d[leaf:leaf + 4096], "new UTF-16 name missing from catalog leaf"
assert d[1024 + 2:1024 + 4] == (4).to_bytes(2, "big")
PY

# MBR, GPT and APM carriers.
for kind in mbr gpt apm; do
    [ "$("$tool" get "$tmp/hf-$kind.img")" = "IPOD" ] || fail "hfs $kind get"
    want="HFS $kind"
    [ "$("$tool" set "$want" "$tmp/hf-$kind.img")" = "$want" ] || fail "hfs $kind set"
    [ "$("$tool" get "$tmp/hf-$kind.img")" = "$want" ] || fail "hfs $kind set get"
done

# Journaled clean and needInit volumes are writable; pending, mounted/dirty,
# inconsistent and not-unmounted volumes are refused without changes.
[ "$("$tool" set "Journal OK" "$tmp/hf-journal.img")" = "Journal OK" ] || fail "hfs clean journal set"
[ "$("$tool" get "$tmp/hf-journal.img")" = "Journal OK" ] || fail "hfs clean journal get"
[ "$("$tool" set "Need Init OK" "$tmp/hf-needinit.img")" = "Need Init OK" ] || fail "hfs needInit set"
[ "$("$tool" get "$tmp/hf-needinit.img")" = "Need Init OK" ] || fail "hfs needInit get"
if "$tool" set "Should Fail" "$tmp/hf-pending.img" >/dev/null 2>&1; then fail "hfs pending journal accepted"; fi
[ "$("$tool" get "$tmp/hf-pending.img")" = "PEND" ] || fail "hfs pending journal changed"
if "$tool" set "Should Fail" "$tmp/hf-notunmounted.img" >/dev/null 2>&1; then fail "hfs mounted/dirty volume accepted"; fi
[ "$("$tool" get "$tmp/hf-notunmounted.img")" = "DIRTY" ] || fail "hfs dirty volume changed"
if "$tool" set "Should Fail" "$tmp/hf-inconsistent.img" >/dev/null 2>&1; then fail "hfs inconsistent volume accepted"; fi
[ "$("$tool" get "$tmp/hf-inconsistent.img")" = "BAD" ] || fail "hfs inconsistent volume changed"

# No room in the leaf node: same-length label works, growth is refused cleanly.
if "$tool" set "THIS LABEL IS TOO LONG" "$tmp/hf-full.img" >/dev/null 2>&1; then fail "hfs full node accepted growth"; fi
[ "$("$tool" get "$tmp/hf-full.img")" = "IPOD" ] || fail "hfs full node changed on refusal"
[ "$("$tool" set "TEST" "$tmp/hf-full.img")" = "TEST" ] || fail "hfs full node same-size set"
[ "$("$tool" get "$tmp/hf-full.img")" = "TEST" ] || fail "hfs full node same-size get"
echo "fatlabel tests passed"
