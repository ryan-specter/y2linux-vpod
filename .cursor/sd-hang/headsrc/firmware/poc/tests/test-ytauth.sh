#!/bin/sh
# Host unit test for podium-ytauth (OAuth 2.0 device flow & playlist paging).
# Compiles natively with OpenSSL (-lssl -lcrypto) in debian:bookworm if needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/openssl/ssl.h ]; then
    # The Colima container network intermittently refuses the Debian CDN; retries keep tests deterministic.
    exec docker run --rm --network host -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'for i in 1 2 3; do apt-get -o Acquire::Retries=10 update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libssl-dev >/dev/null && break; sleep 5; done; sh /src/firmware/poc/tests/test-ytauth.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# OpenSSL 4 deprecates SSL_set1_host, which this device helper still uses for
# its pinned host check; the production build suppresses that one warning class.
cc -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -std=gnu99 \
    "$here/../podium-ytauth.c" -lssl -lcrypto -o "$tmp/podium-ytauth"

fx="$tmp/fixtures"
mkdir -p "$fx"
cat > "$tmp/oauth.json" << 'EOF'
{"installed":{"client_id":"test-client-123.apps.googleusercontent.com","client_secret":"test-sec-xyz"}}
EOF
cat > "$fx/device_code.json" << 'EOF'
{"device_code":"dev-code-abc","user_code":"ABCD-EFGH","verification_url":"https://www.google.com/device","expires_in":1800,"interval":5}
EOF
cat > "$fx/token_pending.json" << 'EOF'
{"error":"authorization_pending"}
EOF
cat > "$fx/token.json" << 'EOF'
{"access_token":"ya29.test-access-token","expires_in":3600,"refresh_token":"1//test-refresh-token","token_type":"Bearer"}
EOF
cat > "$fx/playlists_page1.json" << 'EOF'
{"nextPageToken":"PAGE2","items":[{"id":"PL111","snippet":{"title":"Road Trip"},"contentDetails":{"itemCount":12}},{"id":"PL222","snippet":{"title":"Late\tNight \"Mix\""},"contentDetails":{"itemCount":5}}]}
EOF
cat > "$fx/playlists_page2.json" << 'EOF'
{"items":[{"id":"PL333","snippet":{"title":"Focus Beats"},"contentDetails":{"itemCount":30}}]}
EOF
cat > "$fx/items_page1.json" << 'EOF'
{"nextPageToken":"PAGE2","items":[{"contentDetails":{"videoId":"vidAAA"}},{"snippet":{"resourceId":{"videoId":"vidBBB"}}}]}
EOF
cat > "$fx/items_page2.json" << 'EOF'
{"items":[{"contentDetails":{"videoId":"vidCCC"}}]}
EOF

export PODIUM_YTAUTH_OAUTH="$tmp/oauth.json"
export PODIUM_YTAUTH_TOKEN="$tmp/token.json"
export PODIUM_YTAUTH_LOGIN="$tmp/login.json"
export PODIUM_YTAUTH_FIXTURES="$fx"

# 1. Login: handles authorization_pending -> success, writes 0600 token & login state.
"$tmp/podium-ytauth" login > "$tmp/login.out"
grep -q "https://www.google.com/device" "$tmp/login.out"
grep -q "ABCD-EFGH" "$tmp/login.out"
grep -q "Signed in\." "$tmp/login.out"
grep -q '"user_code":"ABCD-EFGH"' "$tmp/login.json"
mode=$(stat -c '%a' "$tmp/token.json")
[ "$mode" = "600" ]
[ -f "$fx/.poll_step" ]

# 2. Status reports configured client & signed-in token.
"$tmp/podium-ytauth" status > "$tmp/status.out"
grep -q "signed in" "$tmp/status.out"

# 3. Playlists across 2 pages + Liked videos (LL).
"$tmp/podium-ytauth" playlists > "$tmp/pl.tsv"
grep -q "^LL	0	Liked videos$" "$tmp/pl.tsv"
grep -q "^PL111	12	Road Trip$" "$tmp/pl.tsv"
grep -q '^PL222	5	Late Night "Mix"$' "$tmp/pl.tsv"
grep -q "^PL333	30	Focus Beats$" "$tmp/pl.tsv"

# 4. Items across 2 pages (both contentDetails.videoId and snippet.resourceId.videoId).
"$tmp/podium-ytauth" items PL111 > "$tmp/items.txt"
[ "$(cat "$tmp/items.txt")" = "$(printf 'vidAAA\nvidBBB\nvidCCC\n')" ]

# 5. Logout clears token and login state.
"$tmp/podium-ytauth" logout >/dev/null
[ ! -e "$tmp/token.json" ]
[ ! -e "$tmp/login.json" ]

echo "test-ytauth: ok"
