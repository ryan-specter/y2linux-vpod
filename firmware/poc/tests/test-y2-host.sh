#!/bin/sh
# The Y2-host marker keeps the same extension files safe on a real Classic:
#  - host.c reads the marker in the extension's data folder: "1\n" means Y2,
#    a missing file or any other content means a real iPod Classic;
#  - iridium-reprise-sync writes the marker for each host extension on a Y2
#    volume, both on a fresh install and when the set is already up to date;
#  - extensions without a host channel, such as Folder Sync, get no marker.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

# ---- host.c against a fake RV file API -----------------------------------
mkdir -p "$tmp/fake"
cat > "$tmp/fake/rv_api.h" <<'EOF'
#include <stdint.h>
typedef struct rv_extension *rv_extension_handle;
struct rv_file { int open; };
enum { RV_OK = 0, RV_NOT_FOUND = 6, RV_FILE_READ = 1 };
int rv_file_open(rv_extension_handle self, const char *path, int mode,
                 struct rv_file **file);
int rv_file_read(rv_extension_handle self, struct rv_file *file, void *buf,
                 uint32_t len, uint32_t *got);
int rv_file_close(rv_extension_handle self, struct rv_file *file);
EOF
cat > "$tmp/host_test.c" <<'EOF'
#include <assert.h>
#include <string.h>
#include "host.h"

static const char *data;
static uint32_t left;
static struct rv_file file = {0};

int rv_file_open(rv_extension_handle self, const char *path, int mode,
                 struct rv_file **out)
{
    (void)self;
    if (!data)
        return RV_NOT_FOUND;
    assert(path && strcmp(path, ".y2") == 0 && mode == RV_FILE_READ);
    *out = &file;
    return RV_OK;
}

int rv_file_read(rv_extension_handle self, struct rv_file *f, void *buf,
                 uint32_t len, uint32_t *got)
{
    (void)self;
    (void)f;
    if (left < len)
        len = left;
    memcpy(buf, data, len);
    data += len;
    left -= len;
    *got = len;
    return RV_OK;
}

int rv_file_close(rv_extension_handle self, struct rv_file *f)
{
    (void)self;
    (void)f;
    return RV_OK;
}

static void fixture(const char *s)
{
    data = s;
    left = s ? (uint32_t)strlen(s) : 0;
}

int main(void)
{
    assert(host_here() == 0);
    fixture(NULL);
    assert(host_init((rv_extension_handle)1) == 0 && !host_here());
    fixture("0\n");
    assert(host_init((rv_extension_handle)1) == 0 && !host_here());
    fixture("1\n");
    assert(host_init((rv_extension_handle)1) == 1 && host_here());
    fixture("1\n");
    assert(host_init(0) == 0 && !host_here());
    return 0;
}
EOF
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$tmp/fake" \
    -I"$root/repriseOS-extensions/extensions/shared" \
    -o "$tmp/host_test" "$tmp/host_test.c" \
    "$root/repriseOS-extensions/extensions/shared/host.c" ||
    fail "host.c did not compile with the fake RV file API"
"$tmp/host_test" || fail "host marker check failed"
echo "PASS: host.c marker detection"

# ---- iridium-reprise-sync marks Y2 extensions ----------------------------
vol="$tmp/vol"
seed="$tmp/seed"
games="$tmp/games"
mkdir -p "$tmp/bin" "$vol/Reprise/Extensions" "$seed" "$games"
for id in wifi bluetooth youtube-music y2-radio extension-manager power-off reprise-update usb-sync-charge y2-tvout dsp; do
    printf '%s\n' "$id" > "$seed/$id.rvx"
done
cat > "$tmp/bin/iridium-vpod" <<STUB
#!/bin/sh
case "\$1" in
mount) rmdir "\$2" && ln -s "$vol" "\$2" ;;
umount) rm "\$2" && mkdir "\$2" ;;
esac
STUB
printf '#!/bin/sh\nexit 1\n' > "$tmp/bin/pidof"
cat > "$tmp/bin/sha256sum" <<'STUB'
#!/bin/sh
case "$*" in
*fm-radio.rvx) echo "92aa60f7209103ae995de3fb1648e6cef59bde3f21c3512baf70eaacaee2cced  $2"; exit 0 ;;
esac
exit 1
STUB
chmod 755 "$tmp/bin"/*
# A card from before 2026-12-28 still holds the retired fm-radio launcher;
# Y2 Radio must replace it instead of leaving both Radio rows on the card.
printf 'old Classic Radio launcher\n' > "$vol/Reprise/Extensions/fm-radio.rvx"

run_sync() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" \
        IRIDIUM_REPRISE_SEED="$seed" IRIDIUM_REPRISE_BODY="$tmp/no-body" \
        IRIDIUM_INSTALL="$tmp/no-install" IRIDIUM_GAMES="$games" \
        sh "$root/firmware/poc/iridium-reprise-sync" "$1" > "$tmp/out" 2>&1 ||
        { cat "$tmp/out"; fail "iridium-reprise-sync $1 failed"; }
}

run_sync apply
for id in wifi bluetooth youtube-music y2-radio extension-manager power-off reprise-update usb-sync-charge y2-tvout; do
    [ "$(cat "$vol/Reprise/Data/Extensions/$id/.y2" 2>/dev/null)" = 1 ] ||
        fail "$id is not marked as a Y2 host extension"
done
[ ! -e "$vol/Reprise/Data/Extensions/dsp/.y2" ] ||
    fail "DSP was marked as a Y2-only extension"
[ -f "$vol/Reprise/Extensions/dsp.rvx" ] ||
    fail "DSP was not installed by sync apply"
[ -f "$vol/Reprise/Extensions/y2-radio.rvx" ] ||
    fail "Y2 Radio was not installed by sync apply"
[ ! -e "$vol/Reprise/Extensions/fm-radio.rvx" ] ||
    fail "the retired fm-radio extension was not removed"
echo "PASS: sync apply marks host extensions and retires fm-radio"

rm -f "$vol/Reprise/Data/Extensions/wifi/.y2"
run_sync ensure
[ "$(cat "$vol/Reprise/Data/Extensions/wifi/.y2" 2>/dev/null)" = 1 ] ||
    fail "an up-to-date sync did not restore a missing marker"
echo "test-y2-host: PASS"
