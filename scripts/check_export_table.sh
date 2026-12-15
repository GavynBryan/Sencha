#!/usr/bin/env bash
# The export table keeps what a Windows object defines exactly once and leaves
# out what every user of a header compiles for itself, in each object format
# MSVC writes. Clang writes the objects, so this runs without Windows.
#
#   check_export_table.sh <tool> <clang>
set -uo pipefail

TOOL="${1:?tool path required}"
CLANG="${2:?clang path required}"

WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT
status=0

fail() { echo "FAIL: $1" >&2; status=1; }

compile() {
    "${CLANG}" --driver-mode=cl --target=x86_64-pc-windows-msvc /c "${@:3}" \
        "${WORK}/$1" "/Fo${WORK}/$2" || { echo "cannot compile $1" >&2; exit 1; }
}

export_table() {
    printf '%s\n' "${@/#/${WORK}/}" > "${WORK}/objects"
    "${TOOL}" "${WORK}/objects" "${WORK}/table.def" > "${WORK}/log" 2>&1
}

cat > "${WORK}/sample.cpp" <<'SOURCE'
struct Shape { virtual ~Shape(); virtual int Sides() const; };
Shape::~Shape() {}
int Shape::Sides() const { return 0; }
Shape* MakeShape() { return new Shape; }

inline int InlineCount(int a) { static int total; return total += a; }
template <typename T> T Next(T value) { return value + 1; }
template <typename T> int Width(T) { return 0; }
template <> int Width(int) { return 4; }
static int FileLocal() { return 3; }
int Declared();
int Global = 4;

int Ordinary(int a) { return InlineCount(a) + Next(a) + FileLocal() + Declared(); }
extern "C" int Plain() { return 1; }
SOURCE

cat > "${WORK}/expected" <<'TABLE'
EXPORTS
	??$Width@H@@YAHH@Z
	??1Shape@@UEAA@XZ
	?MakeShape@@YAPEAUShape@@XZ
	?Ordinary@@YAHH@Z
	?Sides@Shape@@UEBAHXZ
	Plain
TABLE

for flag in /Gy- /Gy; do
    compile sample.cpp sample.obj "${flag}"
    export_table sample.obj || fail "sample (${flag}): $(cat "${WORK}/log")"
    diff "${WORK}/expected" "${WORK}/table.def" || fail "sample (${flag}) exports differ"
done

touch -d '2001-01-01' "${WORK}/table.def"
before="$(stat -c %Y "${WORK}/table.def")"
export_table sample.obj || fail "repeat: $(cat "${WORK}/log")"
[[ "$(stat -c %Y "${WORK}/table.def")" == "${before}" ]] || fail "an unchanged table was rewritten"

# More sections than the plain format can number, so Clang writes the big one.
{
    echo 'inline int Shared(int a) { return a; }'
    for ((i = 0; i < 33000; ++i)); do echo "int Fn${i}(int a) { return Shared(a) + ${i}; }"; done
} > "${WORK}/big.cpp"
compile big.cpp big.obj /Gy /bigobj
[[ "$(od -An -tx1 -N4 "${WORK}/big.obj" | tr -d ' ')" == 0000ffff ]] \
    || fail "the large sample is not a big object"
export_table sample.obj big.obj || fail "big object: $(cat "${WORK}/log")"
[[ "$(grep -c '?Fn[0-9]*@@' "${WORK}/table.def")" == 33000 ]] || fail "big object lost functions"
grep -q '?Shared@@' "${WORK}/table.def" && fail "big object exported an inline function"
grep -q '?Ordinary@@' "${WORK}/table.def" || fail "a second object replaced the first"

head -c 300 "${WORK}/sample.obj" > "${WORK}/cut.obj"
export_table cut.obj && fail "a truncated object was accepted"
grep -q 'cut.obj: truncated object' "${WORK}/log" || fail "a truncated object was not named"
export_table missing.obj && fail "a missing object was accepted"

compile sample.cpp x86.obj --target=i686-pc-windows-msvc
export_table x86.obj && fail "a 32-bit object was accepted"
grep -q 'x86.obj: not an x64 object' "${WORK}/log" || fail "a 32-bit object was not named"
compile sample.cpp lto.obj -flto
export_table lto.obj && fail "a link-time-code object was accepted"
: > "${WORK}/objects"
"${TOOL}" "${WORK}/objects" "${WORK}/table.def" 2> /dev/null && fail "an empty object list was accepted"

exit "${status}"
