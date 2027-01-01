#!/bin/sh
# test-library-windows: player songs merge into Windows-style and podcast-order
# iTunesDBs (as left by iTunes for Windows and libgpod), and a database the
# merge cannot read fails safely: the file is left byte-for-byte, the done mark
# is dropped so the watcher retries, db.stamp is not rewritten and the vault
# keeps every original.
#
# Usage: sh firmware/poc/tests/test-library-windows.sh
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../podium-library.c"
signer="$here/../sign-db.py"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/podium-library" "$src" || fail "build failed"

mkdir -p "$tmp/disk/iPod_Control/iTunes" "$tmp/disk/iPod_Control/Device" \
         "$tmp/disk/iPod_Control/Music/F00" "$tmp/disk/Music/YTMusic" "$tmp/views"

GUID="000A2700137F2820"
cat > "$tmp/disk/iPod_Control/Device/SysInfo" <<EOF
FirewireGuid: 0x$GUID
EOF

cat > "$tmp/dbtool.py" <<'PY'
import importlib.util, math, os, shutil, struct, subprocess, sys, wave

def make_wav(path, hz):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
        w.writeframes(b"".join(
            struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
            for i in range(4410)))

def mhod_str(kind, text):
    u = text.encode("utf-16le")
    n = 0x28 + len(u)
    h = bytearray(n)
    h[:4] = b"mhod"
    struct.pack_into("<III", h, 4, 0x18, n, kind)
    struct.pack_into("<IIII", h, 0x18, 1, len(u), 1, 0)
    h[0x28:] = u
    return bytes(h)

def mhod_pos(pos):
    h = bytearray(0x2c)
    h[:4] = b"mhod"
    struct.pack_into("<III", h, 4, 0x18, len(h), 100)
    struct.pack_into("<I", h, 0x18, pos)
    return bytes(h)

def mhod_raw(kind, payload):
    n = 0x18 + len(payload)
    h = bytearray(n)
    h[:4] = b"mhod"
    struct.pack_into("<III", h, 4, 0x18, n, kind)
    h[0x18:] = payload
    return bytes(h)

def mhit(tid, dbid, title, artist, album, loc, playcount, lastplayed, rating, bookmark, media=1):
    hdr = bytearray(0x270)
    hdr[:4] = b"mhit"
    mhods = b"".join([
        mhod_str(1, title), mhod_str(2, loc), mhod_str(3, album),
        mhod_str(4, artist), mhod_str(6, "AAC audio file"),
    ])
    struct.pack_into("<IIII", hdr, 4, 0x270, 0x270 + len(mhods), 5, tid)
    struct.pack_into("<I", hdr, 0x14, 1)
    hdr[0x18:0x1c] = b" A4M"
    hdr[0x1f] = rating
    struct.pack_into("<I", hdr, 0x50, playcount)
    struct.pack_into("<I", hdr, 0x54, playcount)
    struct.pack_into("<I", hdr, 0x58, lastplayed)
    struct.pack_into("<I", hdr, 0x6c, bookmark)
    struct.pack_into("<Q", hdr, 0x70, dbid)
    struct.pack_into("<I", hdr, 0xd0, media)
    struct.pack_into("<I", hdr, 0x104, 0x777)
    return bytes(hdr) + mhods

def mhip(gid, tid, pos):
    m = mhod_pos(pos)
    h = bytearray(0x4c)
    h[:4] = b"mhip"
    struct.pack_into("<III", h, 4, 0x4c, 0x4c + len(m), 1)
    struct.pack_into("<II", h, 0x14, gid, tid)
    return bytes(h) + m

def mhyp(name, pid, is_master, items, extra_mhods=b"", n_extra_mhods=0):
    mhods = mhod_str(1, name) + extra_mhods
    mhips = b"".join(mhip(gid, tid, idx + 1) for idx, (gid, tid) in enumerate(items))
    h = bytearray(0x6c)
    h[:4] = b"mhyp"
    struct.pack_into("<IIII", h, 4, 0x6c, 0x6c + len(mhods) + len(mhips),
                     1 + n_extra_mhods, len(items))
    h[0x14] = 1 if is_master else 0
    struct.pack_into("<Q", h, 0x1c, pid)
    return bytes(h) + mhods + mhips

