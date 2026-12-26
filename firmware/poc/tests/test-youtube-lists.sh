#!/bin/sh
# iridium-youtube-ctl reads the lists YouTube's TV interface gives a signed-in
# player: tiles, 15 songs a page. Until 2026-12-22 it knew only other kinds of
# row, so both YouTube Music screens (Iridium's and the RepriseOS extension's,
# which share this tool and its sign-in) showed no playlist of the owner's and
# opened every playlist empty. A stand-in curl answers with that shape; no
# network and no account.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
"${CC:-cc}" -std=gnu99 -O2 -w -o "$tmp/ctl" "$poc/iridium-youtube-ctl.c" -lm || fail "does not build"
mkdir -p "$tmp/bin" "$tmp/state"

# tile KIND ID TITLE LINE OVERLAY
tile() {
    printf '{"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_%s","contentId":"%s","metadata":{"tileMetadataRenderer":{"title":{"simpleText":"%s"},"lines":[{"lineRenderer":{"items":[{"lineItemRenderer":{"icon":{"iconType":"X"}}},{"lineItemRenderer":{"text":{"runs":[{"text":"%s"}]}}}]}}]}},"header":{"tileHeaderRenderer":{"thumbnailOverlays":[{"thumbnailOverlayStackingEffectRenderer":{}},{"thumbnailOverlayTimeStatusRenderer":{"text":{"runs":[{"text":"%s"}]}}}]}}}}' "$@"
}
page() {        # page NEXT TILES...: a list, and where its next page starts
    next=$1; shift
    printf '{"contents":{"tvBrowseRenderer":{"items":['
    sep=; for t in "$@"; do printf '%s%s' "$sep" "$t"; sep=,; done
    printf ']'
    [ -z "$next" ] || printf ',"continuations":[{"nextContinuationData":{"continuation":"%s"}}]' "$next"
    printf '}}}'
}
page "" "$(tile PLAYLIST PLroad 'Road Trip' '3 views' '49 videos')" \
     "$(tile PLAYLIST PLgym 'Gym' 'Private' '7 videos')" \
     "$(tile VIDEO vid0 'Not a playlist' 'Someone' '3:00')" > "$tmp/mine.json"
page SECOND "$(tile VIDEO song1 'First Song' 'Some Artist' '3:55')" > "$tmp/first.json"
page "" "$(tile VIDEO song2 'Second Song' 'Another Artist' '2:07')" \
     "$(tile CHANNEL UCx 'A channel' '' '')" > "$tmp/second.json"
# A playlist of 130 songs. Page 3 is not there while "$tmp/busy" exists.
mkdir "$tmp/long"
python3 - "$tmp/long" <<'PY'
import json, sys
def tile(i):
    return {"tileRenderer": {"contentType": "TILE_CONTENT_TYPE_VIDEO", "contentId": "s%03d" % i, "metadata": {"tileMetadataRenderer": {
        "title": {"simpleText": "Song %d" % i}, "lines": [{"lineRenderer": {"items": [{"lineItemRenderer": {"text": {"runs": [{"text": "Singer - Topic"}]}}}]}}]}}}}
for p in range(9):
    body = {"items": [tile(i) for i in range(p * 15, min(130, p * 15 + 15))]}
    if p < 8: body["continuations"] = [{"nextContinuationData": {"continuation": "LONG%d" % (p + 1)}}]
    json.dump(body, open("%s/%d" % (sys.argv[1], p), "w"), separators=(",", ":"))
