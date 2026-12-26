#!/usr/bin/env bash
# A level cooks on a machine with no screen and no graphics card, so the libraries
# that cook call neither SDL nor Vulkan, by name or through a type of theirs or ours.
#
#   check_level_opens_no_window.sh <library>...
set -uo pipefail

[[ $# -gt 0 ]] || { echo "usage: $0 <library>..." >&2; exit 2; }

for library in "$@"; do
    called="$(nm --undefined-only "${library}" 2>/dev/null | awk '$1 == "U" { print $2 }' | sort -u)"
    if [[ -z "${called}" ]]; then
        echo "FAIL: read no symbols from ${library}" >&2
        exit 1
    fi
    device="$(grep -E '(^|[^A-Za-z])(SDL_|vk[A-Z])|[0-9](Vk|Vulkan|Sdl)[A-Z]' <<< "${called}")"
    if [[ -n "${device}" ]]; then
        echo "FAIL: ${library} calls a window or graphics library:" >&2
        head -10 <<< "${device}" | c++filt >&2
        exit 1
    fi
    echo "PASS: $(basename "${library}") calls $(wc -l <<< "${called}") outside functions, none of SDL's or Vulkan's"
done
