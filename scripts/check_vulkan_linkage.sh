#!/usr/bin/env bash
# A process that starts no graphics must run on a machine with no Vulkan loader,
# so nothing here may need one to start, directly or through another library, and
# nobody may take a Vulkan function from a binary that is not the loader.
#
#   check_vulkan_linkage.sh <binary>...
set -uo pipefail

[[ $# -gt 0 ]] || { echo "usage: $0 <binary>..." >&2; exit 2; }
status=0

for binary in "$@"; do
    needed="$(ldd "${binary}")" || { echo "FAIL: cannot read ${binary}" >&2; exit 1; }
    if grep -q 'libvulkan' <<< "${needed}"; then
        echo "FAIL: ${binary} needs the Vulkan loader to start" >&2
        status=1
    fi
    symbols="$(nm -D "${binary}")" || { echo "FAIL: cannot read ${binary}" >&2; exit 1; }
    if hits="$(grep -E ' (vk[A-Z]|volk)[A-Za-z0-9]*$' <<< "${symbols}")"; then
        echo "FAIL: ${binary} imports or exports Vulkan or volk functions:" >&2
        head -5 <<< "${hits}" >&2
        status=1
    fi
done
exit "${status}"
