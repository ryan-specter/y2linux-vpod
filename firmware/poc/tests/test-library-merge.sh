#!/bin/sh
# test-library-merge: verify player-downloaded songs survive repeated Finder
# syncs via the hidden vault + working-copy architecture.
#
# Scenarios tested:
#   0. Fresh non-native build vaults player-downloaded originals (Music/YTMusic)
#      into .iridium-originals/ and writes db.stamp so even Sync 1 cannot lose
#      them. Songs that came from a computer (Audiobooks/, plain /Music/) are
#      NOT vaulted.
#   1. Three consecutive Finder syncs (each writing a new 0xf4/0x75 iTunesDB
#      with updated tracks/play counts/playlists/smart playlists AND deleting
#      the working copies on disk, including removing Music/YTMusic/):
#      - Every player-downloaded song is restored from the vault and merged
#        once into mhsd(1), mhsd(2) master, and mhsd(3) master.
#      - Every Finder track (play counts, last played, rating, bookmark, album
#        link, dbid, mhods), user playlist, smart playlist (mhod 50/51),
#        mhsd(4), and mhsd(5) survives byte-for-byte intact.
#      - Stale mhod 52/53 sort/jump records on the modified master playlist are
#        dropped.
#      - Orphans in iPod_Control/Music/ and case-insensitive duplicates of
#        Finder tracks are NOT added.
#      - sign-db.py matches the stored hash58 byte-for-byte after every sync.
#      - Idempotent re-run leaves iTunesDB byte-identical with zero duplicates.
#   2. Owner deletion (working copy removed while iTunesDB matches db.stamp):
#      - Vault original is deleted and the track is pruned from iTunesDB.
#      - A fourth Finder sync does NOT bring the deleted song back.
#   3. Low free space (PODIUM_LIBRARY_MAX_FREE_BYTES=1024):
#      - New download is moved into the vault, NOT copied back, NOT listed in
#        iTunesDB, and stderr states why clearly.
#      - A subsequent run with normal free space restores and merges it.
#   4. Without a GUID (no --guid, no SysInfo), a native DB is left untouched.
#
# Usage: sh firmware/poc/tests/test-library-merge.sh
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

mkdir -p "$tmp/disk/iPod_Control/iTunes" \
         "$tmp/disk/iPod_Control/Device" \
         "$tmp/disk/iPod_Control/Music/F00" \
         "$tmp/disk/Music/YTMusic" \
         "$tmp/disk/Audiobooks" \
         "$tmp/views"

GUID="000A2700137F2820"
cat > "$tmp/disk/iPod_Control/Device/SysInfo" <<EOF
FirewireGuid: 0x$GUID
EOF

# Shared Python fixture helper to generate audio files and Finder iTunesDBs.
cat > "$tmp/dbtool.py" <<'PY'
import importlib.util, math, os, shutil, struct, subprocess, sys, wave

def make_wav(path, hz):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(44100)
        w.writeframes(b"".join(
            struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
            for i in range(4410)
        ))

def make_mp4(path, title, artist, album, genre, year, duration_ms=12000, rate=44100):
    def box(kind, body):
        return struct.pack(">I", 8 + len(body)) + kind + body
    def ilst_text(kind, text):
        return box(kind, box(b"data", struct.pack(">II", 1, 0) + text.encode("utf-8")))
    mvhd_body = bytearray(100)
    struct.pack_into(">I", mvhd_body, 12, 1000)
    struct.pack_into(">I", mvhd_body, 16, duration_ms)
    mp4a_body = bytearray(28)
    struct.pack_into(">H", mp4a_body, 24, rate)
    stsd = box(b"stsd", struct.pack(">II", 0, 1) + box(b"mp4a", bytes(mp4a_body)))
    trak = box(b"trak", box(b"mdia", box(b"minf", box(b"stbl", stsd))))
    ilst = box(b"ilst",
               ilst_text(b"\xa9nam", title) +
               ilst_text(b"\xa9ART", artist) +
               ilst_text(b"\xa9alb", album) +
               ilst_text(b"\xa9gen", genre) +
               ilst_text(b"\xa9day", str(year)))
    moov = box(b"moov", box(b"mvhd", bytes(mvhd_body)) + trak + box(b"udta", box(b"meta", b"\0\0\0\0" + ilst)))
    ftyp = box(b"ftyp", b"M4A \0\0\0\0M4A isom")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(ftyp + moov + box(b"mdat", b"\0" * 64))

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
    hdr = bytearray(0x270)                      # the length Finder writes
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

