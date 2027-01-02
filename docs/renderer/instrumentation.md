# Instrumentation

Two independent switches:

- **`SENCHA_ENABLE_RENDER_PROFILING`** (CMake option, ON in `dev`, OFF in the
  `shipping` preset) decides whether the instrumentation bodies are compiled at
  all. No header looks different for it, so a module of a build without it fits an
  engine with it. Code outside the engine asks `RenderDebugViewsAreBuilt()`.
- **`render.profile.mode`** (cvar) decides which tier runs at runtime in a build
  that has them.

## The mode ladder

`RenderProfileMode` (`engine/include/profiling/RenderInstrumentation.h`). Each
mode includes everything below it.

| Mode | Adds |
|---|---|
| `off` | nothing. No timestamp writes, no query resets or readbacks, no history or capture writes, no label commands, no allocations on behalf of profiling |
| `counters` | `RenderStats` per frame plus the history ring, and the CPU scope timings |
| `gpu` | GPU timestamp pools and debug labels |
| `capture` | the capture ring and its export commands |

The mechanism is `ResolveInstrumentationBundle`, a pure function that maps the
active mode plus the candidate stores to a `RenderInstrumentation` whose members
are non-null exactly while their tier is active. `Off` yields an all-null
bundle, which is what makes the off path structurally unable to push a stats
frame or append a capture record. A candidate store that is itself null (no
timestamp support on the device, profiling compiled out) stays null.

The mode is latched once per frame, at the very top of
`FramePhase::ExtractRender`, before any extraction or recording reads the
bundle. One frame therefore sees exactly one mode.

**Consumers cache the bundle pointer, never its members.** The pointer is stable
for the renderer's life; the members flip with the mode.

## Counters

`RenderStats` (`engine/include/profiling/RenderStats.h`). One producer per
field, written on one thread, reset by the mode latch at the top of extraction.

