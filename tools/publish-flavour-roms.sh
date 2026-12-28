#!/bin/sh
# Upload the six first-install zips as rom_y2.zip on the existing preview
# releases, optionally update release notes, and dispatch existing mirrors.
# Notes must say which Colima and Y2 rows actually ran. A zip that has no line
# in docs/evidence/flashed-roms.txt (flashed to a Y2 and started) is refused,
# unless --allow-unflashed is given for an owner waiver; the notes must then say
# what was not tested on a Y2. Every notes file must say that the user is
# testing a brand new emulator and give the GitHub issue link and Discord invite.
#
# Usage: tools/publish-flavour-roms.sh [options] [DIR]
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out="$root/firmware/out/first-install-t58u"
dir_set=0
notes_dir=""
mirrors=1
dry_run=0
allow_unflashed=0
filters=""

usage() {
    cat <<'EOF'
Usage: tools/publish-flavour-roms.sh [options] [DIR]

Upload <Slug>-*-first-flash.zip packages as rom_y2.zip and SHA256SUMS to each
flavour's GitHub release.

Options:
  --dir DIR         Directory containing <Slug>-*-first-flash.zip files
                    (default: firmware/out/first-install-t58u)
  --only FILTER     Publish only flavours matching repo, tag, or slug (repeatable)
  --notes-dir DIR   If DIR/<repo-name>.md exists, update release notes via gh
  --mirrors         Dispatch mirror.yml on the 3 existing *-vpod-mirror repos (default)
  --no-mirrors      Skip mirror workflow dispatches
  --allow-unflashed Publish even without a flash line (owner waiver; the notes
                    must say what was not tested on a Y2)
  --dry-run         Validate inputs and print planned gh commands without calling gh
  -h, --help        Show this help and exit
EOF
}

die() { echo "publish-flavour-roms: $*" >&2; exit 1; }

need_arg() {
    [ "$#" -ge 2 ] && [ -n "$2" ] || die "missing value for $1"
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --dir)
            need_arg "$@"
            out=$2
            dir_set=1
            shift 2
            ;;
        --dir=*)
            out=${1#--dir=}
            [ -n "$out" ] || die "missing value for --dir"
            dir_set=1
            shift
            ;;
        --only)
            need_arg "$@"
            filters="${filters}${filters:+
}$2"
            shift 2
            ;;
        --only=*)
            val=${1#--only=}
            [ -n "$val" ] || die "missing value for --only"
            filters="${filters}${filters:+
}$val"
            shift
            ;;
        --notes-dir)
            need_arg "$@"
            notes_dir=$2
            shift 2
            ;;
        --notes-dir=*)
            notes_dir=${1#--notes-dir=}
            [ -n "$notes_dir" ] || die "missing value for --notes-dir"
            shift
            ;;
        --mirrors)
            mirrors=1
            shift
            ;;
        --no-mirrors)
            mirrors=0
            shift
            ;;
        --allow-unflashed)
            allow_unflashed=1
            shift
            ;;
        --dry-run)
            dry_run=1
            shift
            ;;
        --)
            shift
            break
            ;;
        -*)
            die "unknown option: $1"
            ;;
        *)
            [ "$dir_set" = 0 ] || die "unexpected argument: $1"
            out=$1
            dir_set=1
            shift
            ;;
    esac
done

if [ "$#" -gt 0 ]; then
    [ "$#" -eq 1 ] && [ "$dir_set" = 0 ] || die "unexpected argument: $1"
    out=$1
fi

[ -d "$out" ] || die "missing $out"
if [ -n "$notes_dir" ] && [ ! -d "$notes_dir" ]; then
    die "missing notes dir $notes_dir"
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

matches_only() {
    [ -z "$filters" ] && return 0
    m_repo=$1 m_tag=$2 m_slug=$3
    m_name=${m_repo##*/}
    if printf '%s\n' "$filters" | tr ',' '\n' | {
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            case "$f" in
                "$m_repo"|"$m_name"|"$m_tag"|"$m_slug") exit 0 ;;
            esac
        done
        exit 1
    }; then
        return 0
    fi
    return 1
}

resolve_zip() {
    r_slug=$1
    set -- "$out/$r_slug"-*-first-flash.zip
    [ "$#" -eq 1 ] || die "ambiguous zips matching $out/$r_slug-*-first-flash.zip ($# matches)"
    [ -f "$1" ] || die "missing zip matching $out/$r_slug-*-first-flash.zip"
    printf '%s\n' "$1"
}

check_notes() {      # NOTES_FILE
    n_file=$1
    [ -f "$n_file" ] || return 0
    grep -q 'Preview development build' "$n_file" ||
        die "notes $n_file must start with Preview development build"
    grep -qi 'brand new emulator' "$n_file" ||
        die "notes $n_file must say that the user is testing a brand new emulator"
    grep -q 'https://github.com/ryan-specter/y2linux-vpod/issues/new' "$n_file" ||
        die "notes $n_file must give the GitHub issue link"
    grep -q 'https://discord.gg/zHrT2zrcek' "$n_file" ||
        die "notes $n_file must give the Discord invite link"
}

