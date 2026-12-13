# Spatial portals: the zero-link path

Question: what does a world with no links pay for link support? Plan 07 claims
the zero-link path is unchanged (§1) and asks for baselines on a world with links
absent (§6.1). The particle step's own no-link comparison is in
`docs/particles/runtime.md`, Benchmarks, "Through a link".

Acceptance, set before the runs:

- frame time and every GPU phase are inside run-to-run spread of the build before link code;
- no linked-view target, surface or scratch memory exists;
- whatever link systems still run per frame is counted and named.

Verdict: the first two hold. The third is about 3,300 instructions a frame,
two thirds of it two debug-draw cvar reads (Game update, below).

## Machine and method

- RTX 4060 Laptop GPU (selected), i7-13620H, KWin Wayland, 2026-12-12.
- Arms, both `build-profile` (Release):
  - base `1c28c90d6`, the merge of the spatial portals plan, before any link code;
  - now `816274f9f`, main after #254.
  302 commits separate them, the particle system among them, so whole-process
  figures mix in every feature that landed.
- Scene: `test/fixtures/content`, `levels/bench_stress`, which has no links.
  `render_host` with the scripted camera, immediate present,
  `r.target_fps 0`, `--settings none`, 3000 frames a run, first 30 dropped.
  Ten runs per arm, interleaved base/now, on an idle machine.
  `scripts/bench_render_ab.sh <app> test/fixtures/content <out> 1 3000 levels/bench_stress`
  with `--settings none` added to its host command, so `r.target_fps` stays out of
  saved settings; `scripts/bench_trace_stats.py --warmup 30 --compare base=... now=...`.
- Per-run figures are in `runs.csv`.

## Frame time

| | median | p95 | p99 | mean |
|---|---|---|---|---|
| base | 0.8785 ms | 1.8540 ms | 2.2960 ms | 0.9558 ms |
| now | 0.8760 ms | 1.8450 ms | 2.2700 ms | 0.9481 ms |

Per-run medians span 0.864 to 0.910 ms (base) and 0.858 to 0.901 ms (now): the
arms are inside each other's run-to-run spread.

## By scope (capture medians, pooled frames)

| Scope | base | now |
|---|---|---|
| `Extract_LinkedViews_cpu_ms` | absent | 0.0002 ms (p99 0.0003) |
| `Extract_Meshes_cpu_ms` | 0.0031 ms | 0.0035 ms |
| `Extract_Lights_cpu_ms` | 0.0086 ms | 0.0084 ms |
| `Extract_ShadowCasters_cpu_ms` | 0.0021 ms | 0.0022 ms |
| `LinkedViews_gpu_ms` | absent | not recorded: no pass ran |
| `Phase_MainColor_gpu_ms` | 0.3062 ms | 0.3062 ms |
| `Phase_Offscreen_gpu_ms` | 0.0025 ms | 0.0025 ms |
| `Phase_Output_gpu_ms` | 0.0092 ms | 0.0092 ms |

Every `linked_view_*` counter, `linked_views_requested_count`,
`relocations_count` and `scratch_linked_view_surfaces_high_water_bytes` read 0
in every frame: no linked-view target, surface or scratch byte exists. The mesh
extraction difference, 0.4 µs a frame, is not attributed; the displaced-entity
check and other changes to extraction landed between the arms.

## Game update

From the same traces (1 µs resolution), means per run: `FixedTick` is 0.030 ms in
both arms. `ScheduleTicks` is 3.3 to 3.8 µs (base) and 4.7 to 5.3 µs (now) in
every run; `Update` and `ExtractRender` overlap between arms.

The only PreSimulate systems added between the arms are `ResolvedLinksSystem`
and `LinkTraversalSystem`. One headless `callgrind` run of now (599 frames)
counts their cost with no links, in instructions per frame:

| Where | Instructions |
|---|---|
| `ResolvedLinksSystem::Draw` and `LinkTraversalSystem::Draw`: the debug-draw cvar read, which copies and lowercases its name (`CanonicalConsoleName`) | about 2,360 |
| `ResolvedLinks::Update`: four change queries over no chunks | about 200 |
| `LinkTraversalSystem` FixedLogic and Physics | about 480 |
| the rest of both PreSimulates | about 250 |

About 3,300 instructions, roughly 1 µs here; the PreSimulate part, about 2,800, is
the `ScheduleTicks` step. Command, from the content directory:
`valgrind --tool=callgrind <app> --headless --settings none +set app.exit_after_frames 600 +map levels/bench_stress`,
then `callgrind_annotate --inclusive=yes`.

## Memory

Peak RSS, ten runs each: base 284 to 301 MB, now 330 to 346 MB. The difference
spans all 302 commits; the heap below finds little of it in link code.

One `heaptrack` run of now (600 frames, same scene) attributes the heap: peak
39.7 MB, of which 25.7 KB sits under link code (16.2 KB in
`LinkedViewCompositeFeature::Setup`, 4.3 KB registering `LinkTraversalSystem`,
1.3 KB registering `ResolvedLinksSystem`, the rest relocation schema and
per-view frame objects). `heaptrack <app> ...` with the timed run's arguments
and 600 frames, then `heaptrack_print --flamegraph-cost-type peak`. The rest of RSS is driver, shader and library
mappings, which heap tracking does not see; the linked-view counters above show
no GPU allocation.

## Not covered

- `render_host` spawns no characters or projectiles: the per-character crossing
  checks with links absent are not exercised.
- Particle simulate is idle in this scene; see the particle benchmarks.
- Cook time per step was not measured.
