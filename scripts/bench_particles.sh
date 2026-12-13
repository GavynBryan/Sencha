#!/usr/bin/env bash
# Records the particle runtime's measurements by running ParticleBench.Generate:
# simulation and extraction timed apart, for few dense emitters, many sparse
# ones, effects started and retired every frame, and a burst decaying while its
# blocks are reclaimed, each at about 10k and 100k particles and across storage
# block sizes 16 to 256; then, at block size 32, many held effects following
# moving entities, distance emission at high speed, and a zone unloading many
# placed emitters at once, with anchoring timed apart; then cosmetic collision
# against a floor and pillars, the same fountains with collision off, under an
# unbounded ray budget and over the default one for each out_of_rays choice
# (refusals there are intended and reported apart), a storm of contact effects
# past their per-frame limit, the dense population with and without
# turbulence, and the cost of one spawn with the emitter still and moving; then
# extraction for each billboard facing at 10k and 100k, extraction with every
# emitter on screen against most culled, and placed emitters seen from a camera
# that leaves most unseen, simulating and pausing, and past a far distance;
# then the dense population drawn as quads against ribbons at 10k and 100k,
# and mesh particles tumbling or facing their velocity at 1k and 10k; then a
# dense spray fired at an aperture with no link, with one nothing reaches, and
# through it, at 10k and 50k; held and placed emitters with and without one
# link far from all of them. A run that refused or dropped particles it did
# not mean to fails; culling in the culling and detail scenarios is intended
# and reported.
#
# Built through the profile preset (release codegen + symbols); the dev preset
# keeps asserts and a debug allocator and describes a build nobody ships. The
# emitted JSON records which configuration produced it.
#
# Pinned to the performance cores on a hybrid CPU by default, since an unpinned
# run reports the scheduler's choices as the engine's cost; override with
# SENCHA_BENCH_CPUS, empty disables pinning.
#
# Usage:
#   bench_particles.sh [out-json]
#     out-json  where to write the run (default build-profile/bench/particles.json;
#               a .csv is written beside it)
#
# Environment:
#   SENCHA_PARTICLE_BENCH_FRAMES  measured frames per scenario (default 120)
#   SENCHA_PARTICLE_BENCH_ONLY    run only the named groups, any of transient,
#                                 anchored, collision, facing, culling, detail,
#                                 ribbon, mesh, workers, links (default all)
#   SENCHA_PARTICLE_BENCH_SCENARIO  one scenario of the transient, anchored, detail
#                                 and links groups by name (churn_100000_block_32,
#                                 attached_4000, all_in_view, ...), to run alone
#                                 under a profiler
#   SENCHA_BENCH_CPUS             taskset CPU list, empty to disable pinning
#   SENCHA_SKIP_BUILD             set to reuse an existing build-profile binary
#   SENCHA_PARTICLE_BENCH_BINARY  a saved runtime_tests to run instead, its
#                                 libsencha_engine.so beside it (an A/B against
#                                 an earlier build); implies SENCHA_SKIP_BUILD
set -euo pipefail

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out=$(realpath -m "${1:-$repo/build-profile/bench/particles.json}")
mkdir -p "$(dirname "$out")"

binary="$repo/build-profile/test/runtime_tests"
library_path=()
if [ -n "${SENCHA_PARTICLE_BENCH_BINARY:-}" ]; then
    binary=$(realpath "$SENCHA_PARTICLE_BENCH_BINARY")
    library_path=(env "LD_LIBRARY_PATH=$(dirname "$binary")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}")
    SENCHA_SKIP_BUILD=1
fi

if [ -z "${SENCHA_SKIP_BUILD:-}" ]; then
    echo "building profile preset (release codegen + symbols)"
    cmake --preset profile >/dev/null
    cmake --build --preset profile --target runtime_tests --parallel
fi

if [ ! -x "$binary" ]; then
    echo "error: $binary not found; run without SENCHA_SKIP_BUILD" >&2
    exit 1
fi

default_cpus=""
if [ -r /sys/devices/cpu_core/cpus ]; then
    default_cpus=$(cat /sys/devices/cpu_core/cpus)
fi
bench_cpus="${SENCHA_BENCH_CPUS-$default_cpus}"
pin=()
if [ -n "$bench_cpus" ] && command -v taskset >/dev/null 2>&1; then
    pin=(taskset -c "$bench_cpus")
    echo "pinned to CPUs $bench_cpus"
fi

echo "recording $binary -> $out"
SENCHA_PARTICLE_BENCH_OUT="$out" \
    "${library_path[@]}" "${pin[@]}" "$binary" --gtest_filter='ParticleBench.Generate'

echo
echo "recorded metrics:"
python3 - "$out" <<'PY'
import json, sys
with open(sys.argv[1]) as handle:
    payload = json.load(handle)
print(f"  build {payload['build']}")
metrics = payload["metrics"]
width = max(len(m["name"]) for m in metrics)
for metric in metrics:
    value = metric["value"]
    shown = f"{value:.4f}" if metric["unit"] == "ms" else f"{value:.1f}"
    print(f"  {metric['name']:<{width}}  {shown} {metric['unit']}")
PY