def write_finder_db(db_path, signer, tracks_spec, db_id=0x1122334455667788):
    mhits = b"".join(mhit(*sp) for sp in tracks_spec)
    mhsd4 = mhsd(4, lst(b"mhla", 0, b""))
    mhsd1 = mhsd(1, lst(b"mhlt", len(tracks_spec), mhits))
    n = len(tracks_spec)
    sort_52 = mhod_raw(52, struct.pack("<II", 3, n) + struct.pack(f"<{n}I", *range(n)))
    jump_53 = mhod_raw(53, struct.pack("<II", 3, 1) + b"\x41\0\0\0\0\0\0\0\0\0\0\0")
    master_items = [(5001 + i, sp[0]) for i, sp in enumerate(tracks_spec)]
    user_pl = mhyp("Road Trip", 0x3000000000000001, False, [(6001, tracks_spec[0][0]), (6002, tracks_spec[2][0])])
    smart_prefs = mhod_raw(50, b"\x01\x01\x00\x00" + b"\xaa" * 20)
    smart_rules = mhod_raw(51, b"SLst" + struct.pack(">I", 0) + b"\x55" * 16)
    smart_pl = mhyp("Top Rated", 0x3000000000000002, False, [(7001, tracks_spec[1][0])],
                    extra_mhods=smart_prefs + smart_rules, n_extra_mhods=2)
    mhsd3 = mhsd(3, lst(b"mhlp", 2,
                        mhyp("Ryan's Classic", 0x2000000000000001, True, master_items,
                             extra_mhods=sort_52 + jump_53, n_extra_mhods=2) + user_pl))
    mhsd2 = mhsd(2, lst(b"mhlp", 3,
                        mhyp("Ryan's Classic", 0x2000000000000001, True, master_items,
                             extra_mhods=sort_52 + jump_53, n_extra_mhods=2) + user_pl + smart_pl))
    mhsd5 = mhsd(5, lst(b"mhlp", 0, b""))
    body = mhsd4 + mhsd1 + mhsd3 + mhsd2 + mhsd5
    hdr = bytearray(0xf4)
    hdr[:4] = b"mhbd"
    struct.pack_into("<IIIII", hdr, 4, 0xf4, 0xf4 + len(body), 1, 0x75, 5)
    struct.pack_into("<Q", hdr, 0x18, db_id)
    open(db_path, "wb").write(bytes(hdr) + body)
    subprocess.check_call([sys.executable, signer, db_path], stdout=subprocess.DEVNULL)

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
        assert b[o:o+4] == b"mhsd"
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
        assert body[o:o+4] == b"mhit"
        mh, mt, nm, tid = struct.unpack_from("<IIII", body, o + 4)
        raw = body[o:o+mt]
        dbid = struct.unpack_from("<Q", body, o + 0x70)[0]
        media = struct.unpack_from("<I", body, o + 0xd0)[0]
        strings = {}
        ho = o + mh
        for _ in range(nm):
            assert body[ho:ho+4] == b"mhod"
            hh, ht, kind = struct.unpack_from("<III", body, ho + 4)
            if kind in (1, 2, 3, 4, 5, 6):
                blen = struct.unpack_from("<I", body, ho + 0x1c)[0]
                strings[kind] = body[ho + 0x28:ho + 0x28 + blen].decode("utf-16le")
            ho += ht
        tracks.append(dict(tid=tid, dbid=dbid, media=media, strings=strings, raw=raw))
        o += mt
    assert o == len(body)
    return tracks

