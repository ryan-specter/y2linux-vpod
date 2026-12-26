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
"${CC:-cc}" -std=gnu99 -O2 -Wall -Wextra -o "$tmp/ctl" "$poc/iridium-youtube-ctl.c" -lm || fail "does not build"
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
cat > "$tmp/tv.html" <<'HTML'
<html><script id="base-js" src="/s/tv-base.js"></script></html>
HTML
printf 'var x={clientId:"tv-cid-1",clientSecret:"tv-sec-1"};' > "$tmp/tv-base.js"
printf '{"device_code":"dev-1","user_code":"WXYZ-1234","verification_url":"https://www.google.com/device","interval":5,"expires_in":1800}' > "$tmp/devcode.json"
printf '{"error":"authorization_pending"}' > "$tmp/poll_pending.json"
printf '{"error":"slow_down"}' > "$tmp/poll_slow.json"
printf '{"error":"expired_token"}' > "$tmp/poll_expired.json"
printf '{"error":"access_denied"}' > "$tmp/poll_denied.json"
printf '{"access_token":"tok-new","refresh_token":"ref-new","expires_in":3600}' > "$tmp/poll_ok.json"
printf '{"items":[{"accountItem":{"accountName":{"simpleText":"Test User"},"channelHandle":{"simpleText":"@testuser"}}}]}' > "$tmp/accounts.json"
cat > "$tmp/search_music.json" <<'JSON'
{"contents":{"items":[{"musicResponsiveListItemRenderer":{
  "playlistItemData":{"videoId":"mvid1"},
  "flexColumns":[
    {"musicResponsiveListItemFlexColumnRenderer":{"text":{"runs":[{"text":"Music Title"}]}}},
    {"musicResponsiveListItemFlexColumnRenderer":{"text":{"runs":[
      {"text":"Artist - Topic","navigationEndpoint":{"browseEndpoint":{"browseId":"UC123"}}},
      {"text":" • "},
      {"text":"Album Name","navigationEndpoint":{"browseEndpoint":{"browseId":"MPRE123"}}},
      {"text":" • "},
      {"text":"3:42"}
    ]}}}
  ],
  "thumbnail":{"musicThumbnailRenderer":{"thumbnail":{"thumbnails":[{"url":"//lh3.googleusercontent.com/art=w120-h120"}]}}}
}}]}}
JSON
cat > "$tmp/search_web.json" <<'JSON'
{"contents":{"items":[{"videoRenderer":{
  "videoId":"wvid1",
  "title":{"simpleText":"Web Fallback"},
  "ownerText":{"runs":[{"text":"Web Artist"}]},
  "lengthText":{"simpleText":"4:05"},
  "thumbnail":{"thumbnails":[{"url":"https://i.ytimg.com/vi/wvid1/hqdefault.jpg"}]}
}}]}}
JSON

cat > "$tmp/bin/curl" <<FAKE
#!/bin/sh
for url in "\$@"; do :; done
body=\$(cat)
case "\$url:\$body" in
*visitor_id*) printf '{}';;
*www.youtube.com/tv*) cat "$tmp/tv.html";;
*/s/tv-base.js*) cat "$tmp/tv-base.js";;
*oauth2/device/code*) cat "$tmp/devcode.json";;
*oauth2/token*)
    step=\$(cat "$tmp/poll_mode" 2>/dev/null || echo pending)
    case "\$step" in
    pending) printf '\n400';;
    esac >/dev/null
    case "\$step" in
    pending) cat "$tmp/poll_pending.json"; printf '\n400'; exit ;;
    slow) cat "$tmp/poll_slow.json"; printf '\n400'; exit ;;
    expired) cat "$tmp/poll_expired.json"; printf '\n400'; exit ;;
    denied) cat "$tmp/poll_denied.json"; printf '\n400'; exit ;;
    ok) cat "$tmp/poll_ok.json" ;;
    esac ;;
*oauth2/revoke*) echo "\$url" >> "$tmp/revoked"; printf '{}';;
*accounts_list*) cat "$tmp/accounts.json";;
*music.youtube.com/youtubei/v1/search*)
    if [ -e "$tmp/empty_music" ]; then printf '{}'; else cat "$tmp/search_music.json"; fi ;;
*www.youtube.com/youtubei/v1/search*) cat "$tmp/search_web.json";;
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