| Group | Fields | Published by |
|---|---|---|
| Identity | `FrameIndex` | the engine, at push time |
| Forward pass | `VisibleObjects`, `DrawCalls`, `SubmittedTriangles`, `PipelineSwitches`, `MaterialSwitches`, `InstancesDropped` | `CountMeshDraws`, from the `MeshForwardPass::DrawStats` that `DrawOpaqueThenDecals` and `DrawBlended` return |
| Decals | `DecalsDropped` | `Renderer::DrawFrameScheduled`, from `RenderFrameHealth` |
| Marks | `DecalMarkPieces`, `DecalMarksWaiting`, `DecalMarksRefused` | `DefaultRenderPipeline::UpdateDecalMarks`, from `DecalMarkStats` |
| Skinning | `SkinnedFirstPose`, `SkinnedRefreshed`, `SkinnedHeld`, `SkinnedAwaitingFirstPose`, `SkinnedBindFallback`, `SkinnedPoseFailures`, `PosedBuffers`, `PosedBufferBytes` | `SkinnedPoseRenderFeature::OnDraw` |
| Lights | `LightsVisible`, `LightsDroppedAtCap`, `ShadowCastingLights` | `DefaultRenderPipeline::PublishExtractionStats` |
| Shadow pass | `ShadowViewsRendered`, `PointShadowFacesRendered`, `ShadowCasterDraws`, `ShadowCastersTested`, `ShadowCastersVisible`, `ShadowCastersDropped`, `ShadowInstanceRuns` | `ShadowRenderFeature::OnDraw` |
| Shadow residency | `ShadowSlotsHeld`, `ShadowCacheHits`, `ShadowRequestsDenied`, `AtlasTiles1024/512/256`, `PointShadowCubesHeld`, `ShadowTileBytes`, `CasterDiffEvents` | extraction, from `ShadowFrameStats` and per-slot info |
| Baked | `ProbeVolumesResident` | extraction, from `ProbeVolumeSet` |
| Particles | `ParticlesLive`, `ParticleCapacity`, `ParticleMemoryBytes`, `ParticleEffectsActive`, `ParticleEmittersActive`, `ParticlesSpawned`, `ParticlesExpired`, `ParticlesRefused`, `ParticleEffectsRefused`, the collision counters, `ParticleEffectsPaused`, `ParticleEffectsFar`, `ParticleEmittersCulled`, `ParticlesVisible`, `ParticleMeshesVisible` | `DefaultRenderPipeline::ExtractParticles`, from the runtime and the extracted frame |
| Particle pass | `ParticlesDrawn`, `ParticleDrawCalls`, `ParticleUploadBytes` | `ParticleRenderFeature::OnDraw` |
| Mesh particle pass | `ParticleMeshesDrawn`, `ParticleMeshDrawCalls`, `ParticleMeshUploadBytes` | `ParticleMeshRenderFeature::OnDraw` |
| Linked views | `LinkedViewsRequested`, `LinkedViewsDrawn`, `LinkedViewsDropped`, `LinkedViewsDepthLimited`, `LinkedViewsBelowArea`, `LinkedViewTargetPixels`, `LinkedViewDrawnPixels`, `LinkedViewTargetBytes`, `LinkedViewTargetsResident`, `LinkedViewQueueItems`, `LinkedViewDrawCalls`, `LinkedViewFallbackDraws` (in views) | `LinkedViewRenderFeature::OnDraw` ([linked-views.md](linked-views.md#counters)) |
| Linked view surfaces | `LinkedViewCompositeDraws`, `LinkedViewFallbackDraws` (in the scene) | `LinkedViewCompositeFeature::OnDraw` |
| Linked view particles | `ParticlesDroppedFromLinkedViews` | `DefaultRenderPipeline::ExtractLinkedViews` |
| Light images | `LightImageCandidates`, `LightImagesPacked`, `LightImagesDropped`, `LightImageShadows`, `LightImageShadowsDenied` | `DefaultRenderPipeline::ExtractLinkedViews`, and `AssignShadowSlots` for the last two ([linked-lights.md](linked-lights.md#counters)) |
| Frame services | `ScratchHighWaterBytes`, `ScratchUsedBytes`, `ScratchBytesPerFrame`, `ScratchAllocFailures`, `PassesSkipped` | `Renderer::DrawFrameScheduled` and the passes |

Counter granularity policy: pass-local totals are maintained **unconditionally**
at run granularity (a handful of increments per run, not per instance), and only
the copy into `RenderStats` is gated on the bundle. That keeps the counters
usable as a test seam in an off build without adding per-frame branches to the
draw loop.

Three pairs are designed to be read together, because either number alone lies:

- `ShadowCastersTested` versus `ShadowCastersVisible` says whether culling is
  doing any work. Tested accumulates over views, so a caster tested by six cube
  faces counts six times.
- `ShadowCasterDraws` versus `ShadowInstanceRuns` says whether batching is
  collapsing casters or drawing them one at a time.
- `InstancesDropped` / `ScratchAllocFailures` / `PassesSkipped` are what stop a
  frame that dropped its scene from reading as a cheap frame.

`RenderStatsHistory` is a 512-frame ring with a `Version` counter that must not
advance while the mode is `off`. That is the mechanical proof the off path
writes nothing.

## Frame health

`RenderFrameHealth` (`engine/include/graphics/RenderFrameHealth.h`) is what the
last recorded frame could not do. Unlike `RenderStats` it is filled in every
build and at every `render.profile.mode`, because a shipped game and an
automated run need the answer without opting into profiling. Read it with
`Renderer::GetLastFrameHealth()`; `FramesRecorded` says whether a new frame was
recorded since the last read.

`LostWork()` is the correctness bit. A run that reports frame times while it is
true measured an emptier frame than the one it asked for, so a benchmark treats
it as a failed run rather than a result.

Passes add to the frame's health through `RendererServices::Health`, so a pass
driven by several features (the forward pass, for the scene and the outline
mask) counts everything it dropped. A failure that recurs every frame logs once
when it starts and once when it stops (`RepeatedFailureLog`), with the counters
carrying the per-frame detail.

## CPU scopes

`CpuScopeTimings` (`engine/include/profiling/CpuScopeTimings.h`). A closed enum,
for the same reason the GPU set is closed: scope identity is compile-time, so no
per-frame string work exists anywhere.

| `CpuScope` | Measures |
|---|---|
| `Extraction` | walking visible meshes into the queue, across every registry, plus the sort |
| `LightSelection` | gathering candidates, scoring, sorting, packing to the cap |
| `ShadowGather` | gathering casters and diffing them against the previous frame |
| `ShadowResidency` | slot arbitration plus stamping grants onto the lights |
| `ShadowRecord` | recording shadow depth views |
| `ForwardRecord` | recording the forward opaque pass |
| `UiUpdate`, `UiExtract` | authored UI layout and recording |
| `ParticleSimulate` | the last particle update, measured in presentation update and reported at extraction |
| `ParticleExtract` | culling, ordering and deriving the visible particles: quads, ribbon joints and mesh instances |
| `DecalMarks` | ageing the marks play has left, cutting new ones out of what they land on, and writing their slots |
| `LinkedViewExtraction` | choosing the frame's linked views and extracting each: queue, lights, particles; the lights links carry into every view |
| `ReflectionExtraction` | finding and hashing the reflection volumes, and extracting the faces the frame draws |

A scope that did not run reads `-1`, not `0`: "not measured" and "measured as
free" are different facts, and a mode below `counters` produces the former for
all of them. Values accumulate rather than assign, which is what lets a scope
that runs once per registry or once per view report a frame total.

`CpuScopeTimer` is the RAII form. A null sink makes every operation a no-op,
which is how the off path pays nothing.

## GPU scopes

`GpuScope`, also a closed enum, two timestamps each:

| Scope | Written by |
|---|---|
| `PhaseOffscreen` | `Renderer::DrawFrameScheduled` around the offscreen bucket |
| `PhaseMainColor` | `Renderer::RecordScenePhases` around the opaque scene bucket |
| `PhaseMirrored` | `Renderer::RecordMirrored` around the mirrored bucket, only on a frame whose blended surfaces read what it draws |
| `PhaseBlended` | `Renderer::RecordScenePhases` around the blended bucket, in whichever scope it records |
| `PhasePost` | `Renderer::RecordPostPhase` around the post bucket |
| `PhaseOutput` | `Renderer::RecordSwapchainPhases` around the present draw |
| `PhaseScreen` | `Renderer::RecordSwapchainPhases` around the screen bucket, only on a frame with screen effects |
| `ShadowViews` | `ShadowRenderFeature::OnDraw` |
| `ForwardOpaque` | `MeshRenderFeature::OnDraw`, the opaque items and the decals on them |
| `UiTextures` | `UiTextureTargets::Record`, only on a frame it redraws a target texture; absent on the frames it skips |
| `Particles` | `ParticleRenderFeature::OnDraw`, only on a frame with particles to draw |
| `ParticleMeshes` | `ParticleMeshRenderFeature::OnDraw`, only on a frame with mesh particles to draw |
| `LinkedViews` | `LinkedViewRenderFeature::OnDraw`, around every linked view together, only on a frame that draws one |
| `FluidRipples` | `FluidRippleMapPass::Record`, only on a frame with waves on a fluid in view |
| `SceneCopy` | `Renderer::CopySceneColor`, only on a frame in which a blended or a polished surface reads the scene's colour |
| `Reflections` | `ReflectionCaptureFeature::OnDraw`, only on a frame that draws faces of a room's picture or puts it in its slot |
| `ForwardPolished` | `PolishedMeshRenderFeature::OnDraw`, only on a frame with a polished surface in view of a reflection volume |

Each scope is also wrapped in a `VK_EXT_debug_utils` label with the same name,
so a RenderDoc or Nsight capture shows the same tree. Pipelines are given object
names at creation (`Forward/StandardLitBack` and friends), which costs nothing
per frame.

Timestamps use `vkCmdWriteTimestamp2` at `ALL_COMMANDS`, so a span measures
everything between the two writes rather than a single stage.

## Debug views

`SENCHA_ENABLE_RENDER_PROFILING` only. Set `render.debug.view` to select a
channel; the value reaches the shader through `MeshViewUniforms::DebugView` and
switches the forward pass to the debug pipeline family.

| Value | `RenderDebugView` | Shows |
|---|---|---|
| `none` | `None` | normal shading |
| `world_normals` | `WorldNormals` | final shading normal |
| `normal_map` | `NormalMap` | tangent-space sample |
| `normal_delta` | `NormalDelta` | difference between geometric and mapped normal |
| `diffuse` | `Diffuse` | diffuse term only |
| `specular` | `Specular` | specular term only |
| `emission` | `Emission` | emissive term only |
| `roughness` | `Roughness` | resolved roughness |
| `light_complexity` | `LightComplexity` | heat map of lights iterated per fragment |
| `shadow` | `ShadowFiltered` | filtered shadow visibility |
| `shadow_raw` | `ShadowRaw` | unfiltered depth comparison, through the nearest samplers at set 2 bindings 4 and 5 |
| `overdraw` | `Overdraw` | additive, depth-test off, color cleared first |
| `baked_direct` | `BakedDirect` | the lightmap term |
| `lightmap_texels` | `LightmapTexels` | lightmap texel density |
| `baked_ao` | `BakedAo` | the AO plane |
| `reflections` | `Reflections` | what the room's picture holds of each surface, laid back over the room; black where no volume has one |
| `reflection_blur` | `ReflectionBlur` | the same, sharp at the volume's low x side and as the roughest surface shows it at the high one |

The production shader contains no debug branch. The debug family is a separate
fragment shader compiled only when profiling is enabled.

## Capture

`RenderCapture` (`engine/include/profiling/RenderCapture.h`) is a bounded ring
of `{TimingFrameSample, RenderStats}` records. Ring memory is allocated when
recording first starts, never at engine startup, and all string and JSON work
happens inside the explicit serialize calls.

| Command | Effect |
|---|---|
| `render.capture.start [frames]` | arm recording for N frames, or until stopped when N is 0 or absent. Requires `render.profile.mode capture`, and errors otherwise |
| `render.capture.stop` | disarm |
| `render.capture.write <path>` | serialize. `.csv` writes CSV, anything else writes JSON |
| `render.capture.output` | when non-empty in capture mode, per-frame records are written to this path |

The serialized format is the machine-analysis interface, not a log: a
schema-versioned envelope (`RenderCapture::kSchemaVersion`), stable keys, explicit units
(`_ms`, `_bytes`, `_count`).

A `_gpu_ms` column is read back when the frame's slot comes round again, so it is the time of the frame
`GraphicsConfig::FramesInFlight` rows earlier, two by default. The counts beside it in its row are not that frame's.

`SetEnvironment` records device, driver, validation state, and the build: the
program's (`build`), the engine's when it was given one (`engine_build`), and the configuration
(`build_type`). [building.md](../building.md), "Build ids", says where they come from. A capture
that cannot name the machine and build it came from cannot be compared against
one from another machine.

`GetVersion()` advances only on `Append`, which proves no capture writes happen
outside capture-mode recording.

## Runtime panels

`SENCHA_ENABLE_DEBUG_UI` builds the ImGui overlay (grave key toggles it), which
hosts `engine/src/debug/RenderStatsPanel.cpp` and `TimingPanel.cpp`. The overlay
ships ON, in game builds and in Kyusu, and is engine-owned in `Engine::Run`; a host
opts out per process with `EngineConfig.Console.UiEnabled = false`. Both windows start
closed and open from its toolbar. Keeping one on screen while playing, and how the overlay
shares the window's input, are in [the debug overlay](../debug/overlay.md).

## Bench harness

`scripts/bench_render_ab.sh` runs a deterministic render-host flythrough N times
and writes one chrome://tracing frame trace per run.

```sh
scripts/bench_render_ab.sh <app-binary> <game-module> <content-root> <out-dir> <runs> <frames> <map>
```

What makes a run comparable:

- `render_host.camera.scripted` follows a fixed orbit, so every run renders an
  identical view sequence.
- `app.exit_after_frames` self-terminates the run.
- `frame.trace.output` writes the trace.
- `SENCHA_PRESENT_MODE=IMMEDIATE` and pacing off, so frame times reflect work
  rather than the vsync interval.
- The process is pinned to the performance cores on hybrid CPUs (override with
  `SENCHA_BENCH_CPUS`), because an unpinned run reports the scheduler's choices
  as if they were the renderer's cost.
- Validation is off by default (it costs about 4.8x on CPU render recording);
  `SENCHA_VALIDATION=1` keeps it on for a correctness pass.

Every run is checked before it counts: a run whose assets fell back to defaults,
or whose frames dropped work the scratch could not carry, fails the whole
invocation. Companion analyzers: `scripts/bench_trace_stats.py`,
`scripts/capture_stats.py`, `scripts/scope_scale_stats.py`.

Scene generators for the scaling axes live beside them
(`gen_light_stress_scene.py`, `gen_caster_scale_scene.py`,
`gen_flat_plane_smesh.py`).

## CI guards

| Script | Guards |
|---|---|
| `scripts/check_render_profiling_off.sh [off-build-dir]` | that an OFF build carries no instrumentation. Part A is a source invariant; Part B inspects object files of an OFF-configured build, which is the discriminating artifact (release binaries drop symbols anyway) |
| `scripts/check_render_portability.sh` | that the render layer reaches the OS only through SDL, VMA, and the Vulkan loader |

Both are wired into the CI workflow along with a Windows leg.
