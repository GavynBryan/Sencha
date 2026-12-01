# Link traversal: what judging crossings costs a tick

Question: with links resolved, what does `AdvanceLinkCrossing` cost per character
per tick, and how does it grow with resolved links? With none resolved it should
cost only its resource lookup.

## Method

`LinkTraversalBench.Generate` (`test/runtime/LinkTraversalTests.cpp`, gated by
`SENCHA_LINK_TRAVERSAL_BENCH_OUT`) builds a room and a hall holding 0, 4, 16 or 64
links, and 100 or 1000 characters standing either far in front of every
aperture ("away", the common case) or each touching one aperture
("straddling", a crossing in progress). It times 200 ticks of one
`AdvanceLinkCrossing` per character, with a stationary sweep so no crossing
commits and the work is the judging alone. It calls the kernel directly, the
same way the shared step and the bulk pass do.

    SENCHA_LINK_TRAVERSAL_BENCH_OUT=$PWD/run1.csv TMPDIR=$PWD/build/tmp \
        taskset -c 2 ./build/test/runtime_tests --gtest_filter=LinkTraversalBench.Generate

Build: the `dev` preset, which is **Debug** (`-O0`). These numbers show how the
cost scales with characters and links. They are not a frame budget: a Release
build was not made, because it would need a second full tree build on a shared
machine. Machine: 13th Gen Intel Core i7-13620H, 16 threads, pinned to CPU 2.
Load average (1 minute) was 15.0 to 19.0 during the measured runs, and 21.0 for
the earlier run, because other sessions were building and testing on the machine.

## Results

`before_slab_run1.csv`: the first run, with candidate selection observing every
resolved end in full. `run1.csv` to `run3.csv`: after a slab reject that skips
an end whose sweep stays wholly on one side of its plane, beyond the capsule's
reach (two dot products). Per character per tick, Debug:

| links | away, before | away, after (runs 1-3) | straddling, after |
|---|---|---|---|
| 0 | 0.96-1.04 µs | 0.23-0.48 µs | n/a |
| 4 | 36-42 µs | 1.7-3.3 µs | 3.7-8.0 µs |
| 16 | 93-111 µs | 4.9-8.7 µs | 3.8-7.4 µs |
| 64 | 306-451 µs | 17-29 µs | 3.7-6.4 µs |

- With no link resolved, the cost is the early return: a resource lookup and a
  component read.
- Away from every aperture, the cost grows linearly with resolved ends,
  about 0.13 to 0.2 µs per end per character in Debug after the slab reject,
  down from 2.5 to 5 µs before it.
- A character with a crossing in progress is judged at its own aperture only,
  so its cost does not grow with the link count.
- The worst Debug case, 1000 characters near 64 links, is 17 to 29 ms a tick.

## What was decided

The slab reject is kept. The plan's spatial index inside `ResolvedLinks` was not
added: after the reject, the per-end work is two dot products, and whether
the remaining linear term matters can only be decided from a Release
measurement (`docs/deferred.md`, "A spatial index over resolved link ends").