# Search: music result + brief truncation + youtube-rows.tsv persistence in fresh dir + web fallback + empty query.
rm -rf "$tmp/fresh_state"
PATH="$tmp/bin:$PATH" IRIDIUM_YT_STATE_DIR="$tmp/fresh_state" "$tmp/ctl" search "hello" > "$tmp/sfull" || fail "search failed"
[ "$(cat "$tmp/sfull")" = "mvid1	3:42	Music Title	Artist	Album Name	https://lh3.googleusercontent.com/art=w120-h120
ok" ] || fail "music search row mismatch: $(cat "$tmp/sfull")"
[ -s "$tmp/fresh_state/youtube-rows.tsv" ] || fail "youtube-rows.tsv was not created in fresh state dir"
PATH="$tmp/bin:$PATH" IRIDIUM_YT_STATE_DIR="$tmp/fresh_state" "$tmp/ctl" search "hello" brief > "$tmp/sbrief" || fail "search brief failed"
[ "$(cat "$tmp/sbrief")" = "mvid1	3:42	Music Title	Artist	Album Name
ok" ] || fail "brief search row mismatch: $(cat "$tmp/sbrief")"
: > "$tmp/empty_music"
ctl search "hello" > "$tmp/sweb" || fail "search web fallback failed"
[ "$(cat "$tmp/sweb")" = "wvid1	4:05	Web Fallback	Web Artist		https://i.ytimg.com/vi/wvid1/hqdefault.jpg
ok" ] || fail "web fallback row mismatch: $(cat "$tmp/sweb")"
rm -f "$tmp/empty_music"
if ctl search "" > "$tmp/sempty" 2>&1; then fail "empty search succeeded"; fi
grep -q "^error	Type what you want to find\.$" "$tmp/sempty" || fail "empty search message: $(cat "$tmp/sempty")"
if ctl search "   " > "$tmp/sempty2" 2>&1; then fail "whitespace search succeeded"; fi
if ctl search "$(printf '\n')" > "$tmp/sempty3" 2>&1; then fail "newline search succeeded"; fi
grep -q "^error	Type what you want to find\.$" "$tmp/sempty3" || fail "newline search message: $(cat "$tmp/sempty3")"
if ctl search "$(printf '\001')" > "$tmp/sempty4" 2>&1; then fail "control-char search succeeded"; fi
grep -q "^error	Type what you want to find\.$" "$tmp/sempty4" || fail "control-char search message: $(cat "$tmp/sempty4")"
if ctl search "$(printf '  \n  ')" > "$tmp/sempty5" 2>&1; then fail "mixed whitespace/newline search succeeded"; fi

# Auth flow: auth-state, auth-begin, auth-poll (pending/slow/expired/denied/ok), 0600, auth-logout.
rm -rf "$tmp/state"/*
[ "$(ctl auth-state)" = "signed_in	0		" ] || fail "initial auth-state wrong"
[ "$(ctl auth-begin)" = "code	WXYZ-1234	https://www.google.com/device	5	1800" ] || fail "auth-begin wrong"
mode() { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1"; }
[ "$(mode "$tmp/state/youtube-pending.json")" = 600 ] || fail "youtube-pending.json is not 0600"
echo pending > "$tmp/poll_mode"
[ "$(ctl auth-poll)" = "pending" ] || fail "auth-poll pending wrong"
echo slow > "$tmp/poll_mode"
[ "$(ctl auth-poll)" = "slow_down" ] || fail "auth-poll slow_down wrong"
echo expired > "$tmp/poll_mode"
if ctl auth-poll > "$tmp/perr" 2>&1; then fail "expired auth-poll succeeded"; fi
grep -q "code ran out" "$tmp/perr" || fail "expired auth-poll message wrong: $(cat "$tmp/perr")"
[ ! -e "$tmp/state/youtube-pending.json" ] || fail "expired auth-poll kept pending file"
ctl auth-begin > /dev/null
echo denied > "$tmp/poll_mode"
if ctl auth-poll > "$tmp/perr" 2>&1; then fail "denied auth-poll succeeded"; fi
grep -q "didn't allow" "$tmp/perr" || fail "denied auth-poll message wrong: $(cat "$tmp/perr")"
ctl auth-begin > /dev/null
echo ok > "$tmp/poll_mode"
[ "$(ctl auth-poll)" = "ok	Test User	@testuser" ] || fail "auth-poll ok wrong"
[ "$(mode "$tmp/state/youtube-auth.json")" = 600 ] || fail "youtube-auth.json is not 0600"
[ ! -e "$tmp/state/youtube-pending.json" ] || fail "ok auth-poll kept pending file"
[ "$(ctl auth-state)" = "signed_in	1	Test User	@testuser" ] || fail "signed-in auth-state wrong"
[ "$(ctl auth-logout)" = "ok" ] || fail "auth-logout wrong"
[ ! -e "$tmp/state/youtube-auth.json" ] || fail "auth-logout kept auth file"
[ -s "$tmp/revoked" ] || fail "auth-logout did not revoke token"
[ "$(ctl auth-state)" = "signed_in	0		" ] || fail "logged-out auth-state wrong"

# Queue: writes 0600 ytmusic/song.*/request with cleaned 3 lines.
[ "$(ctl queue vid123 "Track	Title" "Artist
Name")" = "ok	queued" ] || fail "queue failed"
req=$(echo "$tmp/state/ytmusic"/song.*/request)
[ -f "$req" ] || fail "queue request file missing"
[ "$(mode "$req")" = 600 ] || fail "queue request file is not 0600"
[ "$(cat "$req")" = "vid123
Track Title
Artist Name" ] || fail "queue request content wrong: $(cat "$req")"

echo "test-youtube-lists: ok"
