# What fluid volumes cost

GPU times are from the Intel iGPU at 1920x1080 and its full clock (1500 MHz), median of at least 700 frames, at
`69df6313b`. Physics is the `profile` build of `SensorObservationBench` on one pinned core. `summary.json` has every
scope and the 99th percentiles.

| What | Measured | Estimate | Limit |
|---|---|---|---|
| Underwater effect, submerged | 0.44 ms | 0.6 to 0.9 | 1.0 |
| Underwater effect, dry | 0: the phase records nothing | 0 | any |
| Surface over most of the view, four shadowed lights, no refraction | 1.47 ms | 0.1 to 0.3 | 0.5 |
| The same with refraction | 1.72 ms | | |
| Copy of the scene, full size | 0.25 ms | 0.5 to 0.7 | 0.6 |
| Looking up through the surface, bloom on, underwater effect added | 4.5 ms, summed | under 6.9 | 6.9 |
| A frame of the fps template's pool, submerged | 3.4 ms | | 6.9 |
| Buoyancy, 600 bodies moving | 0.041 ms a tick | | |
| Buoyancy, 100 bodies moving | 0.006 ms a tick | | |
| Buoyancy, 600 bodies asleep | 0.022 ms a tick | 0 | |

- **The surface is over its limit.** The estimate left out the lights, which a fluid is lit by as anything else is.
  Of the 1.72 ms, the four lights take 0.73 (0.17 of it their shadows), refraction about 0.3, ambient light 0.05
  and the ring map 0.04. The frame it is in stays inside the budget, so the limit was kept as a finding, not met.
- **The copy stays full size**, as it costs less than half size was expected to.
- **Refraction first cost 2.49 ms**, and 2.10 switched off, because the shader no longer fitted 16 pixels at a time:
  `docs/renderer/material-shaders.md`, "What is held through the lights".
- **A sleeping body costs a look-up**, 37 ns, which the plan had hoped to be nothing.
- **Not measured:** a Loss Function water level, the surface by how many rings are on it, and replayed swim ticks.

## Moving water

The four steps of [moving-water.md](../../moving-water.md), measured the same way on 2026-12-20. The surface is
`levels/golden_fluid` from above, and the pool is the fps template's with crates dropped in it.

| What | Measured | Limit |
|---|---|---|
| Simulating and drawing the waves' map, median | 0.087 ms | 0.15 |
| The same, 99th percentile | 0.13 ms | 0.25 |
| Surface with refraction, not cut | 1.72 ms | |
| Cut into cells of 1 m | 1.82 ms | 1.87 |
| Cells of 0.5 m, the default | 1.93 ms | 1.87 |
| Cells of 0.25 m, as first planned | 2.24 ms | 1.87 |
| Three splashes at once, the eye in one, at their peak | 0.25 ms | 0.10 for one |
| The same without soft edges | 0.17 ms | |
| The same without soft edges or light | 0.17 ms | |

- **A finer grid costs by its small triangles.** Far off they are a few pixels wide, and pixels along their edges are
  shaded twice. So the default cell is 0.5 m rather than 0.25 as first planned, and is 0.06 ms over the limit. A wave is a metre
  or more long, and the light on it is worked out per pixel, so the picture did not change to the eye.
- **Lighting a splash costs nothing that can be measured**, as it is done at the corners.
- **The surface's shader still runs on 16 pixels at a time.**

## Lights worked out at the corners

The same view on 2026-12-23, with only the lights changed. The level's four stand for 4 lamps, all with `cast_shadows` on
or all with it off. For 12 they are placed twice more, each time moved 2.5 m along X and -1.5 m along Z, at a third
of the intensity. The level itself now has one of its four with a shadow, which no row here does.

| Lights | Before | After |
|---|---|---|
| 4 without shadows | 1.90 ms | 1.49 ms |
| 12 without shadows | 3.57 ms | 2.21 ms |
| 4 with shadows | 2.32 ms | 2.45 ms |

- **The diffuse light of a lamp without a shadow costs nothing that can be measured**: with the glints taken out, 12
  lamps take 1.12 ms, and no lamps 1.13. What is left, 0.09 ms a lamp, is its glint, and mostly deciding where it shows.
- **A lamp with a shadow costs 0.03 ms more than it did**, for being told apart from the others. A view has a few of
  those and may have dozens of the rest.
- **The surface's shader still runs on 16 pixels at a time.**
- **At the most cells a surface may have**, 65536, 12 lamps took 19% less than before. That was timed without the
  cheap test for a glint, so what is there now should take less again.

Times are scaled to the full clock: the surface's over the opaque pass's in the same frame, times the opaque pass's at
the full clock. Builds on the machine lowered the clock in some runs. Two runs agree within 0.02 ms.

## Again

The surface is `levels/golden_fluid` in the render host, immediate present, `render.profile.mode capture`, with
`render_host.camera.pose` at `0,2.5,1,0,-25` (above), `0,-2,-3,0,0` (below), `-1.5,-3,-10.3,-25,30` (looking up)
and `0,2.5,1,180,0` (dry). Refraction is off with `render.refraction 0` and bloom on with
`render_host.post.bloom 1`. The pool is the fps template's `levels/pool`, and the same with its player start at
`0,-3.2,-8`. Physics is `scripts/bench_sensors.sh`, the `around_*` and `fluid_*` cases. Check that the GPU is at its
full clock: with a build running it fell to 450 MHz, and every figure tripled.
