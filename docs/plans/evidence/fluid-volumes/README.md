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

## Again

The surface is `levels/golden_fluid` in the render host, immediate present, `render.profile.mode capture`, with
`render_host.camera.pose` at `0,2.5,1,0,-25` (above), `0,-2,-3,0,0` (below), `-1.5,-3,-10.3,-25,30` (looking up)
and `0,2.5,1,180,0` (dry). Refraction is off with `render.refraction 0` and bloom on with
`render_host.post.bloom 1`. The pool is the fps template's `levels/pool`, and the same with its player start at
`0,-3.2,-8`. Physics is `scripts/bench_sensors.sh`, the `around_*` and `fluid_*` cases. Check that the GPU is at its
full clock: with a build running it fell to 450 MHz, and every figure tripled.