def parse_mhlp(body):
    assert body[:4] == b"mhlp"
    lh, cnt = struct.unpack_from("<II", body, 4)
    o = lh
    pls = []
    for _ in range(cnt):
        assert body[o:o+4] == b"mhyp"
        ph, pt, nm, ni = struct.unpack_from("<IIII", body, o + 4)
        is_master = body[o + 0x14]
        raw = body[o:o+pt]
        mhod_kinds = []
        title = ""
        ho = o + ph
        for _ in range(nm):
            assert body[ho:ho+4] == b"mhod"
            hh, ht, kind = struct.unpack_from("<III", body, ho + 4)
            mhod_kinds.append(kind)
            if kind == 1:
                blen = struct.unpack_from("<I", body, ho + 0x1c)[0]
                title = body[ho + 0x28:ho + 0x28 + blen].decode("utf-16le")
            ho += ht
        items = []
        io = ho
        for _ in range(ni):
            assert body[io:io+4] == b"mhip"
            ih, it = struct.unpack_from("<II", body, io + 4)
            gid, tid = struct.unpack_from("<II", body, io + 0x14)
            items.append((gid, tid))
            io += it
        assert io == o + pt
        pls.append(dict(title=title, is_master=is_master, mhod_kinds=mhod_kinds, items=items, raw=raw))
        o += pt
    assert o == len(body)
    return pls

def verify_merge(orig_path, merged_path, signer, guid_hex, expected_added):
    orig = open(orig_path, "rb").read()
    merged = verify_hash58(merged_path, signer, guid_hex)
    oh, ov, oid, osecs = parse_sections(orig)
    mh, mv, mid, msecs = parse_sections(merged)
    assert (oh, ov, oid) == (mh, mv, mid), "mhbd header fields changed"
    assert [s[0] for s in osecs] == [s[0] for s in msecs] == [4, 1, 3, 2, 5]
    omap, mmap = dict(osecs), dict(msecs)
    assert omap[4] == mmap[4], "mhsd(4) changed"
    assert omap[5] == mmap[5], "mhsd(5) changed"
    otracks = parse_mhlt(omap[1])
    mtracks = parse_mhlt(mmap[1])
    assert len(mtracks) == len(otracks) + len(expected_added), (
        f"expected {len(otracks) + len(expected_added)} tracks, got {len(mtracks)}"
    )
    for i in range(len(otracks)):
        assert mtracks[i]["raw"] == otracks[i]["raw"], f"Finder track {i} altered"
    for t in mtracks:       # RepriseOS's Folder Sync refuses the whole file over one shorter record
        assert struct.unpack_from("<I", t["raw"], 4)[0] >= 0x270, f"short track record {t['strings'][2]}"
    tids = [t["tid"] for t in mtracks]
    dbids = [t["dbid"] for t in mtracks]
    assert len(set(tids)) == len(tids), f"duplicate track ids: {tids}"
    assert len(set(dbids)) == len(dbids), f"duplicate dbids: {dbids}"
    added = {t["strings"][2]: t for t in mtracks[len(otracks):]}
    assert set(added.keys()) == set(expected_added), f"got {set(added.keys())}, want {set(expected_added)}"
    for ds in (2, 3):
        opls, mpls = parse_mhlp(omap[ds]), parse_mhlp(mmap[ds])
        assert len(mpls) == len(opls)
        for op, mp in zip(opls, mpls):
            if op["is_master"]:
                assert mp["title"] == "Ryan's Classic"
                assert 52 not in mp["mhod_kinds"] and 53 not in mp["mhod_kinds"]
                assert [tid for _, tid in mp["items"]] == tids
                gids = [gid for gid, _ in mp["items"]]
                assert len(set(gids)) == len(gids)
            else:
                assert mp["raw"] == op["raw"], f"playlist {op['title']} altered in mhsd({ds})"
    return added

