#!/bin/sh
# reprise-assemble: the tracked RepriseOS release recipe, applied to the
# tracked iPod Classic 2.0.5 OS image, gives exactly the tracked reprise.bin,
# and every check in the tool refuses a recipe or input that does not match.
#
# The release inputs live in firmware/guest/classic-2.0.5/release/: the signed
# classic-manifest.json, its .sig, the OS recipe and data blobs (named by their
# SHA-256) and the RepriseOS release key (release-key.pem, Ed25519). The
# manifest signature is checked
# when this host's openssl can verify Ed25519; otherwise the test says so.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
guest="$root/firmware/guest/classic-2.0.5"
rel="$guest/release"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/assemble" "$root/firmware/poc/reprise-assemble.c"

# The manifest names the recipe and data this set carries.
eval "$(python3 -I - "$rel/classic-manifest.json" <<'EOF'
import json, sys
osos = json.load(open(sys.argv[1]))["components"]["osos"]
assert osos["format"] == "reprise-osos-recipe-v2", osos["format"]
print(f'recipe={osos["files"]["recipe"]} data={osos["files"]["data"]}')
EOF
)"
recipe="$rel/$recipe.blob"
data="$rel/$data.blob"
for f in "$recipe" "$data"; do
    name=$(basename "$f" .blob)
    got=$(python3 -I -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$f")
    [ "$got" = "$name" ] || { echo "FAIL $f hashes to $got"; exit 1; }
done

# The signature, when this openssl can check Ed25519.
openssl=""
for o in openssl /opt/homebrew/opt/openssl@3/bin/openssl /usr/local/opt/openssl@3/bin/openssl; do
    if command -v "$o" >/dev/null 2>&1 && "$o" version 2>/dev/null | grep -q '^OpenSSL 3'; then
        openssl=$o
        break
    fi
done
if [ -n "$openssl" ]; then
    "$openssl" pkeyutl -verify -pubin -inkey "$rel/release-key.pem" -rawin \
        -in "$rel/classic-manifest.json" -sigfile "$rel/classic-manifest.json.sig" >/dev/null ||
        { echo "FAIL manifest signature"; exit 1; }
    echo "signature: verified with the RepriseOS release key"
else
    echo "signature: not checked (no OpenSSL 3 on this host)"
fi

# The real assembly reproduces the tracked body byte for byte.
"$tmp/assemble" "$recipe" "$data" "$guest/osos.bin" "$tmp/out.bin" >/dev/null
cmp "$tmp/out.bin" "$guest/reprise.bin" || { echo "FAIL assembled body differs from reprise.bin"; exit 1; }

# Each mutation must be refused with the named reason, and write nothing.
refuse() { # $1 = reason text, $2 = recipe, $3 = data, $4 = osos
    rm -f "$tmp/bad.bin"
    if "$tmp/assemble" "$2" "$3" "$4" "$tmp/bad.bin" 2>"$tmp/err"; then
        echo "FAIL accepted: $1"; exit 1
    fi
    grep -q "$1" "$tmp/err" || { echo "FAIL want '$1', got: $(cat "$tmp/err")"; exit 1; }
    [ ! -e "$tmp/bad.bin" ] || { echo "FAIL wrote output for: $1"; exit 1; }
}
mutate() { # $1 = python statement on r, $2 = output path
    python3 -I - "$recipe" "$2" "$1" <<'EOF'
import json, sys
r = json.load(open(sys.argv[1]))
exec(sys.argv[3])
open(sys.argv[2], "w").write(json.dumps(r, separators=(",", ":")))
EOF
}

cp "$data" "$tmp/data"; printf 'x' >> "$tmp/data"
refuse "size does not match the recipe: the release data" "$recipe" "$tmp/data" "$guest/osos.bin"
cp "$guest/osos.bin" "$tmp/osos"; printf '\001' | dd of="$tmp/osos" bs=1 seek=4096 conv=notrunc 2>/dev/null
refuse "SHA-256 does not match the recipe: the 2.0.5 OS image" "$recipe" "$data" "$tmp/osos"
mutate 'r["future"] = 1' "$tmp/r1"
refuse "field this tool does not know" "$tmp/r1" "$data" "$guest/osos.bin"
mutate 'r["inputs"]["apple_loader"] = r["inputs"]["osos"]' "$tmp/r2"
refuse "inputs other than the 2.0.5 OS image" "$tmp/r2" "$data" "$guest/osos.bin"
mutate 'r["checks"][0]["hex"] = "%02x" % (int(r["checks"][0]["hex"][:2], 16) ^ 1) + r["checks"][0]["hex"][2:]' "$tmp/r3"
refuse "differs from what the recipe expects" "$tmp/r3" "$data" "$guest/osos.bin"
mutate 'r["segments"][1]["offset"] = 10**9' "$tmp/r4"
refuse "outside its source" "$tmp/r4" "$data" "$guest/osos.bin"
mutate 'r["relocations"] = {"rom": {"base": 0, "count": 1}}' "$tmp/r5"
refuse "relocations" "$tmp/r5" "$data" "$guest/osos.bin"
mutate 'r["output"]["bytes"] += 1' "$tmp/r6"
refuse "output size mismatch" "$tmp/r6" "$data" "$guest/osos.bin"
mutate 'r["interface"] = "classic7g-file-v3"' "$tmp/r7"
refuse "unsupported recipe" "$tmp/r7" "$data" "$guest/osos.bin"

# --files reads a component of the manifest for the shell updater.
"$tmp/assemble" --files "$rel/classic-manifest.json" osos > "$tmp/files"
grep -qx "format reprise-osos-recipe-v2" "$tmp/files" &&
    grep -qx "recipe $(basename "$recipe" .blob)" "$tmp/files" ||
    { echo "FAIL --files osos: $(cat "$tmp/files")"; exit 1; }
if "$tmp/assemble" --files "$rel/classic-manifest.json" extensions >/dev/null 2>&1; then
    echo "FAIL --files accepted a missing component"; exit 1
fi

echo "test-reprise-assemble: PASS"
