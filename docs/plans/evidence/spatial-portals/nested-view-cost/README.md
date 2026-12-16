# Spatial portals: what nested views cost

Questions: does nesting change what a game with no links pays, and what does each
view cost as the budget grows?

Verdict: with no links, frame time is inside the run-to-run spread. In the corridor
figure each further view costs about 7 microseconds of GPU time and 1.2
microseconds of extraction at 1280x720.

## Machine and method

- RTX 4060 Laptop GPU (selected), i7-13620H, KWin Wayland, 1280x720 targets,
  2026-12-15. Only the performance cores, immediate present, validation off,
  `r.target_fps 0`, `--settings none`.
- Arms, both `build-profile` (Release): base `803b0b675`, main before nested views;
  now `5486ea222`, nested views, before the linked records moved to storage made on
  demand.
- Runs are interleaved and start only on a quiet machine; a run during which a
  compile started was discarded, and so was any that dropped work. The first 30
  frames of each are dropped.
- Each figure is the median of the runs' medians. `runs.csv` holds every run's.

## With no links

`levels/bench_stress`, scripted camera, ten runs of 3000 frames an arm.

| | base | now |
|---|---|---|
| Frame, median | 0.774 ms | 0.777 ms |
| Frame, p95 | 1.299 ms | 1.306 ms |
| Frame, p99 | 2.045 ms | 2.058 ms |
| `Extract/LinkedViews` | 0.00009 ms | 0.00012 ms |
| Offscreen phase, GPU | 0.0025 ms | 0.0025 ms |
| MainColor phase, GPU | 0.302 ms | 0.302 ms |

Per-run frame medians span 0.765 to 0.797 ms over both arms.

Heap, from `heaptrack` over two runs of 300 frames an arm, here with the linked
records made on demand (base `5276b4e55`, whose renderer is the timing base's):

| Bytes at the peak | base | now |
|---|---|---|
| `DefaultRenderPipeline`, view records included | 40,472 | 15,768 |
| `RenderStatsHistory`, which holds the new counters | 335,872 | 344,064 |
| The linked records (50 KiB once a linked view is drawn) | in the pipeline | not allocated |
| Whole process | 39.9 and 40.0 MB | 40.0 and 40.1 MB |

The whole-process figures differ by less than the runs do from strings and hash
tables elsewhere; the two rows above them are the same in every run of an arm.

## One hop

`levels/golden_linked_views`, link `head_on`, five runs of 2000 frames an arm, now
with `max` 2 and `max_depth` 1, which draws the same one view.

| | base | now |
|---|---|---|
| `LinkedViews`, GPU | 0.0164 ms | 0.0143 ms |
| `Extract/LinkedViews` | 0.0026 ms | 0.0030 ms |

Both the scissored clear and the culling to the scissor are new in the second arm.

## By budget

The same map, link `corridor` (two ends facing each other), `max_depth` 8, five runs
of 2000 frames each. At 8 the area floor ends the chain at six views.

| `render.linked_views.max` | Views drawn | Pixels drawn | `LinkedViews`, GPU | `Extract/LinkedViews` |
|---|---|---|---|---|
| no link in sight | 0 | 0 | none | 0.0001 ms |
| 1 | 1 | 57,888 | 0.0140 ms | 0.0031 ms |
| 2 | 2 | 70,614 | 0.0214 ms | 0.0044 ms |
| 4 | 4 | 79,208 | 0.0347 ms | 0.0069 ms |
| 8 | 6 | 82,686 | 0.0482 ms | 0.0091 ms |

The further views add few pixels, so what they cost here is the fixed part of a view:
its scope, its barriers and its draws. Halving `render.linked_views.scale` at four
views takes the GPU time from 0.0347 to 0.0305 ms.

## What this does not say

The map is small: five queue items a view. A view into a detailed room costs that
room's draws and its pixels. One link was in sight, so this says nothing of selection
among many.
