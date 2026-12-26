#!/usr/bin/env bash
# The engine carries its own zstd and shows it to nobody: a process may hold another one,
# from the system or a driver, and must not bind to this or give this its own.
#
#   check_engine_hides_zstd.sh <engine library>
set -uo pipefail

[[ $# -eq 1 ]] || { echo "usage: $0 <engine library>" >&2; exit 2; }

exported="$(nm -D --defined-only "$1")" || { echo "FAIL: cannot read $1" >&2; exit 1; }
[[ -n "${exported}" ]] || { echo "FAIL: read no symbols from $1" >&2; exit 1; }

shown="$(awk '{ print $NF }' <<< "${exported}" | grep -E '^_?(ZSTD[A-Z]*|FSE|HUF|HIST|POOL|ERR)_')"
if [[ -n "${shown}" ]]; then
    echo "FAIL: $1 exports zstd's own functions:" >&2
    head -10 <<< "${shown}" >&2
    exit 1
fi
echo "PASS: $1 exports none of zstd"
