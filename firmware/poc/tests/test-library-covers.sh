#!/bin/sh
# Covers and playlists that podium-library writes for songs no computer synced:
# the picture inside an .m4a or .mp3 must reach iPod_Control/Artwork and the
# song's record, and /Playlists/*.m3u8 must reach both playlist lists, without
# touching one byte of what a computer wrote. Needs only cc and python3.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/podium-library" "$here/../podium-library.c" || fail "build failed"
# The same tool with no time for covers, as when the iPod wants its drive back.
cc -std=gnu99 -O2 -Wall -Wextra -Werror -DCOVER_SECONDS=-1 -o "$tmp/podium-library-hurry" "$here/../podium-library.c" ||
    fail "build failed"
# The fixture writers and database readers of the merge test.
sed -n "/dbtool.py\" <<'PY'\$/,/^PY\$/p" "$here/test-library-merge.sh" | sed '1d;$d' > "$tmp/dbtool.py"

cat > "$tmp/t.py" <<'PY'
import base64, os, shutil, struct, subprocess, sys, zlib
from dbtool import *

tmp, signer = sys.argv[1], sys.argv[2]
GUID = "000A2700137F2820"
SIZES = {1055: (128, 128), 1060: (320, 320), 1061: (55, 56)}
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
# A 16x16 picture in plain red, as a JPEG.
RED = base64.b64decode(open(os.path.join(tmp, "red.b64")).read())

def png(w, h, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress((b"\0" + bytes(rgb) * w) * h)) + chunk(b"IEND", b""))

def m4a(path, title, cover=None):
    """An .m4a of the merge test, with a covr atom put into its ilst."""
    make_mp4(path, title, "Somebody", "An Album", "Pop", 2026)
    if not cover:
        return
    b = open(path, "rb").read()
    data = struct.pack(">I", 16 + len(cover)) + b"data" + struct.pack(">II", 13, 0) + cover
    atom = struct.pack(">I", 8 + len(data)) + b"covr" + data
    at = b.index(b"ilst") + 4
    out = bytearray(b[:at] + atom + b[at:])
    for kind in (b"moov", b"udta", b"meta", b"ilst"):       # every box around it grows
        o = b.index(kind) - 4
        struct.pack_into(">I", out, o, struct.unpack_from(">I", out, o)[0] + len(atom))
    open(path, "wb").write(out)

def mp3(path, title, cover):
    """An ID3v2.3 tag with a UTF-16 picture description, then a few frames."""
    def frame(kind, body):
        return kind + struct.pack(">I", len(body)) + b"\0\0" + body
    tag = (frame(b"TIT2", b"\0" + title.encode()) + frame(b"TPE1", b"\0Somebody") +
           frame(b"APIC", b"\x01image/png\0\x03" + "Front".encode("utf-16") + b"\0\0" + cover))
    n = len(tag)
    size = bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127])
    open(path, "wb").write(b"ID3\x03\0\0" + size + tag + (b"\xff\xfb\x90\x64" + b"\0" * 413) * 40)

