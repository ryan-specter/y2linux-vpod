#!/bin/sh
# test-publish-flavour-roms: black-box host test for tools/publish-flavour-roms.sh.
#
# Uses synthetic .zip fixtures and a stub gh binary in PATH (no network calls
# and no writes to the repository tree).
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_root=$(CDPATH= cd -- "$here/../../.." && pwd)
real_tool=$repo_root/tools/publish-flavour-roms.sh

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

fail() {
    echo "FAIL: $*" >&2
    if [ -n "${STUB_GH_LOG:-}" ] && [ -s "${STUB_GH_LOG:-}" ]; then
        echo "--- stub gh log ---" >&2
        cat "$STUB_GH_LOG" >&2
    fi
    exit 1
}

[ -f "$real_tool" ] || fail "missing $real_tool"

# Create stub gh in an isolated bin dir.
stub_bin=$tmp/bin
mkdir -p "$stub_bin"
cat > "$stub_bin/gh" <<'EOF'
#!/bin/sh
set -eu
log=${STUB_GH_LOG:?}
cap=${STUB_GH_CAPTURE:-}
fail_on=${STUB_GH_FAIL_ON:-}

# Record one tab-free line per invocation for deterministic grep checks.
line=""
for arg in "$@"; do
    if [ -z "$line" ]; then
        line=$arg
    else
        line="$line $arg"
    fi
done
printf '%s\n' "$line" >> "$log"

if [ -n "$fail_on" ]; then
    case "$line" in
        "$fail_on"*)
            echo "stub gh: forced failure on $fail_on" >&2
            exit 1
            ;;
    esac
fi

if [ "${1:-}" = "release" ] && [ "${2:-}" = "upload" ] && [ -n "$cap" ]; then
    repo=""
    prev=""
    for arg in "$@"; do
        if [ "$prev" = "-R" ] || [ "$prev" = "--repo" ]; then
            repo=$arg
            prev=""
            continue
        fi
        case "$arg" in
            -R|--repo) prev=$arg ;;
            -R*) repo=${arg#-R} ;;
            --repo=*) repo=${arg#--repo=} ;;
        esac
    done
    safe_repo=$(printf '%s' "${repo:-unknown}" | tr '/' '_')
    dest="$cap/$safe_repo"
    mkdir -p "$dest"
    for arg in "$@"; do
        case "$arg" in
            */rom_y2.zip|rom_y2.zip|*/SHA256SUMS|SHA256SUMS)
                [ -f "$arg" ] && cp "$arg" "$dest/$(basename -- "$arg")"
                ;;
        esac
    done
fi
exit 0
EOF
chmod 755 "$stub_bin/gh"

PATH="$stub_bin:$PATH"
export PATH

export FLASHED_ROMS="$tmp/flashed-roms.txt"       # zips that ran on a Y2
make_fixture_zip() {
    z_path=$1
    z_payload=$2
    z_src=$tmp/payload
    mkdir -p "$z_src"
    printf '%s\n' "$z_payload" > "$z_src/marker.txt"
    (cd "$z_src" && zip -q "$z_path" marker.txt)
    echo "$(shasum -a 256 "$z_path" | awk '{print $1}')  test" >> "$FLASHED_ROMS"
}

populate_out_dir() {
    p_dir=$1
    p_rev=${2:-r1}
    mkdir -p "$p_dir"
    make_fixture_zip "$p_dir/RepriseOS-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "reprise-$p_rev"
    make_fixture_zip "$p_dir/Rockbox-6G-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "rockbox-$p_rev"
    make_fixture_zip "$p_dir/PodBox-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "podbox-$p_rev"
    make_fixture_zip "$p_dir/RockPod-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "rockpod-$p_rev"
    make_fixture_zip "$p_dir/iPod-Classic-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "classic-$p_rev"
    make_fixture_zip "$p_dir/Iridium-1.0.0-beta.9.3.71-$p_rev-first-flash.zip" "iridium-$p_rev"
}

reset_stub() {
    STUB_GH_LOG=$tmp/gh.log
    STUB_GH_CAPTURE=$tmp/capture
    STUB_GH_FAIL_ON=""
    rm -rf "$STUB_GH_LOG" "$STUB_GH_CAPTURE"
    : > "$STUB_GH_LOG"
    mkdir -p "$STUB_GH_CAPTURE"
    export STUB_GH_LOG STUB_GH_CAPTURE STUB_GH_FAIL_ON
}