def mhsd(ds_type, body):
    h = bytearray(0x60)
    h[:4] = b"mhsd"
    struct.pack_into("<III", h, 4, 0x60, 0x60 + len(body), ds_type)
    return bytes(h) + body

def lst(tag, count, body):
    h = bytearray(0x5c)
    h[:4] = tag
    struct.pack_into("<II", h, 4, 0x5c, count)
    return bytes(h) + body

GENIUS = bytes.fromhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")

def finder_sections(tracks_spec):
    mhits = b"".join(mhit(*sp) for sp in tracks_spec)
    n = len(tracks_spec)
    sort_52 = mhod_raw(52, struct.pack("<II", 3, n) + struct.pack(f"<{n}I", *range(n)))
    jump_53 = mhod_raw(53, struct.pack("<II", 3, 1) + b"\x41\0\0\0\0\0\0\0\0\0\0\0")
    master_items = [(5001 + i, sp[0]) for i, sp in enumerate(tracks_spec)]
    user_pl = mhyp("Road Trip", 0x3000000000000001, False, [(6001, tracks_spec[0][0])])
    smart_prefs = mhod_raw(50, b"\x01\x01\x00\x00" + b"\xaa" * 20)
    smart_rules = mhod_raw(51, b"SLst" + struct.pack(">I", 0) + b"\x55" * 16)
    smart_pl = mhyp("Top Rated", 0x3000000000000002, False, [(7001, tracks_spec[-1][0])],
                    extra_mhods=smart_prefs + smart_rules, n_extra_mhods=2)
    master = mhyp("Ryan's Classic", 0x2000000000000001, True, master_items,
                  extra_mhods=sort_52 + jump_53, n_extra_mhods=2)
    return {
        1: lst(b"mhlt", n, mhits),
        2: lst(b"mhlp", 3, master + user_pl + smart_pl),
        3: lst(b"mhlp", 2, master + user_pl),
        4: lst(b"mhla", 0, b""),
        5: lst(b"mhlp", 0, b""),
    }

def write_db(path, signer, kind, tracks_spec, db_id):
    parts = finder_sections(tracks_spec)
    if kind == "finder":
        hdr_len, ver, plat = 0xf4, 0x75, 1
        bodies = parts
        order = [4, 1, 3, 2, 5]
    elif kind in ("windows", "badwindows"):
        hdr_len, ver, plat = 0xbc, 0x30, 2
        bodies = {
            4: parts[4], 1: parts[1], 3: parts[3], 2: parts[2],
            8: lst(b"mhli", 0, b""), 6: lst(b"mhlt", 0, b""), 10: lst(b"mhlt", 0, b""),
            5: parts[5], 9: GENIUS,
        }
        order = [4, 1, 3, 2, 8, 6, 10, 5, 9]
    elif kind == "type3":
        hdr_len, ver, plat = 0xf4, 0x75, 1
        bodies = {4: parts[4], 1: parts[1], 3: parts[3], 5: parts[5]}
        order = [4, 1, 3, 5]
    else:
        raise SystemExit("unknown kind " + kind)
    body = b"".join(mhsd(ty, bodies[ty]) for ty in order)
    h = bytearray(hdr_len)
    h[:4] = b"mhbd"
    struct.pack_into("<IIIII", h, 4, hdr_len, hdr_len + len(body), 1, ver, len(order))
    struct.pack_into("<Q", h, 0x18, db_id)
    h[0x20] = plat
    data = bytearray(bytes(h) + body)
    if kind == "badwindows":
        # A valid structure whose track list cannot be read (corrupt mhit tag).
        at = bytes(data).find(b"mhit")
        assert at > 0
        data[at:at + 4] = b"XXXX"
        open(path, "wb").write(bytes(data))
        return
    open(path, "wb").write(bytes(data))
    subprocess.check_call([sys.executable, signer, path], stdout=subprocess.DEVNULL)

def verify_hash58(db_path, signer, guid_hex):
    b = open(db_path, "rb").read()
    spec = importlib.util.spec_from_file_location("sign_db", signer)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    key60 = mod.generate_key(mod.guid_bytes(guid_hex))
    assert b[0x30:0x32] == b"\x01\x00", "hashing_scheme != 1"
    assert b[0x58:0x6c] == mod.digest_for(b, key60), "hash58 mismatch vs sign-db.py"
    return b

