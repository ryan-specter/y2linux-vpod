#!/bin/sh
# iridium-youtube-ctl says why a song could not be had. Until 2026-12-25 every
# answer of YouTube's ended in "This song can't be downloaded. Choose another
# one.", also when no other song could have worked, and a connection that
# dropped for three seconds ended the download.
#
# A stand-in curl plays YouTube from a script of answers. No network, no
# account. Checked: the sentence for each answer, that a refusal is not asked
# about again and again, that every sentence fits the iPod's dialog, that a lost
# connection goes on where it was, and that half a song never becomes a file.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || fail "python3 is required"
"${CC:-cc}" -std=gnu99 -O2 -w -DLOST_MS=1500 -o "$tmp/ctl" "$poc/iridium-youtube-ctl.c" -lm || fail "does not build"
mkdir -p "$tmp/bin" "$tmp/out"
export TEST_TMP="$tmp"

# A song as YouTube sends it: moov without samples, then moof and mdat pairs.
# "fragments" makes one; "same" compares the sound in a finished file with it.
cat > "$tmp/song.py" <<'EOF'
import hashlib, random, struct, sys
def box(kind, *parts):
    body = b"".join(parts)
    return struct.pack(">I4s", 8 + len(body), kind) + body
def full(kind, flags, *parts):
    return box(kind, struct.pack(">I", flags), *parts)
def sound(data):
    out, at = b"", 0
    while at + 8 <= len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        if kind == b"mdat":
            out += data[at + 8:at + size]
        at += size
    return out
if sys.argv[1] == "fragments":
    rnd = random.Random(7)
    stbl = box(b"stbl", full(b"stsd", 0, struct.pack(">I", 1), box(b"mp4a", bytes(28))))
    mdhd = full(b"mdhd", 0, struct.pack(">IIIIHH", 0, 0, 44100, 0, 0x55c4, 0))
    trak = box(b"trak", box(b"mdia", mdhd, box(b"minf", stbl)))
    trex = full(b"trex", 0, struct.pack(">IIIII", 1, 1, 1024, 0, 0))
    data = box(b"ftyp", b"dash", bytes(4)) + box(b"moov", trak, box(b"mvex", trex))
    for _ in range(9):
        sizes = [rnd.randint(300, 420) for _ in range(860)]
        trun = full(b"trun", 0x201, struct.pack(">II", len(sizes), 0), *(struct.pack(">I", n) for n in sizes))
        data += box(b"moof", box(b"traf", full(b"tfhd", 0x20000, struct.pack(">I", 1)), trun))
        data += box(b"mdat", rnd.randbytes(sum(sizes)))
    open(sys.argv[2], "wb").write(data)
else:
    a, b = (sound(open(p, "rb").read()) for p in sys.argv[2:4])
    sys.exit(0 if a and a == b else "the sound differs: %d and %d bytes" % (len(a), len(b)))
EOF
python3 "$tmp/song.py" fragments "$tmp/song"
size=$(wc -c < "$tmp/song" | tr -d ' ')
[ "$size" -gt 2097152 ] || fail "the test song needs more than two slices, it has $size bytes"

# answers: one line for each player request, "HTTP-STATUS JSON" or "lost"; the
# last one counts for all that follow. slices: one curl exit status for each
# slice asked for, or "short" for a slice with bytes missing; then all is well.
cat > "$tmp/bin/curl" <<'FAKE'
#!/bin/sh
out=; post=0; url=
while [ $# -gt 0 ]; do
    case $1 in
    -o) out=$2; shift 2 ;;
    --data-binary) post=1; shift 2 ;;
    -H|-A|--connect-timeout|--max-time|--speed-limit|--speed-time|-w) shift 2 ;;
    -*) shift ;;
    *) url=$1; shift ;;
    esac
done
[ "$post" = 0 ] || cat > /dev/null
nth() {     # nth FILE COUNTER: the next line of FILE, or its last one
    echo x >> "$2"
    n=$(wc -l < "$2"); all=$(wc -l < "$1")
    [ "$n" -le "$all" ] || n=$all
    sed -n "${n}p" "$1"
}
case "$url" in
*visitor_id*) printf '{}\n200' ;;
*youtubei/v1/player*)
    line=$(nth "$TEST_TMP/answers" "$TEST_TMP/asked")
    [ "$line" != lost ] || exit 6
    printf '%s\n%s' "${line#* }" "${line%% *}" ;;