has_gh_line() {
    awk -v p1="$1" -v p2="${2:-}" -v p3="${3:-}" -v p4="${4:-}" -v p5="${5:-}" '
        {
            if (index($0, p1) && (!p2 || index($0, p2)) && (!p3 || index($0, p3)) &&
                (!p4 || index($0, p4)) && (!p5 || index($0, p5))) {
                found = 1; exit
            }
        }
        END { exit(found ? 0 : 1) }
    ' "$STUB_GH_LOG"
}

assert_uploaded_repo() {
    a_repo=$1
    a_tag=$2
    a_zip=$3
    safe=$(printf '%s' "$a_repo" | tr '/' '_')
    cap_dir="$STUB_GH_CAPTURE/$safe"
    [ -f "$cap_dir/rom_y2.zip" ] || fail "missing captured rom_y2.zip for $a_repo"
    [ -f "$cap_dir/SHA256SUMS" ] || fail "missing captured SHA256SUMS for $a_repo"
    want_sha=$(shasum -a 256 "$a_zip" | awk '{print $1}')
    got_sha=$(shasum -a 256 "$cap_dir/rom_y2.zip" | awk '{print $1}')
    [ "$want_sha" = "$got_sha" ] || fail "rom_y2.zip sha mismatch for $a_repo: $got_sha != $want_sha"
    (cd "$cap_dir" && shasum -a 256 -c SHA256SUMS >/dev/null 2>&1) ||
        fail "SHA256SUMS verification failed for $a_repo"
    has_gh_line "release upload " "$a_tag" "rom_y2.zip" "SHA256SUMS" "-R $a_repo" ||
        fail "missing gh release upload log for $a_repo $a_tag"
    has_gh_line "release delete-asset " "$a_tag" "updater.png" "-R $a_repo" ||
        fail "missing updater.png delete-asset call for $a_repo $a_tag"
    has_gh_line "release delete-asset " "$a_tag" "updater.jpg" "-R $a_repo" ||
        fail "missing updater.jpg delete-asset call for $a_repo $a_tag"
}

# --- 1. --help exits 0 without requiring default dir or calling gh --------
ws_empty=$tmp/ws_empty
mkdir -p "$ws_empty/tools"
cp "$real_tool" "$ws_empty/tools/publish-flavour-roms.sh"
chmod 755 "$ws_empty/tools/publish-flavour-roms.sh"
reset_stub
sh "$ws_empty/tools/publish-flavour-roms.sh" --help > "$tmp/help.out" 2>&1 || fail "--help exited non-zero"
[ ! -s "$STUB_GH_LOG" ] || fail "--help invoked gh"

# --- 2. Default dir fallback (firmware/out/first-install-t58u in temp ws) ---
ws=$tmp/ws
mkdir -p "$ws/tools"
cp "$real_tool" "$ws/tools/publish-flavour-roms.sh"
chmod 755 "$ws/tools/publish-flavour-roms.sh"
populate_out_dir "$ws/firmware/out/first-install-t58u" r1

reset_stub
sh "$ws/tools/publish-flavour-roms.sh" --only podbox-vpod > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "default-dir run failed"
}
assert_uploaded_repo y1-community/podbox-vpod 26.12.19 "$ws/firmware/out/first-install-t58u/PodBox-1.0.0-beta.9.3.71-r1-first-flash.zip"
upload_count=$(grep -c '^release upload ' "$STUB_GH_LOG" || :)
[ "$upload_count" = 1 ] || fail "expected 1 upload with --only podbox-vpod, got $upload_count"

# Missing default dir fails cleanly with 0 gh calls.
reset_stub
if sh "$ws_empty/tools/publish-flavour-roms.sh" > "$tmp/out" 2>&1; then
    fail "missing default dir unexpectedly succeeded"
fi
[ ! -s "$STUB_GH_LOG" ] || fail "missing default dir invoked gh"

# --- 3. --dir DIR + dynamic revision + --mirrors (6 uploads, 3 mirrors) -----
custom=$tmp/custom-out
populate_out_dir "$custom" r2