def run(disk, tool="podium-library", extra=()):
    out = subprocess.run([os.path.join(tmp, tool), "--in-place", "--guid", GUID, *extra, disk, disk + ".manifest",
                          disk + "/Music", disk + "/iPod_Control/Music"], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    return out.stdout + out.stderr

def library(disk):
    b = verify_hash58(disk + "/iPod_Control/iTunes/iTunesDB", signer, GUID)
    secs = dict(parse_sections(b)[3])
    songs = {t["strings"][2]: t for t in parse_mhlt(secs[1])}
    return songs, {k: parse_mhlp(secs[k]) for k in (2, 3) if k in secs}

def pictures(disk):
    """ArtworkDB as {id: (record, {format: pixels})}, with every length checked."""
    b = open(disk + "/iPod_Control/Artwork/ArtworkDB", "rb").read()
    assert b[:4] == b"mhfd" and u32(b, 8) == len(b)
    out, o = {}, u32(b, 4)
    for _ in range(u32(b, 0x14)):
        assert b[o:o + 4] == b"mhsd"
        end, p, kind = o + u32(b, o + 8), o + u32(b, o + 4), u32(b, o + 12)
        n = u32(b, p + 8)
        p += u32(b, p + 4)
        for _ in range(n):
            rec = b[p:p + u32(b, p + 8)]
            if kind == 1:
                px, q = {}, u32(rec, 4)
                for _ in range(u32(rec, 12)):
                    im = rec[q + 24:q + u32(rec, q + 8)]
                    if u32(rec, q + 12) == 2:
                        fmt, at, size = struct.unpack_from("<III", im, 16)
                        name = im[76 + 36:76 + 36 + u32(im, 76 + 24)].decode("utf-16le")
                        f = open(disk + "/iPod_Control/Artwork/" + name[1:], "rb").read()
                        assert at + size <= len(f), "a picture beyond the end of its file"
                        px[fmt] = f[at:at + size]
                    q += u32(rec, q + 8)
                assert q == len(rec)
                out[u32(rec, 16)] = (rec, px)
            p += len(rec)
        assert p == end
        o = end
    assert o == len(b) and all(i < u32(b, 28) for i in out)
    return out

def shows(disk, song, rgb):
    """The song names a picture that has this colour in the middle of every size."""
    t = song["raw"]
    assert t[0x7c:0x80] == b"\0\0\xff\xff" and t[0xa4] == 1, "the song has no cover: " + song["strings"][2]
    px = pictures(disk)[u32(t, 0x160)][1]
    assert set(px) == set(SIZES)
    for fmt, (side, row) in SIZES.items():
        assert len(px[fmt]) == side * row * 2
        c = struct.unpack_from("<H", px[fmt], (side // 2 * row + side // 2) * 2)[0]
        got = ((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)
        assert all(abs(a - b) < 12 for a, b in zip(got, rgb)), (fmt, got, rgb)
    return u32(t, 0x160)

def songs_in(playlists, title, songs):
    """The locations in playlist `title`, the same in both lists."""
    names = {t["tid"]: loc for loc, t in songs.items()}
    found = [[names[tid] for _, tid in p["items"]] for ls in playlists.values() for p in ls if p["title"] == title]
    assert len(found) == len(playlists) and all(f == found[0] for f in found), (title, found)
    return found[0]

YT = ":Music:YTMusic:"
def fresh(name):
    disk = os.path.join(tmp, name)
    for d in ("iPod_Control/iTunes", "iPod_Control/Device", "iPod_Control/Music/F00", "Music/YTMusic", "Playlists"):
        os.makedirs(disk + "/" + d)
    open(disk + "/iPod_Control/Device/SysInfo", "w").write("FirewireGuid: 0x" + GUID + "\n")
    m4a(disk + "/Music/YTMusic/red.m4a", "Red", RED)
    m4a(disk + "/Music/YTMusic/red too.m4a", "Red Too", RED)
    mp3(disk + "/Music/YTMusic/green.mp3", "Green", png(40, 20, (0, 200, 0)))
    m4a(disk + "/Music/YTMusic/plain.m4a", "Plain")
    with open(disk + "/Playlists/Evening - Night.m3u8", "wb") as f:
        f.write(b"\xef\xbb\xbf#EXTM3U\r\n#PLAYLIST:Evening / Night\r\n#EXTINF:12,Somebody - Red\r\n"
                b"/Music/YTMusic/red.m4a\r\n../Music/YTMusic/GREEN.mp3\r\n/Music/YTMusic/gone.m4a\r\n")
    open(disk + "/Playlists/Nothing of ours.m3u8", "w").write("/Music/elsewhere.mp3\n")
    return disk

# 1. A library that the player builds itself.
disk = fresh("own")
run(disk)
songs, pls = library(disk)
red = shows(disk, songs[YT + "red.m4a"], (254, 0, 0))
assert shows(disk, songs[YT + "red too.m4a"], (254, 0, 0)) == red, "one album, two copies of its picture"
shows(disk, songs[YT + "green.mp3"], (0, 200, 0))
plain = songs[YT + "plain.m4a"]["raw"]
assert plain[0xa4] != 1 and u32(plain, 0x160) == 0, "a song without a cover names one"
assert len(pictures(disk)) == 2
assert songs_in(pls, "Evening / Night", songs) == [YT + "red.m4a", YT + "green.mp3"]
assert not [p for ls in pls.values() for p in ls if p["title"] == "Nothing of ours"]
# A run that has no time for covers keeps the ones the songs have, and leaves the new song
# to the next run.
m4a(disk + "/Music/YTMusic/late.m4a", "Late", png(9, 9, (0, 0, 255)))
os.utime(disk + "/Music/YTMusic/late.m4a", (2**31 - 1, 2**31 - 1))
run(disk, "podium-library-hurry")
songs, _ = library(disk)
assert shows(disk, songs[YT + "red.m4a"], (254, 0, 0)) == red
assert shows(disk, songs[YT + "red too.m4a"], (254, 0, 0)) == red
shows(disk, songs[YT + "green.mp3"], (0, 200, 0))
assert songs[YT + "late.m4a"]["raw"][0xa4] != 1
os.remove(disk + "/Music/YTMusic/late.m4a")
# The next song makes a new library; the pictures already there are used again.
m4a(disk + "/Music/YTMusic/blue.m4a", "Blue", png(9, 9, (0, 0, 255)))
os.remove(disk + "/Playlists/Evening - Night.m3u8")
run(disk)
songs, pls = library(disk)
assert shows(disk, songs[YT + "red.m4a"], (254, 0, 0)) == red and len(pictures(disk)) == 3
shows(disk, songs[YT + "blue.m4a"], (0, 0, 255))
assert not [p for ls in pls.values() for p in ls if p["title"] == "Evening / Night"], "a deleted playlist stayed"
print("own library: covers and playlists OK")

# 2. A library and pictures that a computer wrote.
theirs = fresh("synced")
art, db = theirs + "/iPod_Control/Artwork", theirs + "/iPod_Control/iTunes/iTunesDB"
shutil.copytree(disk + "/iPod_Control/Artwork", art)
b = bytearray(open(art + "/ArtworkDB", "rb").read())
o = b.find(b"mhii")
while o >= 0:                                       # without our marks: a computer's pictures
    struct.pack_into("<II", b, o + 44, 0, 0)
    o = b.find(b"mhii", o + 4)
open(art + "/ArtworkDB", "wb").write(b)
before = pictures(theirs)
write_finder_db(db, signer, [
    (200 + i, 0x2000000000000010 + i, "Finder Song %d" % i, "Artist", "Album",
     ":iPod_Control:Music:F00:AB%d.m4a" % i, 7, 3800000000, 80, 0) for i in range(3)])
old = library(theirs)
run(theirs)
songs, pls = library(theirs)
for loc, t in old[0].items():
    assert songs[loc]["raw"] == t["raw"], "a computer's song changed"
for kind, ls in old[1].items():
    for p in ls:
        assert p["is_master"] or p["raw"] in [q["raw"] for q in pls[kind]], "a computer's playlist changed"
new = pictures(theirs)
assert {i: new[i] for i in before} == before, "a computer's picture changed"
assert len(new) == len(before) + 2 and shows(theirs, songs[YT + "red.m4a"], (254, 0, 0)) not in before
shows(theirs, songs[YT + "green.mp3"], (0, 200, 0))
assert songs_in(pls, "Evening / Night", songs) == [YT + "red.m4a", YT + "green.mp3"]
# Nothing new: nothing is written.
def state():
    return [(p, os.stat(p).st_mtime_ns, open(p, "rb").read()) for p in [db] + [art + "/" + f for f in sorted(os.listdir(art))]]
was = state()
run(theirs)
assert state() == was, "a run without news wrote to the library"
# A song that is there already gets its cover later, and an edited playlist follows.
m4a(theirs + "/Music/YTMusic/plain.m4a", "Plain", RED)
with open(theirs + "/Playlists/Evening - Night.m3u8", "a") as f:
    f.write("/Music/YTMusic/plain.m4a\n")
run(theirs)
songs, pls = library(theirs)
assert shows(theirs, songs[YT + "plain.m4a"], (254, 0, 0)) == u32(songs[YT + "red.m4a"]["raw"], 0x160)
assert songs_in(pls, "Evening / Night", songs) == [YT + "red.m4a", YT + "green.mp3", YT + "plain.m4a"]
os.remove(theirs + "/Playlists/Evening - Night.m3u8")
run(theirs)
assert [len(ls) for ls in library(theirs)[1].values()] == [len(ls) for ls in old[1].values()]
print("synced library: covers and playlists OK, a computer's records unchanged")

# 3. An ArtworkDB that is damaged or for other sizes: the songs still come in.
for name, spoil in (("cut", lambda b: b[:len(b) - 40]), ("sizes", lambda b: b.replace(struct.pack("<I", 1060), struct.pack("<I", 1028)))):
    disk = fresh(name)
    shutil.copytree(art, disk + "/iPod_Control/Artwork")
    path = disk + "/iPod_Control/Artwork/ArtworkDB"
    bad = spoil(open(path, "rb").read())
    open(path, "wb").write(bad)
    out = run(disk)
    assert "ArtworkDB left alone" in out and open(path, "rb").read() == bad
    assert YT + "red.m4a" in library(disk)[0]
print("damaged ArtworkDB: left alone OK")

# 4. An iPod system that starts asks the pass to leave: the library it leaves is
# whole, and the next pass adds the covers that are missing.
disk = fresh("hurry")
for i in range(40):
    m4a(disk + "/Music/YTMusic/n%02d.m4a" % i, "N%02d" % i, png(300, 300, (i * 5, 90, 30)))
p = subprocess.Popen([os.path.join(tmp, "podium-library"), "--in-place", "--guid", GUID, disk, disk + ".manifest",
                      disk + "/Music", disk + "/iPod_Control/Music"], stdout=subprocess.PIPE, text=True)
for line in p.stdout:
    if line.startswith("@progress"):
        p.terminate()
        break
p.stdout.read()
assert p.wait() == 0, "the pass was cut off"
def missing():
    pictures(disk)
    return [loc for loc, t in library(disk)[0].items() if "plain" not in loc and not u32(t["raw"], 0x160)]
assert len(library(disk)[0]) == 44 and len(missing()) > 5, "the pass did not leave early"
run(disk)
assert not missing(), missing()
assert "unchanged" in run(disk)
print("a pass that is asked to leave: whole, and finished by the next one")

# 5. A song fetched again takes the place of the first one, which was damaged:
# the file, the hidden original, the record and the cover. The service hands it
# over from the player's own storage.
def service(disk):
    env = dict(os.environ, IRIDIUM_SHARE=disk, IRIDIUM_VPOD="/nonexistent", PODIUM_LIBRARY_BIN=os.path.join(tmp, "podium-library"),
               IRIDIUM_YT_STATE_DIR=disk + ".yt", IRIDIUM_VIEWS=disk + ".views", IRIDIUM_MANIFEST=disk + ".manifest",
               IRIDIUM_LIBRARY_STATE=disk + ".state", IRIDIUM_BACKUP=disk + ".backup", IRIDIUM_RUN=disk + ".run",
               IRIDIUM_LIBRARY_LOG=disk + ".log", IRIDIUM_SYNC_STAMP=disk + ".stamp")
    out = subprocess.run(["sh", os.path.join(os.path.dirname(sys.argv[2]), "iridium-library"), "sync"], env=env, capture_output=True, text=True)
    assert out.returncode == 0, out.stdout + out.stderr + open(disk + ".log").read()
for disk in (theirs, fresh("again")):
    run(disk)
    song = disk + "/Music/YTMusic/red.m4a"
    old = library(disk)[0][YT + "red.m4a"]
    waiting = disk + ".yt/ytmusic/song.1"
    os.makedirs(waiting)
    m4a(waiting + "/red.m4a", "Red, the whole song", png(30, 30, (10, 20, 200)))
    whole = open(waiting + "/red.m4a", "rb").read()
    service(disk)
    assert open(song, "rb").read() == whole == open(disk + "/.iridium-originals/Music/YTMusic/red.m4a", "rb").read()
    assert not os.path.exists(waiting), "the delivery is still waiting"
    songs, pls = library(disk)
    new = songs[YT + "red.m4a"]
    assert u32(new["raw"], 0x24) == len(whole) != u32(old["raw"], 0x24), "the record still has the old size"
    assert disk != theirs or new["raw"][0x70:0x78] == old["raw"][0x70:0x78], "it is another song now"
    shows(disk, new, (10, 20, 200))
print("a song fetched again replaces the damaged one")

# 6. What the iPod counted follows its songs when others come and go: one entry
# of 28 bytes for each song, in the library's order.
def counts_path(disk):
    return disk + "/iPod_Control/iTunes/Play Counts"
def order(disk):
    b = verify_hash58(disk + "/iPod_Control/iTunes/iTunesDB", signer, GUID)
    return [t["strings"][2] for t in parse_mhlt(dict(parse_sections(b)[3])[1])]
def count(disk):
    """Give every song an entry of its own, as the iPod writes them."""
    songs = {loc: struct.pack("<7I", 3 + i, 3890000000 + i, i, 20 * (i % 6), 0x100, i, 7) for i, loc in enumerate(order(disk))}
    head = b"mhdp" + struct.pack("<III", 96, 28, len(songs)) + b"\0" * 80
    open(counts_path(disk), "wb").write(head + b"".join(songs[loc] for loc in order(disk)))
    return songs
def follows(disk, songs):
    b, locs = open(counts_path(disk), "rb").read(), order(disk)
    assert u32(b, 12) == len(locs) and len(b) == 96 + 28 * len(locs), "the iPod passes over this file"
    for i, loc in enumerate(locs):
        assert b[96 + 28 * i:124 + 28 * i] == songs.get(loc, b"\0" * 28), "the counts of another song: " + loc
for disk in (theirs, fresh("counts")):
    run(disk)
    songs, was = count(disk), order(disk)
    m4a(disk + "/Music/YTMusic/a new one.m4a", "A New One", RED)
    run(disk)
    assert order(disk) == was + [YT + "a new one.m4a"], "a song lost its place"
    follows(disk, songs)
    os.remove(disk + "/Music/YTMusic/plain.m4a")
    run(disk)
    assert YT + "plain.m4a" not in order(disk) and len(order(disk)) == len(was)
    follows(disk, songs)
    bad = open(counts_path(disk), "rb").read()[:-28]    # not of this library: the iPod's to sort out
    open(counts_path(disk), "wb").write(bad)
    m4a(disk + "/Music/YTMusic/plain.m4a", "Plain")
    run(disk)
    assert open(counts_path(disk), "rb").read() == bad
print("play counts and stars follow their songs")

# 7. For an iPod that runs: nothing on the drive changes, and what it has to
# write itself comes in one file.
def files(disk):
    return {os.path.relpath(os.path.join(d, f), disk): (os.stat(os.path.join(d, f)).st_mtime_ns, open(os.path.join(d, f), "rb").read())
            for d, _, fs in os.walk(disk) for f in fs}
def bundle(disk):
    out = disk + ".beside"
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    was = files(disk)
    p = subprocess.run([os.path.join(tmp, "podium-library"), "--beside", out, disk, out + "/manifest",
                        disk + "/Music", disk + "/iPod_Control/Music"], capture_output=True, text=True)
    assert p.returncode == 0, p.stderr
    assert files(disk) == was, "it wrote to the drive of a running iPod"
    last = p.stdout.splitlines()[-1]
    if last == "ok":
        return []
    assert last == "ok\t" + out + "/library", p.stdout
    b = open(out + "/library", "rb").read()
    parts = [line.split("\t") for line in b[:4096].rstrip(b"\0").decode().splitlines()]
    assert sum(int(n) for _, _, n in parts) == len(b) - 4096
    return [(path, b[int(at):int(at) + int(n)]) for path, at, n in parts]
def put(disk, path, data):
    os.makedirs(os.path.dirname(disk + path), exist_ok=True)
    open(disk + path, "wb").write(data)
def beside(disk):
    parts = bundle(disk)
    for path, data in parts:                                # what the page on the iPod does
        put(disk, path, data)
    return [os.path.basename(path) for path, _ in parts]
for disk in (theirs, fresh("beside")):
    os.path.exists(counts_path(disk)) and os.remove(counts_path(disk))
    if disk == theirs:
        run(disk)
        songs, new = count(disk), 2
        held = {f: b for f, (_, b) in files(disk).items() if f.endswith(".ithmb")}
    else:
        songs, held, new = {}, {}, 1                        # a drive without any library
    m4a(disk + "/Music/YTMusic/0 while it runs.m4a", "While It Runs", png(20, 20, (200, 0, 200)))
    with open(disk + "/Playlists/On The Road.m3u8", "w") as f:
        f.write("#EXTM3U\n#PLAYLIST:On The Road\n/Music/YTMusic/0 while it runs.m4a\n/Music/YTMusic/red.m4a\n")
    names = beside(disk)
    assert names == ["F%d_%d.ithmb" % (f, new) for f in (1055, 1060, 1061)] + ["ArtworkDB", "iTunesDB"] + ["Play Counts"] * bool(songs), names
    assert all(files(disk)[f][1] == b for f, b in held.items()), "a picture file that is in use changed"
    def right():
        now, pls = library(disk)
        shows(disk, now[YT + "0 while it runs.m4a"], (200, 0, 200))
        assert songs_in(pls, "On The Road", now) == [YT + "0 while it runs.m4a", YT + "red.m4a"]
        if songs:
            follows(disk, songs)
    right()
    if disk == theirs:                                      # the player's own library is written anew each time
        assert beside(disk) == [], "a second look found news"
    was = order(disk)
    run(disk)                                               # the next plain run has only the originals to add
    assert order(disk) == was and os.path.exists(disk + "/.iridium-originals/Music/YTMusic/0 while it runs.m4a")
    right()
print("beside a running iPod: the drive is left alone, and its own writes make the same library")

# 8. The iPod loses its power anywhere on the way: in the middle of a file, and between any
# two steps. The next plain run has the song, its cover, and every play count.
songs = count(theirs)
m4a(theirs + "/Music/YTMusic/1 cut.m4a", "Cut", png(20, 20, (0, 200, 200)))
parts = bundle(theirs)
bases = [path for path, _ in parts if not path.endswith(".ithmb")]
assert [os.path.basename(b) for b in bases] == ["ArtworkDB", "iTunesDB", "Play Counts"], bases
steps = [(put, path + ".new" * (path in bases), data) for path, data in parts]
for path in bases:
    steps += [(lambda disk, path, _: os.remove(disk + path), path, None),
              (lambda disk, path, _: os.rename(disk + path + ".new", disk + path), path, None)]
for cut in range(2 * len(steps) + 1):
    disk = os.path.join(tmp, "cut")
    shutil.rmtree(disk, ignore_errors=True)
    shutil.copytree(theirs, disk)
    for step, path, data in steps[:cut // 2]:
        step(disk, path, data)
    if cut % 2:                                             # half a file
        if cut // 2 >= len(parts):
            continue
        put(disk, steps[cut // 2][1], steps[cut // 2][2][:len(steps[cut // 2][2]) // 2])
    run(disk)
    left = [f for f in files(disk) if f.endswith(".new")]
    assert not left, (cut, left)
    now, _ = library(disk)
    shows(disk, now[YT + "1 cut.m4a"], (0, 200, 200))
    follows(disk, songs)
print("power lost while the iPod puts its new library in place: nothing is lost")

# 9. --no-yt-originals: one copy only. The downloaded song stays where the
# library plays it, the hidden copy is deleted, and a new song gets no copy.
disk = fresh("no-originals")
vault = disk + "/.iridium-originals/Music/YTMusic"
run(disk)
assert os.path.isfile(vault + "/red.m4a") and os.path.isfile(vault + "/green.mp3")
run(disk, extra=("--no-yt-originals",))
assert not os.path.isdir(vault) or not os.listdir(vault), os.listdir(vault) if os.path.isdir(vault) else ""
assert os.path.isfile(disk + "/Music/YTMusic/red.m4a") and os.path.isfile(disk + "/Music/YTMusic/green.mp3")
songs, _ = library(disk)
assert YT + "red.m4a" in songs and YT + "green.mp3" in songs
m4a(disk + "/Music/YTMusic/only.m4a", "Only", RED)
run(disk, extra=("--no-yt-originals",))
songs, _ = library(disk)
assert YT + "only.m4a" in songs
assert not os.path.exists(vault + "/only.m4a")
# Turning the copy back on keeps one again.
run(disk)
assert os.path.isfile(vault + "/only.m4a") and os.path.isfile(vault + "/red.m4a")
print("no extra YouTube Music copies when opted out, and back on again")

# 10. The iPod plays only endings in lower case. The file keeps its name, and
# its cover is found in both kinds of library and kept by a hurried run.
for name in ("upper-own", "upper-synced"):
    disk = fresh(name)
    if name == "upper-synced":
        write_finder_db(disk + "/iPod_Control/iTunes/iTunesDB", signer, [
            (200 + i, 0x2000000000000010 + i, "Finder Song %d" % i, "Artist", "Album",
             ":iPod_Control:Music:F00:AB%d.m4a" % i, 7, 3800000000, 80, 0) for i in range(3)])
    loud = disk + "/Music/YTMusic/LOUD.MP3"
    mp3(loud, "Loud", png(20, 20, (0, 0, 200)))
    run(disk)
    assert "LOUD.MP3" in os.listdir(disk + "/Music/YTMusic")
    songs, _ = library(disk)
    assert YT + "LOUD.mp3" in songs, list(songs)
    pic = shows(disk, songs[YT + "LOUD.mp3"], (0, 0, 200))
    if name == "upper-own":
        assert run(disk, "podium-library-hurry", ("--force",))
        assert shows(disk, library(disk)[0][YT + "LOUD.mp3"], (0, 0, 200)) == pic
print("upper-case endings are listed in lower case, with their covers")
PY
cat > "$tmp/red.b64" <<'B64'
/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4p
LSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//2wBDAQ4ODhMREyYVFSZPNS01T09PT09P
T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wAARCAAQABADASIA
AhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAb/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFQEB
AQAAAAAAAAAAAAAAAAAABQf/xAAUEQEAAAAAAAAAAAAAAAAAAAAA/9oADAMBAAIRAxEAPwCfADKS
/9k=
B64

python3 "$tmp/t.py" "$tmp" "$here/../sign-db.py"
echo "covers and playlists OK"