PY
cat > "$tmp/bin/curl" <<FAKE
#!/bin/sh
for url in "\$@"; do :; done
body=\$(cat)
case "\$url:\$body" in
*visitor_id*) printf '{}';;
*continuation*SECOND*) cat "$tmp/second.json";;
*FEplaylist_aggregation*) cat "$tmp/mine.json"; echo "\$*" > "$tmp/asked";;
*VLPLroad*) cat "$tmp/first.json";;
*VLPLlong*) echo 0 >> "$tmp/pages"; cat "$tmp/long/0";;
*continuation*LONG*)
    n=\$(printf '%s' "\$body" | sed 's/.*LONG\([0-9]*\).*/\1/')
    if [ "\$n" = 3 ] && [ -e "$tmp/busy" ]; then printf '\n503'; exit; fi
    echo "\$n" >> "$tmp/pages"; cat "$tmp/long/\$n";;
*) printf '{}';;
esac
printf '\n200'
FAKE
chmod 755 "$tmp/bin/curl"
ctl() { PATH="$tmp/bin:$PATH" IRIDIUM_YT_STATE_DIR="$tmp/state" "$tmp/ctl" "$@"; }

ctl playlists | grep -q '^error' || fail "signed out, it must ask for a sign-in"
printf '{"client_id":"a","client_secret":"b","access_token":"token-for-this-test","refresh_token":"c","expires_at":%s}' \
    $(($(date +%s) + 3600)) > "$tmp/state/youtube-auth.json"
ctl playlists > "$tmp/lists"
[ "$(head -n 2 "$tmp/lists")" = "PLroad	49 videos	Road Trip
PLgym	7 videos	Gym" ] || fail "the owner's playlists are not first: $(cat "$tmp/lists")"
grep -q "Not a playlist" "$tmp/lists" && fail "a video is listed as a playlist"
grep -q "^LM		Liked Music$" "$tmp/lists" || fail "Liked Music is gone"
grep -q "token-for-this-test" "$tmp/asked" || fail "the request does not carry the sign-in"
ctl playlist PLroad | cut -f1-4 > "$tmp/songs"
[ "$(cat "$tmp/songs")" = "song1	3:55	First Song	Some Artist
song2	2:07	Second Song	Another Artist
ok" ] || fail "the playlist's two pages read as: $(cat "$tmp/songs")"

# A long playlist comes in pieces: each answer goes on where the last one ended,
# without reading the list from its start, and an answer without a song is the end.
walk() {
    at=0
    while :; do
        ctl playlist PLlong "$@" $at > "$tmp/part" || { cat "$tmp/part"; return 1; }
        n=$(grep -c '^s' "$tmp/part") || break
        cut -f1 "$tmp/part" | grep '^s'
        at=$((at + n))
        [ -z "${forget:-}" ] || rm -f "$tmp/state/youtube-more.tsv"
    done
}
: > "$tmp/pages"
walk > "$tmp/whole"
[ "$(sort -u "$tmp/whole" | wc -l | tr -d ' ') $(sed -n '1p;51p;130p' "$tmp/whole" | tr '\n' ' ')" = "130 s000 s050 s129 " ] \
    || fail "the long playlist reads as: $(tr '\n' ' ' < "$tmp/whole")"
[ "$(wc -l < "$tmp/pages" | tr -d ' ')" -le 12 ] || fail "it read $(wc -l < "$tmp/pages") pages for 9"
grep -q "Topic" "$tmp/state/youtube-rows.tsv" && fail "a channel's ending is still part of the artist"
walk brief | cmp -s - "$tmp/whole" || fail "the brief list differs"
(forget=1; walk) | cmp -s - "$tmp/whole" || fail "without its note, the list differs"
# A page that does not come is not the end of the list.
: > "$tmp/busy"
walk > "$tmp/cut" && fail "a missing page was taken for the end"
grep -q "^error" "$tmp/cut" || fail "a missing page gave no reason: $(tail -n 1 "$tmp/cut")"
[ "$(grep -c '^s' "$tmp/cut")" = 45 ] || fail "$(grep -c '^s' "$tmp/cut") songs came before the missing page"
rm "$tmp/busy"
[ "$(ctl playlist PLlong 45 | head -n 1 | cut -f1)" = s045 ] || fail "it does not go on after a missing page"
echo "test-youtube-lists: ok"