def parse_sections(b):
    hdr = struct.unpack_from("<I", b, 4)[0]
    tot = struct.unpack_from("<I", b, 8)[0]
    cnt = struct.unpack_from("<I", b, 0x14)[0]
    assert tot == len(b), f"mhbd total mismatch {tot} != {len(b)}"
    secs = []
    o = hdr
    for _ in range(cnt):
        assert b[o:o + 4] == b"mhsd"
        sh, st, stype = struct.unpack_from("<III", b, o + 4)
        secs.append((stype, b[o + sh:o + st]))
        o += st
    assert o == len(b)
    return hdr, struct.unpack_from("<I", b, 0x10)[0], struct.unpack_from("<Q", b, 0x18)[0], secs

def parse_mhlt(body):
    assert body[:4] == b"mhlt"
    lh, cnt = struct.unpack_from("<II", body, 4)
    o = lh
    tracks = []
    for _ in range(cnt):
        assert body[o:o + 4] == b"mhit"
        mh, mt, nm, tid = struct.unpack_from("<IIII", body, o + 4)
        raw = body[o:o + mt]
        strings = {}
        ho = o + mh
        for _ in range(nm):
            hh, ht, kind = struct.unpack_from("<III", body, ho + 4)
            if kind in (1, 2, 3, 4, 5, 6):
                blen = struct.unpack_from("<I", body, ho + 0x1c)[0]
                strings[kind] = body[ho + 0x28:ho + 0x28 + blen].decode("utf-16le")
            ho += ht
        tracks.append(dict(tid=tid, strings=strings, raw=raw))
        o += mt
    assert o == len(body)
    return tracks

def parse_mhlp(body):
    assert body[:4] == b"mhlp"
    lh, cnt = struct.unpack_from("<II", body, 4)
    o = lh
    pls = []
    for _ in range(cnt):
        assert body[o:o + 4] == b"mhyp"
        ph, pt, nm, ni = struct.unpack_from("<IIII", body, o + 4)
        is_master = body[o + 0x14]
        raw = body[o:o + pt]
        ho = o + ph
        for _ in range(nm):
            hh, ht = struct.unpack_from("<II", body, ho + 4)
            ho += ht
        items = []
        io = ho
        for _ in range(ni):
            ih, it = struct.unpack_from("<II", body, io + 4)
            gid, tid = struct.unpack_from("<II", body, io + 0x14)
            items.append((gid, tid))
            io += it
        assert io == o + pt
        pls.append(dict(is_master=is_master, items=items, raw=raw))
        o += pt
    assert o == len(body)
    return pls

def verify_merge(orig_path, merged_path, signer, guid_hex, expected_added, order):
    orig = open(orig_path, "rb").read()
    merged = verify_hash58(merged_path, signer, guid_hex)
    oh, ov, oid, osecs = parse_sections(orig)
    mh, mv, mid, msecs = parse_sections(merged)
    assert (oh, ov, oid) == (mh, mv, mid), "mhbd header fields changed"
    assert orig[0x20] == merged[0x20], "platform byte changed"
    assert [s[0] for s in osecs] == order, f"original order {[s[0] for s in osecs]} != {order}"
    assert [s[0] for s in msecs] == order, f"merged order {[s[0] for s in msecs]} != {order}"
    omap, mmap = dict(osecs), dict(msecs)
    for ty in omap:
        if ty in (1, 2, 3):
            continue
        assert omap[ty] == mmap[ty], f"mhsd({ty}) changed"
    otracks = parse_mhlt(omap[1])
    mtracks = parse_mhlt(mmap[1])
    assert len(mtracks) == len(otracks) + len(expected_added), \
        f"expected {len(otracks) + len(expected_added)} tracks, got {len(mtracks)}"
    for i in range(len(otracks)):
        assert mtracks[i]["raw"] == otracks[i]["raw"], f"computer track {i} altered"
    for t in mtracks:
        assert struct.unpack_from("<I", t["raw"], 4)[0] >= 0x270, "short track record"
    tids = [t["tid"] for t in mtracks]
    assert len(set(tids)) == len(tids), f"duplicate track ids: {tids}"
    added = {t["strings"][2]: t for t in mtracks[len(otracks):]}
    assert set(added) == set(expected_added), f"got {set(added)}, want {set(expected_added)}"
    for ds in (2, 3):
        if ds not in omap:
            continue
        opls, mpls = parse_mhlp(omap[ds]), parse_mhlp(mmap[ds])
        assert len(mpls) == len(opls)
        for op, mp in zip(opls, mpls):
            if op["is_master"]:
                assert [tid for _, tid in mp["items"]] == tids, f"master in mhsd({ds}) wrong"
                gids = [g for g, _ in mp["items"]]
                assert len(set(gids)) == len(gids), f"duplicate mhip ids in mhsd({ds})"
            else:
                assert mp["raw"] == op["raw"], f"playlist altered in mhsd({ds})"
    return added

