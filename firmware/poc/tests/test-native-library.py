"""Regression test for adopting a computer-synced iPod drive into vPod's store.

Usage: test-native-library.py PODIUM_LIBRARY SIGN_DB VDISK_CHECK
"""
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import zlib

LIB, SIGN, VDISK = sys.argv[1:4]
GUID = "000A2700137F2820"
HOST_GUID = "000A270012345678"
ROOT = tempfile.mkdtemp(prefix="vpod-native-test-")


def run(*args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)


def make_wav(path, hz):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(44100)
        w.writeframes(b"".join(
            struct.pack("<h", int(5000 * __import__("math").sin(2 * __import__("math").pi * hz * i / 44100)))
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
    moov = box(b"moov", box(b"mvhd", bytes(mvhd_body)) + trak +
               box(b"udta", box(b"meta", b"\0\0\0\0" + ilst)))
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


def mhyp(name, pid, is_master, items):
    mhods = mhod_str(1, name)
    mhips = b"".join(mhip(gid, tid, idx + 1) for idx, (gid, tid) in enumerate(items))
    h = bytearray(0x6c)
    h[:4] = b"mhyp"
    struct.pack_into("<IIII", h, 4, 0x6c, 0x6c + len(mhods) + len(mhips), 1, len(items))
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
    mhsd1 = mhsd(1, lst(b"mhlt", len(tracks_spec), mhits))
    master_items = [(5001 + i, sp[0]) for i, sp in enumerate(tracks_spec)]
    mhsd2 = mhsd(2, lst(b"mhlp", 1, mhyp("Classic", 0x2000000000000001, True, master_items)))
    mhsd4 = mhsd(4, lst(b"mhla", 0, b""))
    body = mhsd4 + mhsd1 + mhsd2
    hdr = bytearray(0xf4)
    hdr[:4] = b"mhbd"
    struct.pack_into("<IIIII", hdr, 4, 0xf4, 0xf4 + len(body), 1, 0x75, 3)
    struct.pack_into("<Q", hdr, 0x18, db_id)
    open(db_path, "wb").write(bytes(hdr) + body)
    subprocess.check_call([sys.executable, signer, db_path], stdout=subprocess.DEVNULL)


def verify_hash58(db_path, signer, guid_hex):
    b = open(db_path, "rb").read()
    spec = importlib.util.spec_from_file_location("sign_db", signer)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    key = mod.generate_key(mod.guid_bytes(guid_hex))
    assert b[0x30:0x32] == b"\x01\x00", "hashing_scheme != 1"
    assert b[0x58:0x6c] == mod.digest_for(b, key), "hash58 does not match sign-db.py"


def png(w, h, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress((b"\0" + bytes(rgb) * w) * h)) + chunk(b"IEND", b""))


try:
    # 1. Build a small ArtworkDB with one picture by letting podium-library
    #    extract a cover from an m4a.
    gen = os.path.join(ROOT, "gen")
    for d in ("iPod_Control/iTunes", "iPod_Control/Device", "iPod_Control/Music/F00",
              "iPod_Control/Artwork", "Music/YTMusic", "Playlists"):
        os.makedirs(os.path.join(gen, d))
    open(os.path.join(gen, "iPod_Control/Device/SysInfo"), "w").write("FirewireGuid: 0x%s\n" % GUID)

    def m4a_cover(path, title, cover):
        make_mp4(path, title, "Somebody", "An Album", "Pop", 2026)
        b = open(path, "rb").read()
        data = struct.pack(">I", 16 + len(cover)) + b"data" + struct.pack(">II", 13, 0) + cover
        atom = struct.pack(">I", 8 + len(data)) + b"covr" + data
        at = b.index(b"ilst") + 4
        out = bytearray(b[:at] + atom + b[at:])
        for kind in (b"moov", b"udta", b"meta", b"ilst"):
            o = b.index(kind) - 4
            struct.pack_into(">I", out, o, struct.unpack_from(">I", out, o)[0] + len(atom))
        open(path, "wb").write(out)

    m4a_cover(os.path.join(gen, "Music/YTMusic/cover.m4a"), "Cover", png(16, 16, (255, 0, 0)))
    r = run(LIB, "--in-place", "--guid", GUID, gen, os.path.join(ROOT, "gen.manifest"),
            os.path.join(gen, "Music"), os.path.join(gen, "iPod_Control/Music"))
    assert r.returncode == 0, r.stderr
    gb = open(os.path.join(gen, "iPod_Control/iTunes/iTunesDB"), "rb").read()
    at = gb.find(b"mhit")
    assert at >= 0
    pic_id = struct.unpack_from("<I", gb, at + 0x160)[0]
    assert pic_id, "no picture id in generated DB"
    art_src = os.path.join(gen, "iPod_Control/Artwork")
    assert os.path.isfile(os.path.join(art_src, "ArtworkDB"))

    # 2. The native iTunes-synced volume at loc.
    loc = os.path.join(ROOT, "location")
    for d in ("iPod_Control/iTunes", "iPod_Control/Device", "iPod_Control/Music/F00",
              "iPod_Control/Artwork", "iPod_Control/Games_RO/com.example/audio",
              "Recordings", "Reprise/Games/game", "Notes"):
        os.makedirs(os.path.join(loc, d))
    open(os.path.join(loc, "iPod_Control/Device/SysInfo"), "w").write(
        "pszSerialNumber: TEST\nFirewireGuid: 0x%s\n" % GUID)
    open(os.path.join(loc, "iPod_Control/Device/SysInfoExtended"), "w").write("<plist/>\n")
    prefs = bytearray(100)
    prefs[0:4] = b"frpd"
    prefs[0x1f] = 1
    open(os.path.join(loc, "iPod_Control/iTunes/iTunesPrefs"), "wb").write(prefs)
    open(os.path.join(loc, "iPod_Control/iTunes/Play Counts"), "wb").write(b"PC" + b"\0" * 10)
    open(os.path.join(loc, "Notes/readme.txt"), "w").write("hello\n")
    make_mp4(os.path.join(loc, "iPod_Control/Music/F00/ONE.m4a"), "One", "Artist", "Album", "Pop", 2026)
    make_mp4(os.path.join(loc, "iPod_Control/Music/F00/TWO.m4a"), "Two", "Artist", "Album", "Pop", 2026)
    make_mp4(os.path.join(loc, "iPod_Control/Music/F00/THREE.m4a"), "Three", "Artist", "Album", "Pop", 2026)
    make_wav(os.path.join(loc, "iPod_Control/Games_RO/com.example/audio/click.wav"), 440)
    make_wav(os.path.join(loc, "Recordings/memo.wav"), 550)
    make_wav(os.path.join(loc, "Reprise/Games/game/ship.wav"), 660)
    for f in os.listdir(art_src):
        shutil.copy2(os.path.join(art_src, f), os.path.join(loc, "iPod_Control/Artwork", f))
    db_path = os.path.join(loc, "iPod_Control/iTunes/iTunesDB")
    write_finder_db(db_path, SIGN, [
        (200, 0x2000000000000010, "One", "Artist", "Album", ":iPod_Control:Music:F00:ONE.m4a", 1, 3800000000, 80, 0),
        (201, 0x2000000000000011, "Two", "Artist", "Album", ":iPod_Control:Music:F00:TWO.m4a", 2, 3800000001, 80, 0),
        (202, 0x2000000000000012, "Three", "Artist", "Album", ":iPod_Control:Music:F00:THREE.m4a", 3, 3800000002, 80, 0),
    ])
    b = bytearray(open(db_path, "rb").read())
    o = b.find(b"mhit")
    n = 0
    while o >= 0:
        struct.pack_into("<I", b, o + 0x7c, 0xffff0000)
        b[o + 0xa4] = 1
        struct.pack_into("<I", b, o + 0x160, pic_id)
        n += 1
        o = b.find(b"mhit", o + 1)
    assert n == 3
    open(db_path, "wb").write(b)
    subprocess.check_call([sys.executable, SIGN, db_path], stdout=subprocess.DEVNULL)
    native_db = open(db_path, "rb").read()
    native_art = {f: open(os.path.join(loc, "iPod_Control/Artwork", f), "rb").read()
                  for f in os.listdir(os.path.join(loc, "iPod_Control/Artwork"))}
    native_sys = open(os.path.join(loc, "iPod_Control/Device/SysInfo"), "rb").read()
    native_prefs = open(os.path.join(loc, "iPod_Control/iTunes/iTunesPrefs"), "rb").read()

    # 3. Existing broken store from before the fix: generated DB + empty Artwork + stale manifest.
    store = os.path.join(loc, ".vpod-store")
    drive = os.path.join(store, "drive")
    for d in ("iPod_Control/iTunes", "iPod_Control/Artwork", "iPod_Control/Device",
              "iPod_Control/Music", "Reprise/Extensions"):
        os.makedirs(os.path.join(drive, d))
    open(os.path.join(store, "vpod-owned"), "w").write("vpod-store 1\n")
    bad = bytearray(native_db)
    struct.pack_into("<I", bad, 4, 0x6c)
    struct.pack_into("<I", bad, 0x10, 0x30)
    open(os.path.join(drive, "iPod_Control/iTunes/iTunesDB"), "wb").write(bad)
    open(os.path.join(drive, "iPod_Control/Device/SysInfo"), "wb").write(b"")
    open(os.path.join(store, "library.manifest"), "w").write("Shared/iPod_Control/Games_RO/x.wav\t/none\n")
    open(os.path.join(store, "library.manifest.sig"), "w").write("deadbeef\n")

    # 4. Adoption through --store.
    r = run(LIB, "--store", loc)
    assert r.returncode == 0 and r.stdout.strip() == drive, (r.returncode, r.stdout, r.stderr)
    assert open(os.path.join(drive, "iPod_Control/iTunes/iTunesDB"), "rb").read() == native_db
    for f, data in native_art.items():
        p = os.path.join(drive, "iPod_Control/Artwork", f)
        assert os.path.isfile(p) and open(p, "rb").read() == data, "art not copied: " + f
    assert open(os.path.join(drive, "iPod_Control/Device/SysInfo"), "rb").read() == native_sys
    assert open(os.path.join(drive, "iPod_Control/Device/SysInfoExtended"), "rb").read() == \
        open(os.path.join(loc, "iPod_Control/Device/SysInfoExtended"), "rb").read()
    assert open(os.path.join(drive, "iPod_Control/iTunes/iTunesPrefs"), "rb").read() == native_prefs
    assert open(os.path.join(drive, "iPod_Control/iTunes/Play Counts"), "rb").read() == \
        open(os.path.join(loc, "iPod_Control/iTunes/Play Counts"), "rb").read()
    assert not os.path.exists(os.path.join(store, "library.manifest")), "stale manifest kept"

    # 5. Index with the Mac-style arguments (synthetic --guid must not re-sign a native DB).
    manifest = os.path.join(store, "library.manifest")
    r = run(LIB, "--guid", HOST_GUID, drive, manifest, os.path.join(drive, "iPod_Control/Music"))
    assert r.returncode == 0, r.stderr
    assert open(os.path.join(drive, "iPod_Control/iTunes/iTunesDB"), "rb").read() == native_db, \
        "native DB changed"
    verify_hash58(os.path.join(drive, "iPod_Control/iTunes/iTunesDB"), SIGN, GUID)
    lines = [l for l in open(manifest).read().splitlines() if l.strip()]
    paths = sorted(l.split("\t")[0] for l in lines)
    assert paths == ["iPod_Control/Music/F00/ONE.m4a",
                     "iPod_Control/Music/F00/THREE.m4a",
                     "iPod_Control/Music/F00/TWO.m4a"], paths
    assert open(db_path, "rb").read() == native_db, "source volume changed"

    # 6. Guest-visible disk carries the native files and paths.
    r = run(VDISK, drive)
    assert r.returncode == 0, r.stdout + r.stderr
    for name in ("iPod_Control/iTunes/iTunesDB", "iPod_Control/Artwork/ArtworkDB",
                 "iPod_Control/Music/F00/ONE.m4a", "iPod_Control/Games_RO/com.example/audio/click.wav",
                 "Recordings/memo.wav", "Notes/readme.txt", "Reprise/Games/game/ship.wav"):
        assert "OK " + name in r.stdout, "missing from guest disk: " + name

    # 7. A freshly onboarded drive gets the identity files a computer expects.
    fresh = os.path.join(ROOT, "fresh")
    os.makedirs(os.path.join(fresh, "Music"))
    os.makedirs(os.path.join(fresh, "iPod_Control/Music"))
    fresh_guid = "000A270012345678"
    r = run(LIB, "--guid", fresh_guid, fresh, os.path.join(ROOT, "fresh.manifest"),
            os.path.join(fresh, "Music"), os.path.join(fresh, "iPod_Control/Music"))
    assert r.returncode == 0, r.stderr
    sysinfo = open(os.path.join(fresh, "iPod_Control/Device/SysInfo")).read()
    assert "FireWireGuid: 0x" + fresh_guid in sysinfo
    ext = open(os.path.join(fresh, "iPod_Control/Device/SysInfoExtended")).read()
    assert fresh_guid in ext and "plist" in ext
    ip = open(os.path.join(fresh, "iPod_Control/iTunes/iTunesPrefs"), "rb").read()
    assert len(ip) >= 32 and ip[:4] == b"frpd" and ip[0x1f] == 1
    fdb = os.path.join(fresh, "iPod_Control/iTunes/iTunesDB")
    assert open(fdb, "rb").read()[:4] == b"mhbd"
    verify_hash58(fdb, SIGN, fresh_guid)

    # 8. Root-layout store: the selected folder itself is the drive with
    #    metadata in .vpod-store. Its native library and artwork sit at their
    #    real paths, --store returns the folder, and indexing keeps them.
    rootloc = os.path.join(ROOT, "root-location")
    shutil.copytree(loc, rootloc, ignore=shutil.ignore_patterns(".vpod-store"))
    rootstore = os.path.join(rootloc, ".vpod-store")
    os.makedirs(rootstore)
    open(os.path.join(rootstore, "vpod-owned"), "w").write("vpod-store 1\n")
    r = run(LIB, "--store", rootloc)
    assert r.returncode == 0 and r.stdout.strip() == rootloc, (r.returncode, r.stdout, r.stderr)
    assert not os.path.exists(os.path.join(rootstore, "drive")), "root store made a nested drive"
    rootdb = os.path.join(rootloc, "iPod_Control/iTunes/iTunesDB")
    assert open(rootdb, "rb").read() == native_db, "root native DB changed"
    for f, data in native_art.items():
        p = os.path.join(rootloc, "iPod_Control/Artwork", f)
        assert os.path.isfile(p) and open(p, "rb").read() == data, "root art changed: " + f
    rootmanifest = os.path.join(rootstore, "library.manifest")
    r = run(LIB, "--guid", HOST_GUID, rootloc, rootmanifest,
            os.path.join(rootloc, "iPod_Control/Music"))
    assert r.returncode == 0, r.stderr
    assert os.path.isfile(rootmanifest), "root store manifest missing"
    assert open(rootdb, "rb").read() == native_db, "root native DB re-signed"
    verify_hash58(rootdb, SIGN, GUID)
    assert open(os.path.join(rootloc, "Notes/readme.txt")).read() == "hello\n"
    r = run(VDISK, rootloc)
    assert r.returncode == 0, r.stdout + r.stderr
    for name in ("iPod_Control/iTunes/iTunesDB", "iPod_Control/Artwork/ArtworkDB",
                 "iPod_Control/Music/F00/ONE.m4a", "Recordings/memo.wav"):
        assert "OK " + name in r.stdout, "missing from root guest disk: " + name

    print("test-native-library: ok")
finally:
    if os.environ.get("KEEP"):
        print("KEPT", ROOT)
    else:
        shutil.rmtree(ROOT, ignore_errors=True)
