# What a character's own up costs one that has the World's

Question: does a game with one gravity pay for characters that could stand on a wall?

`CharacterWalkBench.Generate` (`test/runtime/CharacterWalkBench.cpp`) walks 1000 characters over one floor
for 600 ticks through the whole movement pipeline and the motor. It names nothing newer than the World's
gravity, so the same file is copied into a tree from before and built there.

    SENCHA_CHARACTER_WALK_BENCH_OUT=after.json taskset -c 2 perf stat -e instructions:u,cycles:u \
        ./build/test/runtime_tests --gtest_filter=CharacterWalkBench.Generate
    python3 scripts/bench_streaming_compare.py before.json after.json

The two `ended_at_hash` counts say where every character ended, to the bit, and must be equal in both.

## The work added, per character per tick

- `LocomotionSystem`: one more column looked up per chunk, 16 bytes copied, the World's gravity copied behind a test of two
  floats, and the 20 bytes of the intent copied where it was passed by reference.
- `CharacterMover::Move`: three floats compared, to see that it stands as it did.
- `MotionOf`, only at an aperture: three products.
- `CharacterMoverPool::Drive`: the acceleration is made from the request's up, three products. The World is still asked once.

No lookup is added per character. A character in time of its own, and a replayed tick, look the frame up
once for the wish, once for gravity and once for the link they may cross, each step.

## Measured

2026-12-23, `profile` preset (-O3), one pinned core, the build lock held and the machine otherwise idle, before
and after in turn, three times each. Before is main at 2047ebd0a; after is f76a004b2.

| 1000 characters, 600 ticks | Before | After | Change |
|---|---|---|---|
| Median tick, ms (middle of three) | 1.014 | 1.038 | +0.024 |
| Whole run, ms (middle of three) | 609.2 | 623.6 | +2.4% |
| Instructions, millions | 7272.1 | 7338.1 | +0.9% |

- **What it comes to:** about 110 instructions and 25 ns a character a tick. The instruction counts repeat to within
  1200 of seven billion. The slowest run before and the fastest after are 0.5% apart, so the time is less certain.
- **Where they end:** equal to the bit in all six runs.
