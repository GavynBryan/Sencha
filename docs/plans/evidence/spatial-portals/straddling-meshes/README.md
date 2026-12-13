# Spatial portals: straddling meshes

Question: what do the clipped halves of `docs/renderer/straddling-meshes.md` cost a
level with no links, a level full of movers, and a frame with one mesh half way
through a link?

In short: frame time with no links is inside run-to-run spread; the pre-pass grows
close to linearly with the movers stored in the linked zones; a mesh half way
through adds one draw to the linked view and one shadow caster. No run dropped work.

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
`callgrind` counts 23 instructions a frame in `StraddlingMeshTable::Build` and 137
in the `ActiveLinksOf` call before it.

These runs predate the last two edits to the pre-pass (the aperture tests made
inline, each end's frame looked up once). Both sit behind the active-link check, and
`Build` with no links still counts 23 instructions, so the runs were kept.

## The pre-pass against movers and links

`StraddlingMeshBench.Generate` (`runtime_tests`, with `SENCHA_STRADDLING_BENCH_OUT`
set): every mover stands in a linked zone, every other one carries an attachment, and
one in a hundred straddles an opening. Instructions per build, from `callgrind` with
`--toggle-collect='StraddlingMeshTable::Build*'` and a dump before each case
(`prepass-instructions.csv`):

| Links | 1,000 movers | 4,000 | 16,000 |
|---|---|---|---|
| 0 | 23 | 23 | 23 |
| 1 | 234,137 | 994,871 | 4,200,384 |
| 4 | 382,013 | 1,584,613 | 6,557,367 |
| 16 | 973,746 | 3,943,585 | 15,985,301 |

Four times the movers costs 4.0 to 4.3 times the instructions, so a mover costs
slightly more in a larger population (234 to 263 instructions with one link); why was
not looked into. Sixteen times the links costs 3.8 to 4.2 times. Movers in zones without an active link are not walked,
so these counts are for a population crowded into the linked zones.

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

- Wall-clock and GPU time for the pre-pass and for the straddling mesh: other builds
  loaded the machine throughout, so both are given in instructions and draws.
- The straddling mesh is a 12-triangle cube: `render_host` spawns no characters. A
  skinned character adds the same number of items per mesh, with its own vertex count;
  it is posed once (`StraddlingMeshes.ASkinnedMeshIsPosedOnceAndDrawnAsBothHalves`).
- The discard fallback's cost was not measured.
- Movers spread over many zones were not measured.
