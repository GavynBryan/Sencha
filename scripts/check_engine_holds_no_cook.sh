#!/usr/bin/env bash
# The engine library ships in every game, so nothing the cook library defines may be
# in it: not our cookers, nor the third-party code they use. Inline functions both
# compile are weak symbols, and are not counted.
#
#   check_engine_holds_no_cook.sh <engine library> <cook library>
set -uo pipefail

[[ $# -eq 2 ]] || { echo "usage: $0 <engine library> <cook library>" >&2; exit 2; }

# The names in nm's output whose definitions are of the given kinds.
defined() { awk -v kinds="^[$1]\$" 'NF >= 3 && $(NF-1) ~ kinds { print $NF }' | sort -u; }

# The engine's local names too, unless it was stripped of them: code linked in with
# hidden visibility is local there.
engine="$( { nm --defined-only "$1"; nm -D --defined-only "$1"; } 2>/dev/null | defined TDBRtdbr)"
cook="$(nm --defined-only "$2" 2>/dev/null | defined TDBR)"
if [[ -z "${engine}" || -z "${cook}" ]]; then
    echo "FAIL: read no symbols from $1 or $2" >&2
    exit 1
fi

shared="$(comm -12 <(echo "${engine}") <(echo "${cook}"))"
if [[ -n "${shared}" ]]; then
    echo "FAIL: $1 defines what belongs to the cook:" >&2
    head -10 <<< "${shared}" | c++filt >&2
    exit 1
fi
echo "PASS: $(wc -l <<< "${cook}") cook definitions, none in the engine"
