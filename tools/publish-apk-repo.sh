#!/bin/sh
# Publish the vPod Alpine (apk) repository on the GitHub Pages site.
#
# Lays out <out>/armv7/<pkg>-<ver>-r<rel>.apk, <out>/armv7/APKINDEX.tar.gz,
# <out>/armv7/SHA256SUMS and <out>/keys/<keyname>.rsa.pub, runs `apk index`,
# signs the index with `abuild-sign`, and keeps the newest --keep versions of
# each package (plan 20 section 3: rolling 3-version retention).
#
# Indexing and signing run in alpine:3.20 through Docker when the host has no
# apk/abuild-sign (macOS); on Alpine or CI the same commands run directly.
#
# Usage:
#   tools/publish-apk-repo.sh --apk <file.apk> [--apk <file.apk>...] \
#       [--key ~/.config/vpod/keys/iridium-apk-20261222.rsa] \
#       [--pubkey <file.rsa.pub>] [--out www/apk/v1] [--arch armv7] \
#       [--keep 3] [--description "vPod Alpine armv7"]
set -eu

SELF=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/$(basename -- "$0")
ROOT=$(CDPATH= cd -- "$(dirname -- "$SELF")/.." && pwd)
KEY="$HOME/.config/vpod/keys/iridium-apk-20261222.rsa"
PUBKEY=
OUT="$ROOT/www/apk/v1"
ARCH=armv7
KEEP=3
DESC="vPod Alpine armv7"
APK_LIST=
PKGNAMES=