if __name__ == "__main__":
    cmd = sys.argv[1]
    root, signer, guid_hex = sys.argv[2], sys.argv[3], sys.argv[4]
    db_path = os.path.join(root, "disk", "iPod_Control", "iTunes", "iTunesDB")
    if cmd == "seed_media":
        make_mp4(os.path.join(root, "disk", "Music", "YTMusic", "Downloaded.m4a"),
                 "Midnight Signal", "Synth Crew", "Night Drive", "Electronic", 2026)
        make_wav(os.path.join(root, "disk", "Music", "YTMusic", "VoiceNote.wav"), 440)
        make_mp4(os.path.join(root, "disk", "Audiobooks", "Chapter1.m4a"),
                 "Chapter One", "Author X", "Book Y", "Audiobook", 2025)
        make_mp4(os.path.join(root, "disk", "Music", "YTMusic", "already.m4a"),
                 "Already Synced", "Artist C", "Album C", "Rock", 2020)
        make_wav(os.path.join(root, "disk", "iPod_Control", "Music", "F00", "orphan.wav"), 880)
    elif cmd == "finder_sync":
        phase = int(sys.argv[5])
        tracks = [
            (200, 0x2000000000000010, "Finder Song One", "Artist A", "Album A",
             ":iPod_Control:Music:F00:ABCD.m4a", 7 + phase, 3800000000 + phase, 80, 15000),
            (205, 0x2000000000000025, "Finder Song Two", "Artist B", "Album B",
             ":iPod_Control:Music:F01:EFGH.m4a", 3 + phase, 3800000010 + phase, 100, 0),
            (210, 0x2000000000000030, "Already Synced", "Artist C", "Album C",
             ":MUSIC:YTMUSIC:ALREADY.M4A", 12 + phase, 3800000020 + phase, 60, 4200),
        ]
        if phase >= 2:
            tracks.append((220, 0x2000000000000040, "Mac Added Song", "Artist D", "Album D",
                           ":iPod_Control:Music:F02:IJKL.m4a", 1, 3800000100 + phase, 40, 0))
        write_finder_db(db_path, signer, tracks, db_id=0x1122334455667788 + phase)
        shutil.copyfile(db_path, os.path.join(root, f"orig{phase}.db"))
        # Finder deletes both the DB entry AND the files on disk (even the folder).
        shutil.rmtree(os.path.join(root, "disk", "Music", "YTMusic"), ignore_errors=True)
        shutil.rmtree(os.path.join(root, "disk", "Audiobooks"), ignore_errors=True)
    elif cmd == "verify":
        phase = int(sys.argv[5])
        expected = sys.argv[6].split(",") if sys.argv[6] else []
        added = verify_merge(os.path.join(root, f"orig{phase}.db"), db_path, signer, guid_hex, expected)
        if ":Audiobooks:Chapter1.m4a" in added:
            assert added[":Audiobooks:Chapter1.m4a"]["media"] == 8
        if ":Music:YTMusic:Downloaded.m4a" in added:
            assert added[":Music:YTMusic:Downloaded.m4a"]["strings"][1] == "Midnight Signal"
    elif cmd == "verify_only":
        expected_total = int(sys.argv[5])
        must_have = set(sys.argv[6].split(",")) if sys.argv[6] else set()
        must_not = set(sys.argv[7].split(",")) if len(sys.argv) > 7 and sys.argv[7] else set()
        b = verify_hash58(db_path, signer, guid_hex)
        _, _, _, secs = parse_sections(b)
        mtracks = parse_mhlt(dict(secs)[1])
        assert len(mtracks) == expected_total, f"expected {expected_total} tracks, got {len(mtracks)}"
        locs = {t["strings"][2] for t in mtracks}
        assert must_have.issubset(locs), f"missing {must_have - locs}"
        assert not (must_not & locs), f"unexpected present {must_not & locs}"
    elif cmd == "make_wav":
        make_wav(sys.argv[5], 550)
    elif cmd == "shorten":
        # Cut the last track's header to the 0xf4 bytes our own builds wrote
        # until 2026-12-23, keep a copy, and sign the file again.
        b = bytearray(open(db_path, "rb").read())
        shutil.copyfile(db_path, os.path.join(root, "full.db"))
        at = bytes(b).rfind(b"mhit")
        cut = 0x270 - 0xf4
        sd = bytes(b).rfind(b"mhsd", 0, at)
        assert struct.unpack_from("<I", b, at + 4)[0] == 0x270
        for o, v in ((at + 4, 0xf4), (at + 8, struct.unpack_from("<I", b, at + 8)[0] - cut),
                     (sd + 8, struct.unpack_from("<I", b, sd + 8)[0] - cut), (8, len(b) - cut)):
            struct.pack_into("<I", b, o, v)
        del b[at + 0xf4:at + 0x270]
        open(db_path, "wb").write(bytes(b))
        subprocess.check_call([sys.executable, signer, db_path, "--guid=" + guid_hex], stdout=subprocess.DEVNULL)
    elif cmd == "same_as_full":
        b = verify_hash58(db_path, signer, guid_hex)
        full = open(os.path.join(root, "full.db"), "rb").read()
        assert b[0x6c:] == full[0x6c:], "the widened record differs from a full-length one"