reset_stub
sh "$real_tool" --dir "$custom" --mirrors > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--dir --mirrors run failed"
}
assert_uploaded_repo y1-community/repriseos-vpod 0.5.5 "$custom/RepriseOS-1.0.0-beta.9.3.71-r2-first-flash.zip"
assert_uploaded_repo ryan-specter/Y2-Rockbox 4.0 "$custom/Rockbox-6G-1.0.0-beta.9.3.71-r2-first-flash.zip"
assert_uploaded_repo y1-community/podbox-vpod 26.12.19 "$custom/PodBox-1.0.0-beta.9.3.71-r2-first-flash.zip"
assert_uploaded_repo y1-community/rockpod-vpod 5.5 "$custom/RockPod-1.0.0-beta.9.3.71-r2-first-flash.zip"
assert_uploaded_repo y1-community/ipod-classic-vpod 2.0.5 "$custom/iPod-Classic-1.0.0-beta.9.3.71-r2-first-flash.zip"
assert_uploaded_repo ryan-specter/y2linux-vpod 0.9.0 "$custom/Iridium-1.0.0-beta.9.3.71-r2-first-flash.zip"

mirror_count=$(grep -c '^workflow run ' "$STUB_GH_LOG" || :)
[ "$mirror_count" = 3 ] || fail "expected exactly 3 mirror workflow runs, got $mirror_count"
for m in repriseos-vpod-mirror rockbox-vpod-mirror y2linux-vpod-mirror; do
    has_gh_line "workflow run " "mirror.yml" "-R y1-community/$m" "-f force=true" ||
        fail "missing workflow run for y1-community/$m"
done
for nm in podbox-vpod-mirror rockpod-vpod-mirror ipod-classic-vpod-mirror; do
    if grep -q "$nm" "$STUB_GH_LOG"; then
        fail "unexpected mirror dispatch for non-mirror repo $nm"
    fi
done

# --- 4. --no-mirrors skips all mirror workflow dispatches -------------------
reset_stub
sh "$real_tool" --dir "$custom" --no-mirrors > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--dir --no-mirrors run failed"
}
upload_count=$(grep -c '^release upload ' "$STUB_GH_LOG" || :)
[ "$upload_count" = 6 ] || fail "expected 6 uploads with --no-mirrors, got $upload_count"
mirror_count=$(grep -c '^workflow run ' "$STUB_GH_LOG" || :)
[ "$mirror_count" = 0 ] || fail "expected 0 mirror runs with --no-mirrors, got $mirror_count"

# --- 5. --only filtering + --notes-dir release edit -------------------------
notes=$tmp/notes
mkdir -p "$notes"
printf '%s\n' 'Preview development build. Not a finished release.' \
    'You are testing a brand new emulator.' \
    'GitHub: https://github.com/ryan-specter/y2linux-vpod/issues/new' \
    'Discord: https://discord.gg/zHrT2zrcek' > "$notes/repriseos-vpod.md"
printf '%s\n' 'Preview development build. Not a finished release.' \
    'You are testing a brand new emulator.' \
    'GitHub: https://github.com/ryan-specter/y2linux-vpod/issues/new' \
    'Discord: https://discord.gg/zHrT2zrcek' > "$notes/y2linux-vpod.md"

reset_stub
sh "$real_tool" --dir "$custom" --only repriseos-vpod --notes-dir "$notes" --mirrors > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--only repriseos-vpod --notes-dir failed"
}
upload_count=$(grep -c '^release upload ' "$STUB_GH_LOG" || :)
[ "$upload_count" = 1 ] || fail "expected 1 upload for --only repriseos-vpod, got $upload_count"
mirror_count=$(grep -c '^workflow run ' "$STUB_GH_LOG" || :)
[ "$mirror_count" = 1 ] || fail "expected 1 mirror run for --only repriseos-vpod, got $mirror_count"
has_gh_line "workflow run " "mirror.yml" "-R y1-community/repriseos-vpod-mirror" "-f force=true" ||
    fail "wrong mirror repo dispatched for repriseos-vpod"
has_gh_line "release edit " "0.5.5" "-R y1-community/repriseos-vpod" "--notes-file $notes/repriseos-vpod.md" ||
    fail "missing gh release edit --notes-file call for repriseos-vpod"

# Missing note file for an existing flavour skips release edit without error.
reset_stub
sh "$real_tool" --dir "$custom" --only podbox-vpod --notes-dir "$notes" > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--only podbox-vpod with absent note file failed"
}
if grep -q '^release edit ' "$STUB_GH_LOG"; then
    fail "unexpected gh release edit when podbox-vpod.md is absent"
fi

# Notes that do not say how to report an issue are refused before any gh call.
bad_notes=$tmp/bad-notes
mkdir -p "$bad_notes"
printf '%s\n' 'Preview development build. Not a finished release.' \
    'Test notes without the reporting block.' > "$bad_notes/podbox-vpod.md"