die() { echo "publish-apk-repo: $*" >&2; exit 1; }
usage() {
	sed -n '2,15p' "$SELF" | sed 's/^# \{0,1\}//'
	exit "${1:-0}"
}
abspath() {
	case "$1" in
	/*) printf '%s\n' "$1" ;;
	*) printf '%s/%s\n' "$(pwd)" "$1" ;;
	esac
}
if [ "${VPOD_APK_REPO_STAGED:-0}" = 1 ] && [ -n "${VPOD_APK_REPO_ARGS:-}" ]; then
	# Inside the alpine container: the host already staged packages and pubkey.
	args=$VPOD_APK_REPO_ARGS
	set --
	set -f
	OLDIFS=$IFS
	IFS='
'
	for a in $args; do set -- "$@" "$a"; done
	IFS=$OLDIFS
	set +f
else
	while [ "$#" -gt 0 ]; do
		case "$1" in
		--apk)
			[ "$#" -ge 2 ] || die "--apk needs a file"
			APK_LIST="$APK_LIST $(abspath "$2")"
			shift 2 ;;
		--key) [ "$#" -ge 2 ] || die "--key needs a file"; KEY=$(abspath "$2"); shift 2 ;;
		--pubkey) [ "$#" -ge 2 ] || die "--pubkey needs a file"; PUBKEY=$(abspath "$2"); shift 2 ;;
		--out) [ "$#" -ge 2 ] || die "--out needs a directory"; OUT=$(abspath "$2"); shift 2 ;;
		--arch) [ "$#" -ge 2 ] || die "--arch needs a value"; ARCH=$2; shift 2 ;;
		--keep) [ "$#" -ge 2 ] || die "--keep needs a number"; KEEP=$2; shift 2 ;;
		--description) [ "$#" -ge 2 ] || die "--description needs text"; DESC=$2; shift 2 ;;
		-h|--help) usage 0 ;;
		*) die "unknown argument: $1" ;;
		esac
	done
	[ -n "$APK_LIST" ] || die "at least one --apk is required"
	[ -n "$PUBKEY" ] || PUBKEY="$KEY.pub"
	[ -f "$KEY" ] || die "private key not found: $KEY"
	[ -f "$PUBKEY" ] || die "public key not found: $PUBKEY"
	case "$KEEP" in ''|*[!0-9]*) die "--keep must be a number" ;; esac
	for apk in $APK_LIST; do
		[ -f "$apk" ] || die "package not found: $apk"
	done

	REPO="$OUT/$ARCH"
	KEYS="$OUT/keys"
	KEYNAME=$(basename "$PUBKEY")
	mkdir -p "$REPO" "$KEYS"
	for apk in $APK_LIST; do
		base=$(basename "$apk")
		name=$(printf '%s\n' "$base" | sed -E 's/-[0-9][^-]*-r[0-9]+\.apk$//')
		[ "$name" = "$base" ] && die "cannot parse package name from $base (want <pkgname>-<pkgver>-r<pkgrel>.apk)"
		case " $PKGNAMES " in *" $name "*) ;; *) PKGNAMES="$PKGNAMES $name" ;; esac
		if [ "$apk" != "$REPO/$base" ]; then
			cp -f "$apk" "$REPO/$base"
		fi
	done
	if [ "$PUBKEY" != "$KEYS/$KEYNAME" ]; then
		cp -f "$PUBKEY" "$KEYS/$KEYNAME"
	fi

	STAGE_ARGS="--key
$KEY
--pubkey
$KEYS/$KEYNAME
--out
$OUT
--arch
$ARCH
--keep
$KEEP
--description
$DESC"
	for name in $PKGNAMES; do
		STAGE_ARGS="$STAGE_ARGS
--pkgname
$name"
	done

	if [ "${VPOD_APK_REPO_CONTAINER:-0}" != 1 ] && \
	   { ! command -v apk >/dev/null 2>&1 || ! command -v abuild-sign >/dev/null 2>&1; }; then
		command -v docker >/dev/null 2>&1 || die "needs docker, or apk and abuild-sign on PATH"
		set -- docker run --rm \
			-e VPOD_APK_REPO_STAGED=1 \
			-e VPOD_APK_REPO_ARGS="$STAGE_ARGS" \
			-w "$ROOT"
		KEYDIR=$(dirname "$KEY")
		case "$KEYDIR" in "$ROOT"|"$ROOT"/*) ;; *) set -- "$@" -v "$KEYDIR:$KEYDIR:ro" ;; esac
		OUTPARENT=$(dirname "$OUT")
		case "$OUTPARENT" in "$ROOT"|"$ROOT"/*) ;; *) set -- "$@" -v "$OUTPARENT:$OUTPARENT" ;; esac
		set -- "$@" -v "$ROOT:$ROOT" alpine:3.20 \
			sh -c 'apk add -q abuild openssl >/dev/null 2>&1 && exec sh "$@"' sh "$SELF"
		exec "$@"
	fi
	# Native Alpine host: continue with the staged values.
	args=$STAGE_ARGS
	set --
	set -f
	OLDIFS=$IFS
	IFS='
'
	for a in $args; do set -- "$@" "$a"; done
	IFS=$OLDIFS
	set +f
fi

# Parse the staged values (also the entry point inside the container).
PKGNAMES=
while [ "$#" -gt 0 ]; do
	case "$1" in
	--key) KEY=$2; shift 2 ;;
	--pubkey) PUBKEY=$2; shift 2 ;;
	--out) OUT=$2; shift 2 ;;
	--arch) ARCH=$2; shift 2 ;;
	--keep) KEEP=$2; shift 2 ;;
	--description) DESC=$2; shift 2 ;;
	--pkgname) PKGNAMES="$PKGNAMES $2"; shift 2 ;;
	*) die "unexpected staged argument: $1" ;;
	esac
done
[ -n "$PKGNAMES" ] || die "no package names to publish"
REPO="$OUT/$ARCH"
KEYS="$OUT/keys"
KEYNAME=$(basename "$PUBKEY")
KEYID=${KEYNAME%.pub}

command -v abuild-sign >/dev/null 2>&1 || die "abuild-sign is not installed"
command -v openssl >/dev/null 2>&1 || die "openssl is not installed"

# The published public key must belong to the private key that signs the index.
tmp_pub=$(mktemp)
openssl rsa -in "$KEY" -pubout -out "$tmp_pub" 2>/dev/null
cmp -s "$tmp_pub" "$PUBKEY" || { rm -f "$tmp_pub"; die "public key $KEYNAME does not match private key"; }
rm -f "$tmp_pub"

# Rolling retention: keep the newest $KEEP versions of every package we publish.
if [ "$KEEP" -gt 0 ]; then
	for name in $PKGNAMES; do
		# Insertion sort the versions ascending with apk's own version comparator.
		sorted=
		for f in "$REPO/$name"-*.apk; do
			[ -f "$f" ] || continue
			v=${f##*/}; v=${v#"$name"-}; v=${v%.apk}
			placed=0
			newsorted=
			for s in $sorted; do
				if [ "$placed" -eq 0 ] && [ "$(apk version -t "$v" "$s")" = "<" ]; then
					newsorted="$newsorted $v $s"
					placed=1
				else
					newsorted="$newsorted $s"
				fi
			done
			[ "$placed" -eq 0 ] && newsorted="$newsorted $v"
			sorted=$newsorted
		done
		count=0
		for v in $sorted; do count=$((count + 1)); done
		drop=$((count - KEEP))
		[ "$drop" -gt 0 ] || continue
		idx=0
		for v in $sorted; do
			idx=$((idx + 1))
			[ "$idx" -le "$drop" ] || break
			echo "publish-apk-repo: prune $name-$v.apk (older than $KEEP versions)"
			rm -f "$REPO/$name-$v.apk"
		done
	done
fi

cd "$REPO"
# apk index verifies every package signature: make sure our public key is trusted
# (the Docker step runs as root; a native host needs the key in /etc/apk/keys).
mkdir -p /etc/apk/keys 2>/dev/null || true
cp -f "$PUBKEY" "/etc/apk/keys/$KEYNAME" 2>/dev/null || true
rm -f APKINDEX.tar.gz
set -- --no-warnings --quiet --rewrite-arch "$ARCH" --description "$DESC" --output APKINDEX.tar.gz
for apk in "$REPO"/*.apk; do
	[ -f "$apk" ] || die "no .apk files in $REPO"
	set -- "$@" "$(basename "$apk")"
done
apk index "$@"
abuild-sign -k "$KEY" -p "$KEYNAME" APKINDEX.tar.gz >/dev/null
tar -tzf APKINDEX.tar.gz | grep -qx "\.SIGN\.RSA\.$KEYNAME" || die "signed index has no .SIGN.RSA.$KEYNAME member"

# SHA256SUMS covers the repository directory (index + packages).
{
	for apk in "$REPO"/*.apk; do
		sha256sum "$apk" | sed "s|$REPO/||"
	done
	sha256sum APKINDEX.tar.gz
} | LC_ALL=C sort -k2 > SHA256SUMS

echo "publish-apk-repo: repository $REPO"
ls -l "$REPO"
echo "publish-apk-repo: public key $KEYS/$KEYNAME ($(sha256sum "$KEYS/$KEYNAME" | cut -d' ' -f1))"
echo "publish-apk-repo: signed index with $KEYID"
