#!/bin/sh
# test-wave1.sh — wave 1 evidence for the Linux desktop host, beside the
# host's own --self-test (which covers Gaming Extras, MPRIS, the sleep lock,
# Play's silent boot + exit return and the usb-debug seed):
#   1. vpod-install-ctl writes numeric install progress for the host;
#   2. `make stage` runs tools/check-bundle.py on the artifact (direct and
#      store), and a store stage carries store-copy.json and no catalog.
# Runs on the build machine; the payloads and the bundling tools are fixtures
# because a sparse platform worktree has no firmware images in it.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-linux-wave1.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL $1"; exit 1; }
ok() { echo "ok   $1"; }

# ---- 1. numeric install progress from vpod-install-ctl ----------------------
data="$tmp/data"
drive="$tmp/drive"
mkdir -p "$data/staged" "$drive"
printf 'rvx-payload\n' > "$data/staged/equalizer.rvx"
cat > "$data/staged/equalizer.json" <<'JSON'
{"id": "equalizer", "kind": "extension", "action": "install", "payload": "PAYLOAD", "name": "Equalizer"}
JSON
sed -i.bak "s|PAYLOAD|$data/staged/equalizer.rvx|" "$data/staged/equalizer.json"
progress_file="$tmp/progress"
VPOD_DATA_DIR="$data" VPOD_PROGRESS_FILE="$progress_file" \
    "$here/vpod-install-ctl" --apply "$drive" >/dev/null
[ -f "$drive/Reprise/Extensions/equalizer.rvx" ] || fail "apply did not install the staged extension"
[ -f "$progress_file" ] || fail "vpod-install-ctl wrote no progress file"
last=$(tail -n 1 "$progress_file")
# The shared record is "<pct>\t<phase>\t<done>\t<total>\t<eta>"; the apply
# carries no byte counts, so the numeric fields stay -1 (docs/INSTALL-PROGRESS.md).
[ "$last" = "$(printf '100\tDONE\t-1\t-1\t-1')" ] || fail "progress did not finish at 100 DONE (got: $last)"
ok "install progress file reports 100 DONE after --apply"

# without VPOD_PROGRESS_FILE the tool stays exactly as it was (no file written)
data2="$tmp/data2"
drive2="$tmp/drive2"
mkdir -p "$data2/staged" "$drive2"
printf 'rvx-payload\n' > "$data2/staged/one.rvx"
cat > "$data2/staged/one.json" <<JSON
{"id": "one", "kind": "extension", "action": "install", "payload": "$data2/staged/one.rvx", "name": "One"}
JSON
VPOD_DATA_DIR="$data2" "$here/vpod-install-ctl" --apply "$drive2" >/dev/null
[ -f "$drive2/Reprise/Extensions/one.rvx" ] || fail "apply failed without a progress file"
ok "install-ctl works with no progress file (behaviour unchanged)"

# ---- 2. the store/direct artifact goes through check-bundle.py --------------
bundle="$root/tools/check-bundle.py"
policy="$root/tools/bundle-policy.json"
if [ ! -f "$bundle" ] || [ ! -f "$policy" ]; then
    # the shared bundling tools are not on this branch yet (bundling owner
    # VPOD-96); use the integration tree beside the worktree when it has them.
    for alt in "$root/../.."; do
        if [ -f "$alt/tools/check-bundle.py" ] && [ -f "$alt/tools/bundle-policy.json" ]; then
            bundle="$alt/tools/check-bundle.py"
            policy="$alt/tools/bundle-policy.json"
        fi
    done
fi
if [ ! -f "$bundle" ] || [ ! -f "$policy" ]; then
    echo "skip bundle check: tools/check-bundle.py is not reachable from $root"
    exit 0
fi

fixture="$tmp/payload"
mkdir -p "$fixture/firmware/guest/classic-2.0.5/extensions" \
         "$fixture/firmware/.cache/rockbox/forks/rockpod-6g" \
         "$fixture/firmware/.cache/rockbox/forks/podbox-6g" \
         "$fixture/firmware/.cache/classic/qemu" \
         "$fixture/firmware/poc/games" "$fixture/tools"