def finder_tracks(extra):
    tracks = [
        (200, 0x2000000000000010, "Finder Song One", "Artist A", "Album A",
         ":iPod_Control:Music:F00:ABCD.m4a", 7, 3800000000, 80, 15000),
        (205, 0x2000000000000025, "Finder Song Two", "Artist B", "Album B",
         ":iPod_Control:Music:F01:EFGH.m4a", 3, 3800000010, 100, 0),
    ]
    if extra:
        tracks.append((220, 0x2000000000000040, "Mac Added Song", "Artist D", "Album D",
                       ":iPod_Control:Music:F02:IJKL.m4a", 1, 3800000100, 40, 0))
    return tracks

if __name__ == "__main__":
    cmd = sys.argv[1]
    root, signer, guid_hex = sys.argv[2], sys.argv[3], sys.argv[4]
    db = os.path.join(root, "disk", "iPod_Control", "iTunes", "iTunesDB")
    if cmd == "seed":
        make_wav(os.path.join(root, "disk", "Music", "YTMusic", "New Song.wav"), 440)
        make_wav(os.path.join(root, "disk", "Music", "YTMusic", "Second Song.wav"), 660)
    elif cmd == "write":
        kind, extra, db_id = sys.argv[5], int(sys.argv[6]), int(sys.argv[7], 0)
        write_db(db, signer, kind, finder_tracks(extra), db_id)
        shutil.copyfile(db, os.path.join(root, "orig.db"))
    elif cmd == "verify":
        extra = int(sys.argv[5])
        order = [int(x) for x in sys.argv[6].split(",")]
        expected = [":Music:YTMusic:New Song.wav", ":Music:YTMusic:Second Song.wav"]
        added = verify_merge(os.path.join(root, "orig.db"), db, signer, guid_hex, expected, order)
        if extra:
            assert ":Mac Added Song" not in str(added)
    elif cmd == "verify_only":
        total = int(sys.argv[5])
        b = verify_hash58(db, signer, guid_hex)
        _, _, _, secs = parse_sections(b)
        mtracks = parse_mhlt(dict(secs)[1])
        assert len(mtracks) == total, f"expected {total} tracks, got {len(mtracks)}"
        locs = [t["strings"][2] for t in mtracks]
        assert len(locs) == len(set(locs)), f"duplicate locations: {locs}"
PY

db="$tmp/disk/iPod_Control/iTunes/iTunesDB"
vault="$tmp/disk/.iridium-originals"
run_lib() {
    "$tmp/podium-library" --guid "$GUID" --views "$tmp/views" \
        "$tmp/disk" "$tmp/manifest" \
        "$tmp/disk/Music" "$tmp/disk/Audiobooks" "$tmp/disk/iPod_Control/Music"
}

python3 "$tmp/dbtool.py" seed "$tmp" "$signer" "$GUID"

# 1. Windows-style database: 9 sections [4,1,3,2,8,6,10,5,9], 0xbc header,
#    version 0x30, platform 2. The two player downloads are merged into mhsd(1)
#    and the master playlists in mhsd(2) and mhsd(3); every other section and
#    every Windows-only section stays byte-for-byte.
python3 "$tmp/dbtool.py" write "$tmp" "$signer" "$GUID" windows 0 0x1122334455667788
run_lib > "$tmp/win1.txt" || fail "Windows-layout merge failed: $(cat "$tmp/win1.txt")"
grep -q "merged 2 track(s) into native iTunesDB" "$tmp/win1.txt" \
    || fail "Windows-layout merge count wrong: $(cat "$tmp/win1.txt")"
python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" 0 "4,1,3,2,8,6,10,5,9"
[ -f "$vault/Music/YTMusic/New Song.wav" ] || fail "download not vaulted"
[ -f "$vault/Music/YTMusic/Second Song.wav" ] || fail "second download not vaulted"