*itunes.apple.com*) cat "$TEST_TMP/shop" 2>/dev/null || printf '{}'; printf '\n200' ;;
*audio.test*)
    range=${url##*range=}
    echo "${url%%\?*} $range" >> "$TEST_TMP/slices-asked"
    how=0
    [ "$(wc -l < "$TEST_TMP/slices-asked")" -gt "$(wc -l < "$TEST_TMP/slices")" ] ||
        how=$(sed -n "$(wc -l < "$TEST_TMP/slices-asked" | tr -d ' ')p" "$TEST_TMP/slices")
    from=${range%-*}; bytes=$((${range#*-} - from + 1))
    [ "$how" != short ] || { bytes=1000; how=0; }
    [ "$how" = 0 ] || exit "$how"
    tail -c +$((from + 1)) "$TEST_TMP/song" | head -c "$bytes" > "$out" ;;
*) [ -z "$out" ] || { echo "$url" >> "$TEST_TMP/pictures"; printf 'FAKEIMAGE' > "$out"; } ;;
esac
exit 0
FAKE
chmod 755 "$tmp/bin/curl"

says() {    # says STATUS REASON: a player answer about the song
    printf '200 {"playabilityStatus":{"status":"%s","reason":"%s"}}\n' "$1" "$2"
}
song() {    # song BYTES [HOST]: a player answer with an address for the sound
    printf '200 {"playabilityStatus":{"status":"OK"},"streamingData":{"adaptiveFormats":[{"itag":140,"mimeType":"audio/mp4","bitrate":129000,"contentLength":"%s","url":"https://%s/a?x=1"}]}}\n' "$1" "${2:-audio.test}"
}
download() {    # download [signed-in]: its lines without those about progress go to $tmp/said
    rm -rf "$tmp/out" "$tmp/state"; mkdir -p "$tmp/out" "$tmp/state"
    [ "${1:-}" != signed-in ] || printf '{"access_token":"a","refresh_token":"r","expires_at":99999999999}' > "$tmp/state/youtube-auth.json"
    : > "$tmp/asked"; : > "$tmp/slices-asked"
    PATH="$tmp/bin:$PATH" IRIDIUM_YT_STATE_DIR="$tmp/state" IRIDIUM_YT_OUTDIR="$tmp/out" \
        "$tmp/ctl" download vid12345678 "Song" "Artist" > "$tmp/all" 2> "$tmp/log" && rc=0 || rc=$?
    grep -v '^@' "$tmp/all" > "$tmp/said" || :
}
expect() {  # expect WHAT SENTENCE: the last download failed, with this and only this
    [ "$rc" = 1 ] || fail "$1: the exit status is $rc"
    [ "$(cat "$tmp/said")" = "error	$2" ] || fail "$1: it says \"$(cat "$tmp/said")\""
    [ -z "$(ls "$tmp/out")" ] || fail "$1: it left $(ls "$tmp/out")"
    text=${2%%	*}
    [ "$(printf %s "$text" | wc -c)" -le 159 ] || fail "$1: the iPod cuts this sentence"
    case $text in *". "*) ;; *) fail "$1: no second sentence that says what to do" ;; esac
}
: > "$tmp/slices"

# --- what YouTube says about a song ---
refused="YouTube refused the download. It asks you to sign in to show you're not a bot."
refused_signed_in="YouTube refused the download. It wants proof that you're not a bot. Other songs may be refused too."
gone="This song isn't available on YouTube. Choose another one."
new="YouTube answered in a way this version doesn't know. Look for an update to Iridium."
busy="YouTube is busy. Try again in a few minutes."

says LOGIN_REQUIRED "Sign in to confirm you’re not a bot" > "$tmp/answers"; download
expect "a refusal" "$refused"
[ "$(wc -l < "$tmp/asked")" -le 3 ] || fail "a refusal was asked about $(wc -l < "$tmp/asked") times"
grep -q "LOGIN_REQUIRED Sign in to confirm" "$tmp/log" || fail "the log does not have YouTube's own words"
grep -q "vid12345678\|Song" "$tmp/log" && fail "the log names the song"
download signed-in
expect "a refusal although signed in" "$refused_signed_in"
[ "$(wc -l < "$tmp/asked")" -le 4 ] || fail "signed in, a refusal was asked about $(wc -l < "$tmp/asked") times"
says LOGIN_REQUIRED "Sign in to confirm your age" > "$tmp/answers"; download
expect "a limit by age" "YouTube limits this song by age. Choose another one."
says UNPLAYABLE "The uploader has not made this video available in your country" > "$tmp/answers"; download
expect "another country" "This song isn't available in your country. Choose another one."
says ERROR "This video is unavailable" > "$tmp/answers"; download
expect "a song that is gone" "$gone"
says LOGIN_REQUIRED "This is a private video. Please sign in to verify that you may see it." > "$tmp/answers"; download
expect "a private song" "$gone"
says ERROR "The following content is not available on this app." > "$tmp/answers"; download
expect "a version YouTube no longer takes" "$new"
echo '400 {"error":{"code":400}}' > "$tmp/answers"; download
expect "a request YouTube no longer takes" "$new"
echo '200 <html>' > "$tmp/answers"; download
expect "an answer that is no JSON" "$new"
echo '200 {"playabilityStatus":{"status":"OK"},"streamingData":{}}' > "$tmp/answers"; download
expect "a song without an address" "$new"
echo '429 {}' > "$tmp/answers"; download
expect "too many requests" "$busy"
echo '503 {}' > "$tmp/answers"; download
expect "a server that is down" "$busy"
echo lost > "$tmp/answers"; download
expect "no connection" "Couldn't reach YouTube. Check your Wi-Fi and try again.	offline"
[ "$(wc -l < "$tmp/asked")" -le 2 ] || fail "without a connection it still asked $(wc -l < "$tmp/asked") times"
# Two answers: the one that says more about the song counts.
{ says LOGIN_REQUIRED "Sign in to confirm you’re not a bot"; says ERROR "This video is unavailable"; } > "$tmp/answers"; download
expect "refused, then gone" "$gone"
{ says LOGIN_REQUIRED "Sign in to confirm you’re not a bot"; echo '400 {}'; } > "$tmp/answers"; download
expect "refused, then unknown" "$refused"

# --- the download itself ---
ok() {      # ok WHAT: the last download made the whole song, and nothing else
    [ "$rc" = 0 ] || fail "$1: $(cat "$tmp/said")"
    [ "$(cat "$tmp/said")" = "ok	$tmp/out/Artist - Song.m4a" ] || fail "$1: it says \"$(cat "$tmp/said")\""
    python3 "$tmp/song.py" same "$tmp/song" "$tmp/out/Artist - Song.m4a" || fail "$1"
}
slices_from() { grep -c " $1-" "$tmp/slices-asked" || :; }

song "$size" > "$tmp/answers"; download
ok "a plain download"
printf '0\n56\n7\n' > "$tmp/slices"; download
ok "a connection that dropped"
[ "$(slices_from 0)" = 1 ] && [ "$(slices_from 1048576)" = 3 ] ||
    fail "a lost connection did not go on at its slice: $(cat "$tmp/slices-asked")"
[ "$(wc -l < "$tmp/asked")" -eq 1 ] || fail "a lost connection asked for a new address"
sed -n '/^@progress [0-9]* Waiting for the Connection$/,$p' "$tmp/all" | grep -q '^@download [1-9]' ||
    fail "it does not say that it waits, and then that it goes on"
yes 7 2>/dev/null | head -n 50 > "$tmp/slices"; download
expect "a connection that stays away" "Couldn't reach YouTube. Check your Wi-Fi and try again.	offline"
printf '0\n22\n22\n22\n22\n' > "$tmp/slices"; { song "$size" one.audio.test; song "$size" two.audio.test; } > "$tmp/answers"; download
ok "an address that ran out"
grep -q "two.audio.test" "$tmp/slices-asked" || fail "it did not ask for a new address"
yes 22 2>/dev/null | head -n 50 > "$tmp/slices"; download
expect "a download that YouTube ends" "YouTube stopped the download partway. Nothing was added to your iPod."
[ "$(wc -l < "$tmp/asked")" -eq 2 ] || fail "it asked for an address $(wc -l < "$tmp/asked") times"
printf '0\nshort\n0\nshort\n' > "$tmp/slices"; download
expect "half a song" "YouTube stopped the download partway. Nothing was added to your iPod."
echo 23 > "$tmp/slices"; download
expect "no room" "Your Y2 is out of space. Delete something, then try again."
: > "$tmp/slices"; song 200000000 > "$tmp/answers"; download
expect "a song of four hours" "This song is too long for your iPod. Choose a shorter one."
[ ! -s "$tmp/slices-asked" ] || fail "it started on a song that is too long"
cp "$tmp/song" "$tmp/whole"; head -c "$size" /dev/zero > "$tmp/song"; song "$size" > "$tmp/answers"; download
expect "a damaged song" "The song was damaged on the way. Try again."
mv "$tmp/whole" "$tmp/song"
ls /tmp/yt-part-* /tmp/yt-aud-* /tmp/yt-img-* >/dev/null 2>&1 && fail "a failed download left files in /tmp"
# --- the cover and what else the shop knows ---
cover() {   # cover ARTIST TITLE THUMB: downloads the song; its pictures go to $tmp/pictures
    rm -rf "$tmp/out" "$tmp/state"; mkdir -p "$tmp/out" "$tmp/state"
    : > "$tmp/asked"; : > "$tmp/slices-asked"; : > "$tmp/pictures"
    printf 'vid12345678\t3:00\t%s\t%s\t\t%s\n' "$2" "$1" "$3" > "$tmp/state/youtube-rows.tsv"
    PATH="$tmp/bin:$PATH" IRIDIUM_YT_STATE_DIR="$tmp/state" IRIDIUM_YT_OUTDIR="$tmp/out" \
        "$tmp/ctl" download vid12345678 "$2" "$1" > /dev/null 2>&1 || fail "the download for the cover failed"
}
song "$size" > "$tmp/answers"; : > "$tmp/slices"
cat > "$tmp/shop" <<'EOF'
{"results":[{"artistName":"Somebody Else","trackName":"Hello","collectionName":"Wrong Album","artworkUrl100":"https://shop.test/wrong/100x100bb.jpg"},
{"artistName":"Dragonette & Martin Solveig","trackName":"Hello (Radio Edit)","collectionName":"Smash","primaryGenreName":"Dance","artworkUrl100":"https://shop.test/right/100x100bb.jpg"}]}
EOF
cover "Martin Solveig - Topic" "Hello" "https://yt3.googleusercontent.com/abc=w120-h120-l90-rj"
[ "$(cat "$tmp/pictures")" = "https://yt3.googleusercontent.com/abc=w544-h544-l90-rj" ] || fail "the album's own picture is not first: $(cat "$tmp/pictures")"
ls "$tmp/out" | grep -qx "Martin Solveig - Hello.m4a" || fail "a channel's ending is in the file name: $(ls "$tmp/out")"
grep -q "Smash" "$tmp"/out/*.m4a || fail "the album is missing"
grep -q "Wrong Album" "$tmp"/out/*.m4a && fail "another song's album was taken"
cover "Martin Solveig" "Hello" "https://i.ytimg.com/vi/vid12345678/hq720.jpg"
[ "$(cat "$tmp/pictures")" = "https://shop.test/right/600x600bb.jpg" ] || fail "for a video, the shop's cover is not first: $(cat "$tmp/pictures")"
cover "Nobody Known" "Something Quite Different" "https://i.ytimg.com/vi/vid12345678/hq720.jpg"
[ "$(cat "$tmp/pictures")" = "https://i.ytimg.com/vi/vid12345678/hq720.jpg" ] || fail "a song the shop does not know got: $(cat "$tmp/pictures")"
grep -q "Album\|Smash" "$tmp"/out/*.m4a && fail "a song the shop does not know got an album"
rm "$tmp/shop"

# A name in letters that the file name has no room for: the song's id stands in for them,
# and the name does not begin with what stood between them.
rm -f "$tmp"/out/*; cover "Кино" "Группа крови" ""
[ "$(ls "$tmp/out")" = "[vid12345678].m4a" ] || fail "a Russian song's file is called: $(ls "$tmp/out")"
rm -f "$tmp"/out/*; cover "YOASOBI" "夜に駆ける" ""
[ "$(ls "$tmp/out")" = "YOASOBI [vid12345678].m4a" ] || fail "a Japanese song's file is called: $(ls "$tmp/out")"

echo "test-youtube-reasons: ok"
