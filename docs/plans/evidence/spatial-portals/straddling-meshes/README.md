# Spatial portals: straddling meshes

Question: what do the clipped halves of `docs/renderer/straddling-meshes.md` cost a
level with no links, a level full of movers, and a frame with one mesh half way
through a link?

In short: frame time with no links is inside run-to-run spread; the pre-pass grows
linearly with the movers stored in the linked zones and not with anything stored
elsewhere; a mesh half way through adds one draw to the linked view and one shadow
caster. No run dropped work.

## Machine

RTX 4060 Laptop GPU (selected), i7-13620H, KWin Wayland, 2026-12-13.
`build-profile` (Release). Base is `47d67304d`, the commit this work starts from.

## A level with no links

`scripts/bench_render_ab.sh <app> test/fixtures/content <out> 1 3000 levels/bench_stress`
with `--settings none` added to its host command, ten runs an arm, interleaved, idle
machine. Per-run medians are in `zero-link-runs.csv`.

| | base | now |
|---|---|---|
| frame, median | 0.7760 ms | 0.7760 ms |
| frame, mean | 0.8420 ms | 0.8412 ms |
| frame, p95 | 1.2980 ms | 1.2870 ms |
| frame, p99 | 1.4830 ms | 1.4400 ms |
| `Extract_Meshes` CPU | 0.0035 ms | 0.0036 ms |
| `Extract_ShadowCasters` CPU | 0.0022 ms | 0.0022 ms |
| `Extract_LinkedViews` CPU | 0.0002 ms | 0.0002 ms |
| `Phase_MainColor` GPU | 0.3072 ms | 0.3067 ms |

`Extract_Meshes` run medians span 0.0033 to 0.0035 ms (base) and 0.0035 to
0.0037 ms (now): about 0.1 µs a frame more, at the edge of the spread.
`callgrind` counts 24 instructions a frame in `StraddlingMeshTable::Build` (23 when
the runs were made; the table now also records whether a link is active, which the
passes read to build the clipped pipelines) and 137 in the `ActiveLinksOf` call
before it.

