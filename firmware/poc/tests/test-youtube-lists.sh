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
cat > "$tmp/bin/curl" <<FAKE
#!/bin/sh
for url in "\$@"; do :; done
body=\$(cat)
case "\$url:\$body" in
*visitor_id*) printf '{}';;
*continuation*SECOND*) cat "$tmp/second.json";;
*FEplaylist_aggregation*) cat "$tmp/mine.json"; echo "\$*" > "$tmp/asked";;
*VLPLroad*) cat "$tmp/first.json";;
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
echo "test-youtube-lists: ok"