# Idempotent pass: same Windows database, no rewrite, no duplicates.
cp "$db" "$tmp/win1.db"
rm -f "$tmp/manifest.sig"
run_lib > "$tmp/win1b.txt" || fail "Windows idempotent pass failed"
grep -q "preserved native iTunesDB" "$tmp/win1b.txt" || fail "Windows pass did not preserve: $(cat "$tmp/win1b.txt")"
cmp -s "$db" "$tmp/win1.db" || fail "idempotent Windows pass changed iTunesDB"
python3 "$tmp/dbtool.py" verify_only "$tmp" "$signer" "$GUID" 4

# 2. Next Windows sync: a Mac-added track appears and the sync deletes the
#    working copies; both downloads are restored and merged once again.
python3 "$tmp/dbtool.py" write "$tmp" "$signer" "$GUID" windows 1 0x1122334455667789
rm -rf "$tmp/disk/Music/YTMusic"
run_lib > "$tmp/win2.txt" || fail "second Windows sync failed: $(cat "$tmp/win2.txt")"
grep -q "merged 2 track(s) into native iTunesDB" "$tmp/win2.txt" \
    || fail "second Windows sync count wrong: $(cat "$tmp/win2.txt")"
[ -f "$tmp/disk/Music/YTMusic/New Song.wav" ] || fail "download not restored after Windows sync"
python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" 1 "4,1,3,2,8,6,10,5,9"

# 3. Podcast-order database with only mhsd(3) (no mhsd(2)): libgpod and the
#    Classic firmware read dataset 3 first, so the merge must use it.
python3 "$tmp/dbtool.py" write "$tmp" "$signer" "$GUID" type3 0 0x1122334455667790
rm -rf "$tmp/disk/Music/YTMusic"
run_lib > "$tmp/type3.txt" || fail "type-3-only merge failed: $(cat "$tmp/type3.txt")"
grep -q "merged 2 track(s) into native iTunesDB" "$tmp/type3.txt" \
    || fail "type-3-only merge count wrong: $(cat "$tmp/type3.txt")"
python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" 0 "4,1,3,5"

# 4. A database whose track list cannot be read, after a sync removed the
#    working copies: the merge must fail (exit 1), say why, leave the database
#    byte-for-byte, drop the done mark for a retry, keep db.stamp unchanged and
#    keep every vault original.
python3 "$tmp/dbtool.py" write "$tmp" "$signer" "$GUID" badwindows 0 0x1122334455667791
rm -rf "$tmp/disk/Music/YTMusic"
cp "$db" "$tmp/bad_before.db"
cp "$vault/db.stamp" "$tmp/stamp.before"
rc=0
run_lib > "$tmp/bad.txt" 2> "$tmp/bad.err" || rc=$?
[ "$rc" -eq 1 ] || fail "unreadable database run returned $rc, not 1"
grep -q "cannot merge into this native iTunesDB layout; 2 player song(s) wait" "$tmp/bad.err" \
    || fail "unreadable database did not explain: $(cat "$tmp/bad.err")"
cmp -s "$db" "$tmp/bad_before.db" || fail "unreadable database was changed"
[ ! -f "$tmp/manifest.sig" ] || fail "done mark stayed after failed merge"
cmp -s "$vault/db.stamp" "$tmp/stamp.before" || fail "db.stamp was rewritten by a failed merge"
[ -f "$vault/Music/YTMusic/New Song.wav" ] || fail "vault original lost after failed merge"
[ -f "$vault/Music/YTMusic/Second Song.wav" ] || fail "second vault original lost after failed merge"
[ -f "$tmp/disk/Music/YTMusic/New Song.wav" ] || fail "restored working copy missing after failed merge"

# 5. The retry succeeds once the computer's database is readable again.
python3 "$tmp/dbtool.py" write "$tmp" "$signer" "$GUID" windows 0 0x1122334455667792
rm -rf "$tmp/disk/Music/YTMusic"
run_lib > "$tmp/retry.txt" || fail "retry merge failed: $(cat "$tmp/retry.txt")"
grep -q "merged 2 track(s) into native iTunesDB" "$tmp/retry.txt" \
    || fail "retry merge count wrong: $(cat "$tmp/retry.txt")"
python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" 0 "4,1,3,2,8,6,10,5,9"
python3 "$tmp/dbtool.py" verify_only "$tmp" "$signer" "$GUID" 4

echo "test-library-windows: ok"