PY

db="$tmp/disk/iPod_Control/iTunes/iTunesDB"
vault="$tmp/disk/.iridium-originals"

run_lib() {
    "$tmp/podium-library" --in-place "$@" \
        "$tmp/disk" "$tmp/manifest" \
        "$tmp/disk/Music" "$tmp/disk/Audiobooks" "$tmp/disk/iPod_Control/Music"
}

# 0. Seed downloads and run initial non-native build -> originals vaulted before Sync 1.
python3 "$tmp/dbtool.py" seed_media "$tmp" "$signer" "$GUID"
run_lib --views "$tmp/views" > "$tmp/out0.txt" || fail "initial build failed"
[ -f "$vault/Music/YTMusic/Downloaded.m4a" ] || fail "Downloaded.m4a not vaulted before Sync 1"
[ -f "$vault/Music/YTMusic/VoiceNote.wav" ] || fail "VoiceNote.wav not vaulted before Sync 1"
[ ! -e "$vault/Audiobooks/Chapter1.m4a" ] || fail "Audiobooks file was vaulted but is not a device download"
[ -f "$vault/db.stamp" ] || fail "db.stamp missing after initial build"

# 1. Three consecutive Finder syncs: each deletes BOTH DB entries AND working files.
ALL_PLAYER=":Music:YTMusic:Downloaded.m4a,:Music:YTMusic:VoiceNote.wav"
for phase in 1 2 3; do
    python3 "$tmp/dbtool.py" finder_sync "$tmp" "$signer" "$GUID" "$phase"
    [ ! -e "$tmp/disk/Music/YTMusic/Downloaded.m4a" ] || fail "fixture did not remove working copy in sync $phase"
    run_lib --views "$tmp/views" > "$tmp/sync${phase}.txt" || fail "sync $phase merge failed"
    grep -q "merged 2 track(s) into native iTunesDB" "$tmp/sync${phase}.txt" \
        || fail "sync $phase expected 2 merged tracks, got: $(cat "$tmp/sync${phase}.txt")"
    [ -f "$tmp/disk/Music/YTMusic/Downloaded.m4a" ] || fail "Downloaded.m4a not restored in sync $phase"
    [ -f "$tmp/disk/Music/YTMusic/VoiceNote.wav" ] || fail "VoiceNote.wav not restored in sync $phase"
    [ ! -e "$tmp/disk/Audiobooks/Chapter1.m4a" ] || fail "computer-added Audiobooks file came back in sync $phase"
    python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" "$phase" "$ALL_PLAYER"

    # Idempotency right after each sync: the next pass does not even look, and
    # one that has to look rewrites nothing and adds no duplicates.
    cp "$db" "$tmp/after${phase}.db"
    run_lib --views "$tmp/views" | grep -q "unchanged" || fail "an unchanged library was scanned in sync $phase"
    rm -f "$tmp/manifest.sig"
    run_lib --views "$tmp/views" > "$tmp/idem${phase}.txt" || fail "idempotent run $phase failed"
    grep -q "preserved native iTunesDB" "$tmp/idem${phase}.txt" \
        || fail "idempotent run $phase did not preserve DB: $(cat "$tmp/idem${phase}.txt")"
    cmp -s "$db" "$tmp/after${phase}.db" || fail "idempotent run $phase changed iTunesDB"
