# shellcheck shell=sh
# Shared helpers for tools/parity/hosts/*.sh. Sourced, never executed.
# The host script sets PARITY_ROOT before sourcing this file.

parity_parse() {
    _pcheck=$1
    shift
    HOST=""
    OUT=""
    QUICK=${VPOD_PARITY_QUICK:-0}
    NO_BUILD=${VPOD_PARITY_NO_BUILD:-0}
    while [ $# -gt 0 ]; do
        case "$1" in
            --host)
                [ $# -ge 2 ] || { echo "$_pcheck: --host needs a value" >&2; exit 2; }
                HOST=$2
                shift 2
                ;;
            --host=*) HOST=${1#*=}; shift ;;
            --out)
                [ $# -ge 2 ] || { echo "$_pcheck: --out needs a value" >&2; exit 2; }
                OUT=$2
                shift 2
                ;;
            --out=*) OUT=${1#*=}; shift ;;
            --quick) QUICK=1; shift ;;
            --no-build) NO_BUILD=1; shift ;;
            *)
                echo "$_pcheck: unknown argument: $1" >&2
                exit 2
                ;;
        esac
    done
    if [ -z "$HOST" ] || [ -z "$OUT" ]; then
        echo "$_pcheck: --host and --out are required" >&2
        exit 2
    fi
    PARITY_CHECK=$_pcheck
    PARITY_OUT=$OUT
    PARITY_EVIDENCE_DIR="$OUT/evidence/$_pcheck-$HOST"
    mkdir -p "$PARITY_OUT" "$PARITY_EVIDENCE_DIR"
}

parity_rel() {
    _pp=$1
    case "$_pp" in
        "$PARITY_ROOT"/*) printf '%s\n' "${_pp#"$PARITY_ROOT"/}" ;;
        *) printf '%s\n' "$_pp" ;;
    esac
}

parity_emit() {
    _pstatus=$1
    _pdetail=$2
    _pev=${3:-}
    _prows=${4:-}
    set -- --out "$PARITY_OUT" --check "$PARITY_CHECK" --host "$HOST" \
        --status "$_pstatus" --detail "$_pdetail"
    [ -n "$_pev" ] && set -- "$@" --evidence "$_pev"
    if [ -n "$_prows" ] && [ -f "$_prows" ]; then
        set -- "$@" --rows "$_prows"
    fi
    python3 "$PARITY_ROOT/tools/parity/lib/emit.py" "$@"
}

parity_worktree() {
    # parity_worktree BRANCH DIRNAME -> prints the detached worktree path.
    _pwbranch=$1
    _pwname=$2
    _pwroot=${VPOD_PARITY_WORK_ROOT:-"$HOME/.capy/work/VPOD-49"}
    _pwdir="$_pwroot/$_pwname"
    if [ ! -e "$_pwdir/.git" ]; then
        mkdir -p "$_pwroot"
        git -C "$PARITY_ROOT" worktree add --detach "$_pwdir" "$_pwbranch" >/dev/null 2>&1 || return 1
    fi
    printf '%s\n' "$_pwdir"
}

parity_skip_all_rows() {
    # parity_skip_all_rows ROWSFILE DETAIL EVIDENCE
    python3 - "$1" "$2" "$3" <<'PY'
import json, sys
rowsfile, detail, evidence = sys.argv[1], sys.argv[2], sys.argv[3]
ids = ["boot", "wheel", "buttons", "audio", "video", "video-seek",
       "homebrew", "games", "fps", "save-restore"]
with open(rowsfile, "w") as f:
    json.dump({rid: {"status": "skip", "detail": detail, "evidence": evidence}
               for rid in ids}, f, indent=2)
PY
}
