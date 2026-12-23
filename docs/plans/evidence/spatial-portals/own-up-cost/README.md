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

- **Where they end:** equal to the bit, 1000 characters after 600 ticks, against main at 78bbf9557 (`dev`).
- **Time and instructions:** not yet. To be run on an idle machine from the `profile` preset, before and after,
  three times each.