done

# Confirm view symlink created for restored download.
[ -n "$(find "$tmp/views/Artists/Synth Crew/Night Drive" -type l 2>/dev/null | head -n 1)" ] \
    || fail "restored download missing from --views"

# --refresh-views rebuilds an existing view even when the library signature is
# unchanged, and the rebuild clears stale links instead of adding duplicates.
mkdir -p "$tmp/views/Albums/Stale Album"
ln -s "$tmp/disk/Music/YTMusic/Downloaded.m4a" "$tmp/views/Albums/Stale Album/01 Gone.m4a"
views_before=$(find "$tmp/views" -type l | wc -l | tr -d ' ')
cp "$db" "$tmp/before-refresh.db"
run_lib --views "$tmp/views" --refresh-views > "$tmp/refresh.txt" || fail "refresh-views run failed"
grep -q "preserved native iTunesDB" "$tmp/refresh.txt" \
    || fail "refresh-views did not leave the DB alone: $(cat "$tmp/refresh.txt")"
cmp -s "$db" "$tmp/before-refresh.db" || fail "refresh-views changed iTunesDB"
[ ! -e "$tmp/views/Albums/Stale Album/01 Gone.m4a" ] || fail "refresh-views kept a stale link"
[ "$(find "$tmp/views" -type l | wc -l | tr -d ' ')" = "$((views_before - 1))" ] \
    || fail "refresh-views left duplicate links: $(find "$tmp/views" -type l | wc -l) vs $((views_before - 1))"

# 2. Owner deletion (no Finder sync; iTunesDB matches db.stamp):
#    deleting VoiceNote.wav removes vault original + DB entry, and it stays deleted in Sync 4.
rm -f "$tmp/disk/Music/YTMusic/VoiceNote.wav"
run_lib > "$tmp/del.txt" || fail "owner deletion run failed"
grep -q "removed 1 deleted track(s) from native iTunesDB" "$tmp/del.txt" \
    || fail "expected deletion prune message, got: $(cat "$tmp/del.txt")"
[ ! -e "$vault/Music/YTMusic/VoiceNote.wav" ] || fail "vault original survived owner deletion"
python3 "$tmp/dbtool.py" verify_only "$tmp" "$signer" "$GUID" 5 \
    ":Music:YTMusic:Downloaded.m4a" ":Audiobooks:Chapter1.m4a,:Music:YTMusic:VoiceNote.wav"

python3 "$tmp/dbtool.py" finder_sync "$tmp" "$signer" "$GUID" 4
run_lib > "$tmp/sync4.txt" || fail "sync 4 after deletion failed"
grep -q "merged 1 track(s) into native iTunesDB" "$tmp/sync4.txt" \
    || fail "sync 4 expected 1 merged track, got: $(cat "$tmp/sync4.txt")"
[ ! -e "$tmp/disk/Music/YTMusic/VoiceNote.wav" ] || fail "deleted song came back after sync 4"
[ ! -e "$vault/Music/YTMusic/VoiceNote.wav" ] || fail "deleted vault original came back"
python3 "$tmp/dbtool.py" verify "$tmp" "$signer" "$GUID" 4 \
    ":Music:YTMusic:Downloaded.m4a"

# 3. Low free space: new download is kept in vault, NOT copied back, NOT in iTunesDB, clear stderr.
python3 "$tmp/dbtool.py" make_wav "$tmp" "$signer" "$GUID" "$tmp/disk/Music/YTMusic/LowSpace.wav"
env PODIUM_LIBRARY_MAX_FREE_BYTES=1024 "$tmp/podium-library" --in-place \
    "$tmp/disk" "$tmp/manifest" \
    "$tmp/disk/Music" "$tmp/disk/Audiobooks" "$tmp/disk/iPod_Control/Music" \
    > "$tmp/low.txt" 2>"$tmp/low.err" || fail "low-space run failed"