These runs predate the last two edits to the pre-pass (the aperture tests made
inline, each end's frame looked up once). Both sit behind the active-link check, and
`Build` with no links still counts 23 instructions, so the runs were kept.

## The pre-pass against movers and links

`StraddlingMeshBench.Generate` (`runtime_tests`, with `SENCHA_STRADDLING_BENCH_OUT`
set): every mover stands in a linked zone, every other one carries an attachment, and
one in a hundred straddles an opening. Instructions per build, from `callgrind` with
`--toggle-collect='StraddlingMeshTable::Build*'` and a dump before each case
(`--dump-before='*StraddleScene::StraddleScene*'`), 301 builds a case, one of them
cold. After the fixes to the review of the draws (`prepass-instructions.csv`; the
first measurement is `prepass-instructions-before.csv`):

| Links | 1,000 movers | 4,000 | 16,000 |
|---|---|---|---|
| 0 | 24 | 24 | 24 |
| 1 | 206,834 | 822,993 | 3,287,939 |
| 4 | 312,707 | 1,244,650 | 4,972,481 |
| 16 | 736,469 | 2,931,294 | 11,710,641 |

Four times the movers costs 4.0 times the instructions (206.8, 205.7 and 205.5
instructions a mover with one link). Before, a mover cost more in a larger
population (234 to 263 instructions): each entry of the transform propagation order
was looked up by binary search among the near roots, so the search deepened with
their number, and the pass visited every parented entity in the World. Both are
gone: a near root's descendants now come from a lookup by parent
(`PropagationOrderCache::AppendDescendantsOfRoot`). The root walk is 129
instructions a root, from 137, with each end's frame held by value in the array the
walk reads; rejecting a root from its two stored poses before interpolating it, when
both lie past the same side of every end's plane, measured 105 and was dropped: it
saves 11% of a build and carries the condition under which it is valid (a history not
carried or crossing) into the walk beside a second copy of the reach test. Sixteen
times the links costs 3.6 times. Movers in zones without an active link are not
walked, so these counts are for a population crowded into the linked zones.

### Time

The same bench, Release, pinned to one core, no build running, five runs; medians of
each run's mean over 300 builds, in microseconds a frame. Runs agree within 2% except
16 links and 1,000 movers (6%). Each run is in `prepass-time.csv`.

| Links | 1,000 movers | 4,000 | 16,000 |
|---|---|---|---|
| 0 | under 0.1 | under 0.1 | under 0.1 |
| 1 | 10.2 | 40.5 | 171.0 |
| 4 | 16.4 | 65.7 | 269.8 |
| 16 | 43.0 | 171.2 | 696.0 |

One near root with 0, 10,000 or 50,000 unrelated parented entities costs 0.4 to 0.5.

### Parented entities in zones no link touches

One near root with an attachment (two meshes straddle), and 0, 10,000 or 50,000
parented entities stored in a zone nobody walks, one root to ten children. Instructions
per build; the lookup that answers a root's children is built by the first build after
the hierarchy changes, so it is shown apart:

| Unrelated parented entities | before, per build | now, per build | lookup, once | now, without the lookup |
|---|---|---|---|---|
| 0 | 6,431 | 6,571 | 761 | 6,569 |
| 10,000 | 546,719 | 8,028 | 351,557 | 6,860 |
| 50,000 | 2,707,818 | 13,832 | 1,752,339 | 8,010 |

Before, each build visited every parented entity in the World. Now a build costs the
near roots' descendants and the walk, plus 1,441 instructions with 50,000 parented
entities elsewhere: the root query tests each chunk of the root archetype against the
walked partitions, and the 5,000 unrelated roots add chunks to it (`Query.h` and
`StoragePartitionSet.h` lines in `CollectRootsNearOpenings` go from 46,100 to 348,000
over 301 builds). That is a property of `Query::ForEachChunkIn`, not of this pass.
The lookup costs 35 instructions a parented entry, once after the hierarchy changes
and only in a frame where a root is near an opening; a game with no active link never
builds it.

## One mesh half way through a link

`render_host` on `levels/golden_linked_views`, the same cube in both arms: 1.3 m in
front of the opening (`render_host.link clear_of_head_on`) and half way through it
(`straddle_head_on`). These are the count and byte counters whose medians differ; each is constant from frame to frame:

| A frame | in front | half way | more |
|---|---|---|---|
| linked view queue items | 4 | 5 | 1 |
| linked view draw calls | 5 | 6 | 1 |
| shadow caster draws, over six views | 19 | 21 | 2 |
| shadow casters tested | 60 | 66 | 6 |
| main view pipeline switches | 1 | 2 | 1 |
| frame scratch used | 13,936 B | 14,128 B | 192 B |

The main view draws the near half in place of the whole mesh, so its draw count does
not move. The extra work is one draw in the linked view and the far half as a second
shadow caster.

CPU cost, in instructions per extracted frame: `callgrind` over 398 frames an arm with
`--toggle-collect='DefaultRenderPipeline::ExtractRender*'`.

| Where | in front | half way | more |
|---|---|---|---|
| all of `ExtractRender` | 83,324 | 90,443 | 7,118 |
| `StraddlingMeshTable::Build` | 2,594 | 3,791 | 1,197 |
| the linked view's extraction | 26,987 | 29,456 | 2,468 |
| the shadow caster gather | 7,855 | 9,535 | 1,680 |

## Not covered

- Wall-clock and GPU time for drawing the straddling mesh, which is given in
  instructions and draws.
- The straddling mesh is a 12-triangle cube: `render_host` spawns no characters. A
  skinned character adds the same number of items per mesh, with its own vertex count;
  it is posed once (`StraddlingMeshes.ASkinnedMeshIsPosedOnceAndDrawnAsBothHalves`).
- The discard fallback's cost was not measured.
- Movers spread over many zones were not measured.
- The `render_host` counters and `ExtractRender` instruction counts above were taken
  before the descendants lookup and the clipped-pipeline warm-up; `render_host` opens a
  window, so they were not repeated. The pre-pass's own cost is in the table above.
- The CPU time of building the clipped pipelines, which now happens on the first
  frame with an active link: it needs a device, so it was not measured.
