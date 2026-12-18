#!/usr/bin/env bash
# Reports clang-tidy's cognitive complexity for the functions in a list of
# source files. Cyclomatic complexity, which check_complexity.py ratchets,
# counts paths; cognitive complexity also weighs nesting, so it reads closer to
# how hard a function is to follow. Report only: it never fails, and its
# findings are for a reviewer to read beside the ratchet's.
#
# Like run_render_tidy.sh it needs a configured and built tree, because
# clang-tidy reads compile_commands.json and the generated headers. A header is
# named on the command line like a source file, so its inline functions are
# reported; the database has no entry for it, and clang-tidy borrows the command
# of a neighbouring source file.
#
# Usage:
#   scripts/run_cognitive_tidy.sh [build-dir] [file...]
#     build-dir  default: build
#     file...    default: .cpp and .h files changed against origin/main

set -uo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"

build_dir="${1:-build}"
shift || true
compile_db="$build_dir/compile_commands.json"
threshold=15

if ! command -v clang-tidy >/dev/null 2>&1; then
    echo "SKIP  clang-tidy not found on PATH"
    exit 0
fi
if [ ! -f "$compile_db" ]; then
    echo "SKIP  no compile database at $compile_db"
    echo "      Configure and BUILD first: cmake --preset dev && cmake --build --preset dev --parallel"
    exit 0
fi

if [ $# -gt 0 ]; then
    files=("$@")
else
    mapfile -t files < <(git diff --src-prefix=a/ --dst-prefix=b/ --name-only --diff-filter=AM origin/main...HEAD -- '*.cpp' '*.h')
fi
if [ ${#files[@]} -eq 0 ]; then
    echo "no files to report on"
    exit 0
fi

echo "== clang-tidy cognitive complexity (threshold $threshold) =="
clang-tidy --version | sed 's/^/  /'
echo

config="{Checks: '-*,readability-function-cognitive-complexity',
         CheckOptions: [{key: readability-function-cognitive-complexity.Threshold, value: $threshold},
                        {key: readability-function-cognitive-complexity.DescribeBasicIncrements, value: false}]}"
findings=0
for file in "${files[@]}"; do
    output="$(clang-tidy -p "$build_dir" --quiet --config="$config" "$file" 2>&1)"
    if grep -qE ': error: ' <<<"$output"; then
        echo "NOTE  $file did not parse; its numbers are missing or partial"
    fi
    hits="$(grep -E ': warning: function .* has cognitive complexity' <<<"$output")"
    [ -n "$hits" ] || continue
    echo "$hits" | sed -E "s#^$repo_root/##"
    findings=$((findings + $(echo "$hits" | wc -l)))
done
echo
echo "RESULT  $findings function(s) over $threshold in ${#files[@]} file(s) (report only)"
exit 0
