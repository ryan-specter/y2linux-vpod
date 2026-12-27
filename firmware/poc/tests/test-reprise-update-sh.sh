#!/bin/sh
# iridium-reprise-update.sh against the real v0.5.5 release files, with the
# network and the vPod volume stubbed:
#  - --update builds the body on the player from the release's OS recipe and
#    the kept 2.0.5 image, installs it in /data (old body kept as .prev) and on
#    the volume, keeps the release files, and installs no extension files
#    (0.5.5 ships none, so the volume's set stays), keeps the release's
#    extension-defaults policy and asks the catalog to apply it;
#  - a manifest whose signature does not match is refused before anything
#    changes;
#  - --assemble rebuilds the body from the kept release and hands over to
#    the sync tool.
# Needs OpenSSL 3 (Ed25519 pkeyutl); skips with a message when it is absent.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
guest_src="$root/firmware/guest/classic-2.0.5"
tool="$root/firmware/poc/iridium-reprise-update.sh"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

openssl=""
for o in openssl /opt/homebrew/opt/openssl@3/bin/openssl /usr/local/opt/openssl@3/bin/openssl; do
    if command -v "$o" >/dev/null 2>&1 && "$o" version 2>/dev/null | grep -q '^OpenSSL [3-9]'; then
        openssl=$(command -v "$o")
        break
    fi
done
if [ -z "$openssl" ]; then
    echo "test-reprise-update-sh: SKIP (no OpenSSL 3 for Ed25519)"
    exit 0
fi

mkdir -p "$tmp/bin" "$tmp/guest" "$tmp/vol/Reprise/Extensions" "$tmp/net"
ln -s "$openssl" "$tmp/bin/openssl"
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/bin/reprise-assemble" "$root/firmware/poc/reprise-assemble.c"