[ "$(grep -c 'low space: kept Music/YTMusic/LowSpace.wav in vault' "$tmp/low.err")" = 1 ] \
    || fail "expected single low-space warning on stderr, got: $(cat "$tmp/low.err")"
[ -f "$vault/Music/YTMusic/LowSpace.wav" ] || fail "low-space download not preserved in vault"
[ ! -e "$tmp/disk/Music/YTMusic/LowSpace.wav" ] || fail "low-space run should not copy working file"
grep -q "low space: kept Music/YTMusic/LowSpace.wav in vault" "$tmp/low.err" \
    || fail "low-space warning missing on stderr: $(cat "$tmp/low.err")"
python3 "$tmp/dbtool.py" verify_only "$tmp" "$signer" "$GUID" 5 \
    ":Music:YTMusic:Downloaded.m4a" ":Music:YTMusic:LowSpace.wav"

# Once space returns (even with unchanged iTunesDB), LowSpace.wav is NOT treated as deleted:
# it is restored from the vault and merged cleanly.
run_lib > "$tmp/recover.txt" || fail "post-low-space recovery run failed"
grep -q "merged 1 track(s) into native iTunesDB" "$tmp/recover.txt" \
    || fail "expected LowSpace.wav to merge once space returned, got: $(cat "$tmp/recover.txt")"
[ -f "$tmp/disk/Music/YTMusic/LowSpace.wav" ] || fail "LowSpace.wav not restored after space returned"
python3 "$tmp/dbtool.py" verify_only "$tmp" "$signer" "$GUID" 6 \
    ":Music:YTMusic:Downloaded.m4a,:Music:YTMusic:LowSpace.wav"

# 4. Without any GUID, a new download must NOT leave an unsigned native DB;
#    the pass fails so the watcher retries once the player's GUID is there.
cp "$db" "$tmp/before_noguid.db"
rm -f "$tmp/disk/iPod_Control/Device/SysInfo" "$tmp/disk/iPod_Control/Device/SysInfoExtended" \
    "$tmp/disk/iPod_Control/Device/SysInfo.fake.bak" "$tmp/disk/iPod_Control/Device/SysInfoExtended.fake.bak"
python3 "$tmp/dbtool.py" make_wav "$tmp" "$signer" "$GUID" "$tmp/disk/Music/YTMusic/NoGuid.wav"
rc=0
run_lib > "$tmp/noguid.txt" 2> "$tmp/noguid.err" || rc=$?
[ "$rc" -eq 1 ] || fail "no-guid run returned $rc, not 1"
cmp -s "$db" "$tmp/before_noguid.db" || fail "native DB was modified without a GUID"
grep -q "no GUID; cannot re-sign merged native iTunesDB" "$tmp/noguid.err" \
    || fail "no-guid warning missing: $(cat "$tmp/noguid.err")"
grep -q "not in the native iTunesDB; will try again" "$tmp/noguid.err" \
    || fail "waiting song not reported: $(cat "$tmp/noguid.err")"
[ -f "$vault/Music/YTMusic/NoGuid.wav" ] || fail "NoGuid.wav not kept safe in vault"
[ ! -f "$tmp/manifest.sig" ] || fail "a done mark stayed after the waiting pass"

# 5. A song record of an older build (0xf4 bytes) is brought to full length by
# the repair every guest start runs, and the result is signed.
python3 "$tmp/dbtool.py" shorten "$tmp" "$signer" "$GUID"
"$tmp/podium-library" --repair "$tmp/disk" --guid "$GUID" > "$tmp/repair.txt" || fail "repair of a short record failed"
python3 "$tmp/dbtool.py" same_as_full "$tmp" "$signer" "$GUID"
cp "$db" "$tmp/repaired.db"
"$tmp/podium-library" --repair "$tmp/disk" --guid "$GUID" >/dev/null || fail "second repair failed"
cmp -s "$db" "$tmp/repaired.db" || fail "a repair of a sound database changed it"

echo "test-library-merge: ok"