matched=0
flashed=${FLASHED_ROMS:-$root/docs/evidence/flashed-roms.txt}
preflight() {        # REPO TAG SLUG MIRROR
    repo=$1 tag=$2 slug=$3 mirror=$4
    matches_only "$repo" "$tag" "$slug" || return 0
    matched=$((matched + 1))
    zip=$(resolve_zip "$slug")
    sha=$(shasum -a 256 "$zip" | awk '{print $1}')
    if [ -n "$notes_dir" ]; then
        check_notes "$notes_dir/${repo##*/}.md"
    fi
    # A zip writes the boot logo and the whole system: it goes out only after
    # it was flashed to a real Y2 and started there. One line per zip. The
    # owner can waive this for one release with --allow-unflashed; the release
    # notes must then say that it was not tested on a Y2.
    if [ "$dry_run" = 0 ] && [ "$allow_unflashed" = 0 ]; then
        grep -q "^$sha " "$flashed" 2>/dev/null ||
            die "$slug has not been flashed to a Y2 yet: no line '$sha  WHAT WAS SEEN' in $flashed (use --allow-unflashed only with the owner's waiver)"
    fi
    if [ "$dry_run" = 1 ]; then
        echo "[dry-run] $repo $tag <- $zip (rom_y2.zip sha256=$sha)"
        echo "[dry-run] gh release upload $tag ... rom_y2.zip SHA256SUMS --clobber -R $repo"
        echo "[dry-run] gh release delete-asset $tag updater.png -y -R $repo"
        echo "[dry-run] gh release delete-asset $tag updater.jpg -y -R $repo"
        if [ -n "$notes_dir" ]; then
            notes_file="$notes_dir/${repo##*/}.md"
            if [ -f "$notes_file" ]; then
                echo "[dry-run] gh release edit $tag -R $repo --notes-file $notes_file"
            fi
        fi
        if [ "$mirrors" = 1 ] && [ -n "$mirror" ]; then
            echo "[dry-run] gh workflow run mirror.yml -R y1-community/$mirror -f force=true"
        fi
    fi
}

publish() {          # REPO TAG SLUG MIRROR
    repo=$1 tag=$2 slug=$3 mirror=$4
    matches_only "$repo" "$tag" "$slug" || return 0
    zip=$(resolve_zip "$slug")
    dir="$work/$tag-${repo##*/}"
    mkdir -p "$dir"
    cp "$zip" "$dir/rom_y2.zip"
    ( cd "$dir" && shasum -a 256 rom_y2.zip > SHA256SUMS && shasum -a 256 -c SHA256SUMS >/dev/null )
    if [ "$allow_unflashed" = 1 ]; then
        echo "warning: $repo $tag is published without a Y2 flash line (owner waiver)" >&2
    fi
    echo "upload $repo $tag ($(basename -- "$zip"))"
    gh release upload "$tag" "$dir/rom_y2.zip" "$dir/SHA256SUMS" \
        --clobber -R "$repo"
    gh release delete-asset "$tag" updater.png -y -R "$repo" >/dev/null 2>&1 || :
    gh release delete-asset "$tag" updater.jpg -y -R "$repo" >/dev/null 2>&1 || :
    if [ -n "$notes_dir" ]; then
        notes_file="$notes_dir/${repo##*/}.md"
        if [ -f "$notes_file" ]; then
            check_notes "$notes_file"
            echo "notes $repo $tag ($notes_file)"
            gh release edit "$tag" -R "$repo" --notes-file "$notes_file"
        fi
    fi
    if [ "$mirrors" = 1 ] && [ -n "$mirror" ]; then
        echo "mirror y1-community/$mirror"
        gh workflow run mirror.yml -R "y1-community/$mirror" -f force=true
    fi
}

for_each_flavour() {
    fn=$1
    "$fn" y1-community/repriseos-vpod    0.5.5    RepriseOS    repriseos-vpod-mirror
    "$fn" ryan-specter/Y2-Rockbox        4.0      Rockbox-6G   rockbox-vpod-mirror
    "$fn" y1-community/podbox-vpod       26.12.19 PodBox       ""
    "$fn" y1-community/rockpod-vpod      5.5      RockPod      ""
    "$fn" y1-community/ipod-classic-vpod 2.0.5    iPod-Classic ""
    "$fn" ryan-specter/y2linux-vpod      0.9.0    Iridium      y2linux-vpod-mirror
}

for_each_flavour preflight
[ "$matched" -gt 0 ] || die "no flavours matched --only filter"

if [ "$dry_run" = 1 ]; then
    echo "publish-flavour-roms: dry-run ok ($matched flavour(s))"
    exit 0
fi

for_each_flavour publish
echo "publish-flavour-roms: uploaded ($matched flavour(s))"