# The release zip as published: manifest.json, its .sig and the blobs.
rel="$guest_src/release"
mkdir -p "$tmp/zip"
cp "$rel/classic-manifest.json" "$tmp/zip/manifest.json"
cp "$rel/classic-manifest.json.sig" "$tmp/zip/manifest.json.sig"
cp "$rel"/*.blob "$tmp/zip/"
(cd "$tmp/zip" && zip -qX "$tmp/net/repriseos-classic.zip" ./*)

# curl: the API fails (as when rate-limited), the redirect names v0.5.5 and
# the asset URL serves the zip above.
cat > "$tmp/bin/curl" <<EOF
#!/bin/sh
out=""; url=""; head=0; eff=0
while [ \$# -gt 0 ]; do
    case "\$1" in
        -o) out=\$2; shift ;;
        -w) eff=1; shift ;;
        -sIL|-I) head=1 ;;
        --connect-timeout|--max-time) shift ;;
        http*) url=\$1 ;;
    esac
    shift
done
case "\$url" in *api.github.com*) exit 22 ;; esac
if [ "\$eff" = 1 ]; then echo "https://github.com/RepriseOS/repriseos/releases/tag/v0.5.5"; exit 0; fi
if [ "\$head" = 1 ]; then echo "content-length: \$(wc -c < "$tmp/net/repriseos-classic.zip")"; exit 0; fi
case "\$url" in */v0.5.5/repriseos-classic.zip) cp "$tmp/net/repriseos-classic.zip" "\$out" ;; *) exit 22 ;; esac
EOF
# iridium-vpod: mount copies the fake volume in, umount copies it back.
cat > "$tmp/bin/iridium-vpod" <<EOF
#!/bin/sh
case "\$1" in
    mount) cp -R "$tmp/vol/." "\$2/" ;;
    umount) rm -rf "$tmp/vol" && mkdir -p "$tmp/vol" && cp -R "\$2/." "$tmp/vol/" && rm -rf "\$2"/* ;;
esac
EOF
cat > "$tmp/bin/sync-stub" <<EOF
#!/bin/sh
echo "sync \$*" > "$tmp/sync-called"
EOF
cat > "$tmp/bin/catalog-stub" <<EOF
#!/bin/sh
echo "\$@" >> "$tmp/catalog-args"
if [ "\$1" = defaults ]; then cp "\$2" "$tmp/catalog-policy"; fi
EOF
chmod 755 "$tmp/bin/curl" "$tmp/bin/iridium-vpod" "$tmp/bin/sync-stub" "$tmp/bin/catalog-stub"

# The player's /data/podium/guest/classic as an image stages it, with an older
# body in place so the replacement is visible.
cp "$guest_src/osos.bin" "$tmp/guest/osos-2.0.5.body"
cp "$rel/release-key.pem" "$tmp/guest/repriseos-release.pem"
printf 'old body' > "$tmp/guest/reprise.bin"
printf 'kept' > "$tmp/vol/Reprise/Extensions/wifi.rvx"

run() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_CLASSIC_GUEST="$tmp/guest" \
        IRIDIUM_REPRISE_BODY="$tmp/guest/reprise.bin" IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" \
        IRIDIUM_REPRISE_SYNC="$tmp/bin/sync-stub" IRIDIUM_FETCH="$root/firmware/poc/iridium-fetch" \
        IRIDIUM_EXTENSION_TOOL="$tmp/bin/catalog-stub" sh "$tool" "$@"
}
fail() { echo "FAIL $*"; exit 1; }

# A manifest that is not the signed one is refused, and nothing changes.
cp "$tmp/net/repriseos-classic.zip" "$tmp/good.zip"
mkdir -p "$tmp/badzip" && cp "$tmp/zip"/* "$tmp/badzip/"
sed 's/"0.5.5"/"0.5.6"/' "$tmp/zip/manifest.json" > "$tmp/badzip/manifest.json"
rm -f "$tmp/net/repriseos-classic.zip"
(cd "$tmp/badzip" && zip -qX "$tmp/net/repriseos-classic.zip" ./*)
if run --update > "$tmp/out" 2> "$tmp/err"; then fail "accepted a manifest with a bad signature"; fi
grep -q "not signed by RepriseOS" "$tmp/err" || fail "bad-signature reason: $(cat "$tmp/err")"
[ "$(cat "$tmp/guest/reprise.bin")" = "old body" ] || fail "body changed on a refused update"
cp "$tmp/good.zip" "$tmp/net/repriseos-classic.zip"

# The update builds the release body on the player.
run --update > "$tmp/out" 2> "$tmp/err" || fail "--update: $(cat "$tmp/err")"
cmp -s "$tmp/guest/reprise.bin" "$guest_src/reprise.bin" || fail "body is not the release body"
[ "$(cat "$tmp/guest/reprise.bin.prev")" = "old body" ] || fail "old body not kept as .prev"
cmp -s "$tmp/vol/Reprise/Firmware/reprise.bin" "$guest_src/reprise.bin" || fail "volume body not installed"
[ "$(cat "$tmp/vol/Reprise/reprise-version")" = "v0.5.5" ] || fail "release marker"
[ "$(cat "$tmp/vol/Reprise/Extensions/wifi.rvx")" = "kept" ] || fail "seeded extension not kept"
[ "$(ls "$tmp/vol/Reprise/Extensions" | wc -l | tr -d ' ')" = 1 ] || fail "extension files from a release that ships none: $(ls "$tmp/vol/Reprise/Extensions")"
cmp -s "$tmp/guest/release/classic-manifest.json" "$rel/classic-manifest.json" || fail "release files not kept"
grep -q "^ok	repriseOS v0.5.5 installed (body built on the player" "$tmp/out" || fail "result line: $(tail -1 "$tmp/out")"

# --assemble rebuilds a damaged body from the kept release.
printf 'damaged' > "$tmp/guest/reprise.bin"
run --assemble > "$tmp/out" 2> "$tmp/err" || fail "--assemble: $(cat "$tmp/err")"
cmp -s "$tmp/guest/reprise.bin" "$guest_src/reprise.bin" || fail "--assemble body"
grep -q "sync apply" "$tmp/sync-called" || fail "--assemble did not hand over to the sync tool"

# Unreachable release server: --update names a cause, --seed still installs
# the packaged set (onboarding Skip / Use this version).
printf 'kept-body' > "$tmp/guest/reprise.bin"
cat > "$tmp/bin/curl" <<'EOF'
#!/bin/sh
exit 22
EOF
chmod 755 "$tmp/bin/curl"
if run --update > "$tmp/out" 2> "$tmp/err"; then fail "unreachable server accepted --update"; fi
grep -q "could not reach the RepriseOS release server" "$tmp/err" &&
    fail "generic release-server error is still shown: $(cat "$tmp/err")"
grep -Eq "Wi-Fi is not connected|cannot reach the internet|release server could not be reached|update listing is empty|download failed" "$tmp/err" ||
    fail "unreachable --update did not name the cause: $(cat "$tmp/err")"
[ "$(cat "$tmp/guest/reprise.bin")" = "kept-body" ] || fail "body changed after a failed --update"
rm -f "$tmp/sync-called"
run --seed > "$tmp/out" 2> "$tmp/err" || fail "--seed after unreachable server: $(cat "$tmp/err")"
grep -q "sync apply" "$tmp/sync-called" || fail "--seed did not install the packaged set"

# A listing that answers with no tag is not a Wi-Fi error.
cat > "$tmp/bin/curl" <<EOF
#!/bin/sh
out=""; url=""; eff=0
while [ \$# -gt 0 ]; do
    case "\$1" in
        -o) out=\$2; shift ;;
        -w) eff=1; shift ;;
        --connect-timeout|--max-time) shift ;;
        http*) url=\$1 ;;
    esac
    shift
done
case "\$url" in *api.github.com*) echo '{}' > "\$out"; exit 0 ;; esac
if [ "\$eff" = 1 ]; then echo "https://github.com/RepriseOS/repriseos/releases/latest"; exit 0; fi
exit 22
EOF
chmod 755 "$tmp/bin/curl"
if run --update > "$tmp/out" 2> "$tmp/err"; then fail "empty listing accepted --update"; fi
grep -q "update listing is empty" "$tmp/err" || fail "empty listing reason: $(cat "$tmp/err")"

echo "test-reprise-update-sh: PASS"