head -c 1100000 /dev/zero > "$fixture/firmware/guest/classic-2.0.5/reprise.bin"
head -c 1100000 /dev/zero > "$fixture/firmware/guest/classic-2.0.5/osos.bin"
i=1; while [ "$i" -le 12 ]; do head -c 2000 /dev/zero > "$fixture/firmware/guest/classic-2.0.5/extensions/ext$i.rvx"; i=$((i+1)); done
head -c 600000 /dev/zero > "$fixture/firmware/.cache/rockbox/rockbox.bin"
head -c 600000 /dev/zero > "$fixture/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin"
head -c 600000 /dev/zero > "$fixture/firmware/.cache/rockbox/forks/podbox-6g/rockbox.bin"
head -c 2000 /dev/zero > "$fixture/firmware/poc/games/catalog-clickwheel.tsv"
head -c 11000000 /dev/zero > "$fixture/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
cp "$(dirname "$policy")/store-copy.json" "$fixture/tools/store-copy.json" 2>/dev/null || true
cat > "$fixture/tools/games-preinstall" <<'SH'
#!/bin/sh
# fixture: the real tool stages games/reprise; here it writes the same shape.
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --out) out="$2"; shift 2 ;;
        *) shift ;;
    esac
done
mkdir -p "$out"
for g in 2048 bounce dice doom gravity-defied invadrox spacerocks freedoom; do
    head -c 1200000 /dev/zero > "$out/$g.zip"
done
exit 0
SH
chmod +x "$fixture/tools/games-preinstall"

# the stage carries the Linux runner binary; this Mac build machine cannot
# compile it, so the stage test uses a placeholder with the same file name
fake_runner="$tmp/fake-runner"
printf 'runner\n' > "$fake_runner"

stage_direct="$tmp/stage-direct"
make -C "$here" stage STAGE_DIR="$stage_direct" PAYLOAD_ROOT="$fixture" \
     RUNNER_BIN="$fake_runner" \
     CHECK_BUNDLE="$bundle" BUNDLE_POLICY="$policy" STORE_BUILD=0 \
     >"$tmp/stage-direct.log" 2>&1 || { cat "$tmp/stage-direct.log"; fail "direct stage or bundle check failed"; }
[ -f "$stage_direct/usr/share/vpod/reprise.bin" ] || fail "direct stage has no reprise body"
[ -f "$stage_direct/usr/share/vpod/catalog-clickwheel.tsv" ] || fail "direct stage has no click-wheel catalog"
ok "direct stage passes tools/check-bundle.py"

stage_store="$tmp/stage-store"
make -C "$here" stage STAGE_DIR="$stage_store" PAYLOAD_ROOT="$fixture" \
     RUNNER_BIN="$fake_runner" \
     CHECK_BUNDLE="$bundle" BUNDLE_POLICY="$policy" STORE_BUILD=1 \
     >"$tmp/stage-store.log" 2>&1 || { cat "$tmp/stage-store.log"; fail "store stage or bundle check failed"; }
[ -f "$stage_store/usr/share/vpod/store-copy.json" ] || fail "store stage has no store-copy.json"
[ ! -f "$stage_store/usr/share/vpod/catalog-clickwheel.tsv" ] || fail "store stage shipped the click-wheel catalog"
[ -f "$stage_store/usr/share/vpod/reprise.bin" ] || fail "store stage dropped the shared firmware payload set"
ok "store stage passes the store check (store-copy present, no catalog)"

# a store artifact that leaks a click-wheel catalog must fail the check
cp "$fixture/firmware/poc/games/catalog-clickwheel.tsv" "$stage_store/usr/share/vpod/catalog-clickwheel.tsv"
if make -C "$here" bundle-check STAGE_DIR="$stage_store" CHECK_BUNDLE="$bundle" \
        BUNDLE_POLICY="$policy" STORE_BUILD=1 >"$tmp/store-bad.log" 2>&1; then
    fail "store check accepted a click-wheel catalog in a store artifact"
fi
ok "store check refuses a click-wheel catalog in a store artifact"

echo "test-wave1: PASS"