reset_stub
if sh "$real_tool" --dir "$custom" --only podbox-vpod --notes-dir "$bad_notes" > "$tmp/out" 2>&1; then
    fail "notes without the reporting block were accepted"
fi
grep -q "brand new emulator" "$tmp/out" || fail "no reason for the notes refusal"
[ ! -s "$STUB_GH_LOG" ] || fail "bad notes invoked gh"

# --- 6. --dry-run validates without calling gh ------------------------------
reset_stub
sh "$real_tool" --dir "$custom" --notes-dir "$notes" --mirrors --dry-run > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--dry-run failed"
}
[ ! -s "$STUB_GH_LOG" ] || fail "--dry-run invoked gh"

# --- 6b. a zip nobody has flashed to a Y2 is refused before any gh call -----
: > "$STUB_GH_LOG"
if FLASHED_ROMS=/dev/null sh "$real_tool" --dir "$custom" --no-mirrors > "$tmp/out" 2>&1; then
    fail "an unflashed zip was published"
fi
grep -q "has not been flashed to a Y2 yet" "$tmp/out" || fail "no reason for the refusal"
[ ! -s "$STUB_GH_LOG" ] || fail "an unflashed zip invoked gh"

# --- 6c. --allow-unflashed waives the flash gate (owner waiver) -------------
reset_stub
FLASHED_ROMS=/dev/null sh "$real_tool" --dir "$custom" --only podbox-vpod --no-mirrors \
    --allow-unflashed > "$tmp/out" 2>&1 || {
    cat "$tmp/out" >&2
    fail "--allow-unflashed run failed"
}
assert_uploaded_repo y1-community/podbox-vpod 26.12.19 "$custom/PodBox-1.0.0-beta.9.3.71-r2-first-flash.zip"
upload_count=$(grep -c '^release upload ' "$STUB_GH_LOG" || :)
[ "$upload_count" = 1 ] || fail "expected 1 upload with --allow-unflashed, got $upload_count"
grep -q "warning: y1-community/podbox-vpod 26.12.19 is published without a Y2 flash line" "$tmp/out" ||
    fail "missing owner-waiver warning for --allow-unflashed"

# --- 7. Error cases: missing dir, missing zip, ambiguous multi-match zip ----
reset_stub
if sh "$real_tool" --dir "$tmp/no-such-dir" > "$tmp/out" 2>&1; then
    fail "missing --dir unexpectedly succeeded"
fi
[ ! -s "$STUB_GH_LOG" ] || fail "missing --dir invoked gh"

missing_zip_dir=$tmp/missing-zip
populate_out_dir "$missing_zip_dir" r1
rm -f "$missing_zip_dir"/PodBox-*-first-flash.zip
reset_stub
if sh "$real_tool" --dir "$missing_zip_dir" --only podbox-vpod > "$tmp/out" 2>&1; then
    fail "missing zip unexpectedly succeeded"
fi
[ ! -s "$STUB_GH_LOG" ] || fail "missing zip invoked gh"

ambig_dir=$tmp/ambig
populate_out_dir "$ambig_dir" r1
make_fixture_zip "$ambig_dir/RepriseOS-1.0.0-beta.9.3.71-r2-first-flash.zip" "reprise-r2"
reset_stub
if sh "$real_tool" --dir "$ambig_dir" --only repriseos-vpod > "$tmp/out" 2>&1; then
    fail "ambiguous multi-match zip unexpectedly succeeded"
fi
[ ! -s "$STUB_GH_LOG" ] || fail "ambiguous multi-match zip invoked gh"

# --- 8. Error propagation from stub gh release upload and workflow run ------
reset_stub
STUB_GH_FAIL_ON="release upload"
export STUB_GH_FAIL_ON
if sh "$real_tool" --dir "$custom" --only repriseos-vpod --no-mirrors > "$tmp/out" 2>&1; then
    fail "release upload failure did not propagate"
fi

reset_stub
STUB_GH_FAIL_ON="workflow run"
export STUB_GH_FAIL_ON
if sh "$real_tool" --dir "$custom" --only repriseos-vpod --mirrors > "$tmp/out" 2>&1; then
    fail "workflow run failure did not propagate"
fi

echo "test-publish-flavour-roms: PASS (default/dir, --only, sha256, delete-asset, notes, mirrors, dry-run, errors)"
