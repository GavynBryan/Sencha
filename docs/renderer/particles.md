# Particles

How the particle runtime's particles reach the screen: extraction into render
form, the facing modes, ribbons, mesh particles, the passes, ordering, and the
budgets. The runtime itself (storage, clock, limits) is in
[particles/runtime.md](../particles/runtime.md).

An emitter's `render` picks what its particles draw (`ParticleRenderMode`): a
quad each (`billboard`, the default), one strip through them (`ribbon`), or a
mesh each (`mesh`). The rendering configuration is the effect's own data, never
a `Material`; it reuses the texture cache, the mesh cache and the effect's data
asset dependencies.

Code: `render/extract/ParticleExtraction.h`, `render/feature/ParticleRenderFeature.h`,
`render/feature/ParticleMeshRenderFeature.h`, `graphics/vulkan/ParticlePass.h`,
`graphics/vulkan/ParticleMeshPass.h`, `engine/shaders/particle_billboard.*.glsl`,
`engine/shaders/particle_mesh.*.glsl`.

## Path

1. **Extraction** (`DefaultRenderPipeline::ExtractParticles`, in
   `FramePhase::ExtractRender`, after the meshes). `ParticleExtractor` reads the
   World's `ParticleRuntime` and writes a `ParticleRenderFrame` the feature
   holds by reference: the debug-line pattern (channels, extraction, frame). The
   backend never reads the runtime's storage. Each view of the frame has its own
   `ParticleRenderFrame`, extracted, culled and sorted for its own camera: the
   main view's here, each linked view's after the main view's lights
   ([linked-views.md](linked-views.md)), drawn in its target by the same passes.
2. **Recording, mesh particles** (`ParticleMeshRenderFeature`,
   `RenderPhase::MainColor`, staged after `runtime_sky`; `runtime_mesh` depends
   on it). `ParticleMeshPass` uploads the frame's mesh instances and draws each
   run of one mesh as an indexed instanced draw, opaque, before any mesh surface.
3. **Recording, quads and ribbons** (`ParticleRenderFeature`, `RenderPhase::Blended`,
   staged with a dependency on `runtime_blended_meshes`). `ParticlePass` uploads the
   frame's instances to the frame scratch and draws them in one instanced call.

## Extraction

- **Culling.** Each emitter is culled as a whole against the view frustum by
  its drawn bounds (`ParticleDrawnBounds`, `particles/ParticleBounds.h`): the box
  of its particles' positions as of this frame's step, grown by the emitter's
  `MaxReach` (the farthest a corner of its quad gets from its position: its
  largest size at its largest size scale, turned, plus half its longest stretch
  for a velocity-facing quad). A local-space emitter's box is in its frame's
  space and is carried to world space through the frame (`TransformAabb`) before
  culling. Hoshi's bounds mark and the runtime's level of detail read the same
  function.

  The bounds are *maintained while stepping*, not derived from an authored
  reach: every step recomputes the box from where the particles are, so a
  particle that travelled far from its emitter, a trail laid along a
  projectile's whole flight, or particles left behind in a zone their emitter
  has since left are culled by where they are now. An authored reach around the
  emitter would have to cover the whole path a moving emitter ever took, which
  nothing bounds. The cost is folded into the step's integration loop (a min
  and max per particle). A culled emitter has no quad in view
  (`CullingNeverHidesAQuadInView` checks every quad against the frustum under
  120 cameras around every facing, in world and local space, and a trail laid
  across 100 m; `AZoneCrossingTrailIsCulledByWhereItsParticlesAreNotWhereItStarted`
  views only the far end of a trail whose source zone has unloaded).
- **Which emitters.** The runtime hands extraction only what is drawn this
  frame (`ParticleRuntime::ForEachEmitter`): the local-space particles of an
  anchored instance whose entity is hidden are left out; world-space particles
  are drawn whatever became of the entity or zone that spawned them
  ([particles/runtime.md](../particles/runtime.md), "Instance kinds").
- **Order.** Visible emitters are ordered farthest first by the distance of
  their bounds centre from the camera, through `BuildBackToFrontOrder`
  (`render/BackToFrontOrder.h`), the same function the forward pass's blended
  meshes use (`BuildTransparentOrder` calls it with the items' world bounds).
  An emitter whose definition sets `sort` also orders its own particles
  farthest first, through the same function; others keep storage order. The
  function takes each squared distance once into a 64-bit key (its bits
  inverted above the index), so the sort compares integers and ties still break
  by index, which keeps the order deterministic whenever the caller's is.
  Blending depends on order, so this is a correctness sort, not a state
  optimisation. It sorts by distance rather than projected view depth because
  distance needs nothing but the camera position (no forward axis to get wrong
  per host), and the cases where either goes wrong (large coplanar surfaces
  crossing at grazing angles) are the same for both. Its order and key vectors
  are scratch the caller keeps, cleared and refilled, never shrunk. Sorting costs O(n log n) per sorted emitter per frame and is opt-in per emitter;
  additive emitters cannot ask for it, since order does not change them, and
  neither can ribbons (drawn in spawn order) or meshes (opaque). Mesh emitters
  are ordered the same way in a list of their own.
- **Derivation.** Each particle's size, colour, opacity, turn and flipbook
  frame are derived from its emitter's lifetime tables and its seed
  (`ParticleHalfSize`, `ParticleTurnAt`, `ParticleFrameOf`, inline in
  `particles/ParticleSampling.h`); nothing is interpreted or allocated per
  particle. A draw the record does not use is not made: a quad that does not
  turn (upright, along its velocity) draws no turn, a ribbon joint neither turn
  nor frame, an emitter with one start frame no frame. The colour is multiplied by
  the one its effect was asked for in (`ParticleEmitterView::Color`).
  A local-space particle's position is placed by its frame's position and
  rotation; a sorted local-space emitter sorts against the camera brought into
  its space, so its order matches the world-space one.
- **Textures.** An emitter's texture path resolves to a bindless index through
  `TextureCache` the first time it is drawn, cached per effect slot and its
  serial (which changes on reload). A texture not yet resident draws as a plain
  square and is asked for again next frame. The texture is kept alive by the
  effect's data-asset dependency, which the runtime's effect lease holds.
- **Meshes.** A mesh emitter's mesh path resolves to a `StaticMeshHandle`
  through `ParticleMeshSource::Find` the same way, cached beside the texture, and
  the handle is read through `ParticleMeshSource::Get` each frame. A mesh not
  resident is asked for again next frame; the effect's dependency keeps a
  resident one alive, so its handle holds while the slot holds the effect.

### Extraction across workers

Extraction is planned on the frame thread and written in fixed ranges. The
plan culls, orders the emitters, keeps the budget, resolves textures and mesh
residency (both caches are the frame thread's) and builds the mesh draws; it
then sizes each stream to exactly the records kept and gives every unit a
range of it: a plain quad or mesh emitter in ranges of at most
`ParticleExtractor::kRecordsPerJob` (4096) records, each starting at a known
storage block, and a sorted emitter or a ribbon as one range, since its sort or
its joints' neighbours need the whole emitter. Writing a range reads only the
runtime's state, which nothing changes during extraction, and writes only its
own records, with its own thread's scratch lists for a sort or a ribbon's
joints. When the frame keeps at least `ParticleExtractor::kParallelRecords`
(32768) records and the pipeline has a `JobSystem` with workers
(`DefaultRenderPipeline::SetJobs`, the engine's frame lane), the ranges go
through one `ParallelFor` with the caller taking part; otherwise, or with
`JobSystem(0)`, they are written in order on the calling thread. Either way each
record is the same function of the same inputs at the same place, so the stream
is the same bytes whatever the worker count
(`ParticleExtraction.RecordsWrittenAcrossWorkersAreTheSerialRecords`, with every
facing, a sorted flipbook emitter, a ribbon, meshes, a local-space instance and
both budgets cutting an emitter, over 0, 1, 3 and 8 workers).

The streams are not cleared between frames: each is resized to the frame's
count, so a frame that keeps as many records as the last zeroes nothing before
rewriting them. The plan's lists and each thread's scratch keep their peak
capacity and add no limit: ranges number at most the visible emitters plus one
per 4096 records kept, and a thread's scratch holds at most one emitter
(`kMaxParticlesPerEmitter`, 16384 particles). Hoshi's preview extracts serially.

The threshold is set by measurement on the benchmark machine
([particles/runtime.md](../particles/runtime.md), "Benchmarks"): one dispatch
there costs about 15 µs, against the roughly 300 µs measured under WSL2 in
`docs/ecs/parallelization.md`, and 32768 of the cheapest records (camera-facing
quads) take about 0.47 ms serially, which four threads write in about 0.13 ms.

### The instance record

`ParticleRenderInstance`, 32 bytes:

| Bytes | Field | Holds |
|---|---|---|
| 0-15 | `Position`, `HalfSize` | world position, half the quad's width |
| 16-19 | `Color` | premultiplied linear RGB stored as its square root (eight bits where dark smoke needs them), coverage alpha beside it |
| 20-23 | `EmissiveShape` | low half the emissive scale as a half float; high half the turn (16 bits of a revolution) or, for an axial quad, the half float metres its stretch adds to its half length |
| 24-27 | `AxisSoft` | low 24 bits the axis of an axial or across quad, octahedral, two 12-bit coordinates (`math/OctahedralVector.h`); high 8 its soft edge in centimetres |
| 28-31 | `Appearance` | 12 bits the bindless texture (`0xFFF` none), 4 bits flipbook columns less one, 4 bits rows less one, 8 bits the frame, 2 bits the quad shape, 1 bit `kParticleRibbonEnds`, 1 bit `kParticleLit` |

A ribbon joint (shape `Ribbon`) uses the same fields for a joint: `HalfSize` is
half the strip's width there, the high half of `EmissiveShape` how far through
its life the particle is (the texture's v, in 1/65535ths), `AxisSoft`'s axis the strip's
direction there, and `kParticleRibbonEnds` marks the last joint of a strip.

The facing modes fit in the 32 bytes the camera-facing record already had:
emissive moved to a half float (its bound, 1000, and its eight bits of colour
need no more), the flipbook's grid to 4 bits a side (16 x 16 at most) and the
texture to 12 bits (the bindless table holds 1024), which freed the 32 bits of
the axis and the 16 of the stretch. Bytes per instance, the upload per frame and
the scratch the budget below draws are therefore unchanged: 2 MiB at the default
65536 drawn particles. The vertex shader derives each quad from the record and
the camera; nothing about an emitter is looked up per vertex.

## Facing

An emitter's `facing` picks the quad its particles draw (`ParticleFacing`). It
is data on the effect: extraction writes the quad's shape, axis and stretch into
each record, and the one vertex shader builds three shapes from them
(`ParticleQuadShape`).

| `facing` | Shape | What extraction writes |
|---|---|---|
| `camera` (default) | facing: along the camera's right and up, turned | the turn |
| `velocity` | axial: long along the particle's velocity, turned about it to face the camera | the velocity's direction (turned into world space for a local-space particle), and the stretch: `min(speed x stretch, max_stretch) / 2` metres added to the half length |
| `upright` | axial along its `facing_axis`, with no stretch | that axis |
| `flat` | across that same axis, turned in its plane | that axis and the turn |

The `facing_axis` is the up of the state's gravity frame (`up`), or the axis its instance was put with (`normal`), as a
contact effect is with the normal of what was struck. The second is what a ring on a wall lies across. It is taken as the
particle is drawn, so it turns with what the effect is attached to, and a link the state goes through turns it too.

An axial quad is long along its axis *as seen across the line of sight*: the
shader projects the axis onto the plane facing the camera and scales the stretch
by how much of it is left, so a spark flying straight at the camera shrinks to a
square of its size rather than vanishing edge on. An axis exactly along the line
of sight falls back to the camera's up. The texture's top leads along the axis.

A velocity-facing particle slower than `kParticleStillSpeed` (1 mm/s) has no
direction: it draws as an unturned camera-facing square of its size. A particle
slowing to a stop shortens smoothly to that square and then turns to the
camera's up; a colliding one that comes to rest does the same.

`velocity` and `upright` quads keep their turn, so the compiler refuses a
`rotation` or `spin` on them; `stretch` and `max_stretch` apply only to
`velocity`. The stretch is the stored velocity, so turbulence's wander (which
moves positions, not velocities) does not stretch a particle, and a local-space
particle stretches by its velocity relative to its emitter. The extraction cost
of each mode is measured in [particles/runtime.md](../particles/runtime.md),
"Benchmarks".

## Ribbons

A ribbon emitter draws one camera-facing strip through its living particles in
the order they spawned, oldest first, ending at the emitter itself while it
still emits. Width and colour come from the same lifetime tables and seed as a
quad's size and colour; the texture runs across the strip in u and along each
particle's life in v (0 at the emitter). Projectile trails are the consumer
(`ribbon_trail.sdata`).

- **Spawn order** is the order the particles are stored in: the runtime keeps it
  through expiry and block reuse rather than sorting each frame
  ([particles/runtime.md](../particles/runtime.md), "Ribbons: spawn order is
  storage order"). Extraction sorts nothing for a ribbon.
- **The head.** While the emitter still emits (playing, presented, its emission
  not finished), extraction appends one more joint at the emitter's frame origin
  (`ParticleEmitterView::Head`), drawn as a particle aged zero with the newest
  particle's seed, so the strip reaches the projectile rather than stopping at
  the last particle spawned. A suspended, hidden, ended or finished emitter has
  no head; the strip then ends at its newest particle.
- **Joints.** Each particle becomes one record (`ParticleQuadShape::Ribbon`)
  holding its position, half width, colour, life and the strip's direction there:
  from the joint before it to the joint after it, or along the first or last
  segment at an end. The direction is world space and independent of the camera,
  so the shader needs only a joint and the next one.
- **Segments.** The vertex shader draws, for each joint not marked
  `kParticleRibbonEnds`, the quad from it to the next record: each end placed
  across the camera's view of its joint's direction, half its width each side
  (a direction along the line of sight falls back to the camera's right).
  Neighbouring segments place a shared joint's corners from the same record, so
  the strip has no cracks. A joint that ends its strip draws nothing.
- **Breaks.** A teleport or a crossing through a mapping (the serial of the
  anchor's drawn pose changing), a return from hidden, or a resume from an
  authored pause after moving breaks the strip: the last joint before the break
  ends its strip and the first after starts a new one, including the head while
  nothing has spawned since the jump. A strip never draws across the jump. Local-space ribbons are not broken by a jump,
  since their particles move with their frame.
- **Culling and zones.** A ribbon is culled by its particles' box and its head,
  grown by half its widest width (`MaxReach`), so a trail that crossed into
  another zone is drawn where its particles are, and a trail whose anchor was
  lost (its zone unloaded, its entity destroyed) keeps its strip without a head
  (`ATrailWhoseAnchorIsLostKeepsItsStripWithoutAHead`).
- **Cost.** A joint costs what a camera-facing quad does plus reading its
  neighbours' positions; a ribbon of n particles writes n + 1 records. Measured
  under [particles/runtime.md](../particles/runtime.md), "Benchmarks".

The compiler refuses on a ribbon what it cannot draw: bursts, a rate together
with a per-metre emission, `rotation`, `spin`, `sort`, `facing`, a flipbook,
`mesh` and `orient`.

## Mesh particles

A mesh emitter draws a static mesh asset (`mesh`, an `asset://` reference to a
`.smesh`) for each particle. The mesh is a dependency of the effect
(`AssetType::StaticMesh`, beside its textures), so it loads with the effect
through the data loader and stays resident while any instance plays it; there is
no loader of its own. Debris chunks are the consumer (`settling_debris.sdata`).

- **Size.** A mesh is scaled so the sphere about its origin holding its bounds is
  the particle's size across (size, times size over life). `MaxReach` is half
  that, whatever the mesh, so the compiler needs no mesh and culling by the
  particles' box grown by it never hides a mesh in view
  (`AMeshIsScaledToItsSizeAndNeverReachesPastItsReach`).
- **Orientation** (`orient`). `tumble` (default) turns the mesh about an axis
  drawn from the particle's seed by its rotation plus spin times its age, and
  holds the turn it had when it came to rest; `velocity` points the mesh's
  forward (-z) along the particle's velocity, turned about it by its rotation and
  spin, and falls back to tumbling while the particle is slower than
  `kParticleStillSpeed`.
- **Opaque.** A mesh particle writes depth and is drawn in `MainColor` after the
  sky and before every mesh surface (`runtime_mesh` depends on
  `runtime_particle_meshes`), so blended surfaces test against
  it: a chunk behind glass is seen through the glass, unlike a quad. Opaque
  needs no sort and fits the existing pass structure without a change to the
  forward pass. The compiler therefore refuses `additive`, `sort` and an opacity
  over life other than 1 on a mesh emitter: a chunk that should vanish shrinks
  with `size_over_life`.
- **Shading.** A mesh particle is lit by the ambient hemisphere alone: the
  forward path's ambient term (`AmbientSky` above, `AmbientGround` below, the
  `MinAmbient` floor) from the frame's `RenderLightSet`, pushed as constants,
  times its colour over life and, if the emitter names one, its texture sampled
  at the mesh's first UV. `emissive` above 1 adds its colour times the excess as
  glow. It is not lit by point or spot lights, receives and casts no shadows,
  samples no probes or baked light, and uses none of the mesh's materials. The
  vertex normal is turned with the mesh; no normal map.
- **Record.** `ParticleMeshInstance`, 32 bytes: position, scale, the turn as four
  16-bit normalized quaternion components, colour (square roots of linear RGB)
  and the emissive half float with the 12-bit texture.
- **Runs.** Mesh instances are written farthest emitter first; consecutive
  instances sharing a mesh form one run (`ParticleMeshDraw`), one indexed
  instanced draw through `MeshDrawSubmitter`, the forward and shadow passes' bind
  dedup and draw. Emitters with one mesh drawn one after another share a draw, so
  a frame records at most one draw per visible mesh emitter, usually far fewer.

## The pass

The vertex shader expands four corners per instance from `gl_VertexIndex` as a
strip and places them by the record's quad shape (Facing, above). It reads the view block
(`MeshViewUniforms`, uploaded by the pass for itself) for the eye-relative view-projection
([shaders.md](shaders.md#projecting-from-the-eye)), the eye and the lights, and 32 bytes of push constants for
the camera's right and up. Binding 1 reads the same instance stream one record on (four of
its fields), so a ribbon joint reaches the joint after it; the upload carries one
zeroed record past the stream for the last record to read, which nothing draws,
since every strip's last joint ends it. Its shaders and pipeline layout, the frame set and the bindless set at index 1, are a `ShaderPairPipeline`'s. `ImmediatePipeline` was not extended:
it has no descriptor sets, pushes only a view, and charges a fixed
scratch tag, so a bindless variant would have been a second pipeline shape
inside it.

Blending is premultiplied, `(ONE, ONE_MINUS_SRC_ALPHA)` for colour and alpha.
An emitter's `additive` weight scales its coverage alpha, so an additive
particle (weight 1) writes zero alpha and only adds light, and alpha and
additive particles share one pipeline and one ordered stream. Textures are
straight alpha and are premultiplied in the fragment shader. Depth is tested
against the scene and never written. The scene target is linear HDR, so
`emissive` above 1 reaches bloom.

### Light

A `lit` quad or ribbon takes, at each corner, the ambient hemisphere and every light and light image of the view
(`light_reach.glsli`, the same falloff the meshes take), and adds its colour times what its `emissive` is above 1,
as a mesh particle does. A corner's normal leans outward from the quad's middle, up and toward the eye, so one
quad is shaded round like a puff; a `flat` quad's is up. Light goes well round it, and a light behind it shines through.
It is per corner because a splash covers a pixel many times over and has few corners. Nothing is looked up for
an unlit particle.

### Soft edges

A `soft` quad fades out over the last `soft` metres in front of the opaque scene, by the scene's depth at its pixel.
Only a frame that keeps a soft record has that depth to read (`ParticleRenderFrame::SoftParticles`,
`IRenderFeature::ReadsOfScene`). A linked view has none, and a debug view writes depth, so in both edges are hard.
Blended surfaces write no depth, so a particle does not fade where it meets a fluid's surface.

## Budget and scratch

| Limit | Value | Past it |
|---|---|---|
| Drawn particles per frame (quads and ribbon joints, a ribbon's head counting as one), every view together | `render.particles.max_instances`, 65536 (2 MiB); the main view fills first, then each linked view takes what is left and counts what it left out in `particles_dropped_from_linked_views_count` | the farthest emitters' particles are left out first; a boundary emitter keeps its last records in storage order, or its nearest when it sorts; a boundary ribbon keeps its newest joints, head included, as one strip |
| Instance upload | `ScratchTag::ParticleInstances`, in the frame scratch's `Optional` pool (no floor), one record more than the stream | a partial grant: the instances that do not fit are dropped from the front of the stream, which is the farthest; a ribbon cut there starts at its first kept joint |
| View block | `ScratchTag::ParticleViewUniforms`, `Optional` pool, 8064 bytes for each view that draws a quad | none of the view's quads and ribbons draw |
| Drawn mesh particles per frame | `render.particles.max_mesh_instances`, 16384 (512 KiB) | the farthest mesh emitters' particles are left out first, a boundary emitter keeping its last; counted in `ParticleRenderFrame::MeshParticlesOverBudget` |
| Mesh instance upload | `ScratchTag::ParticleMeshInstances`, `Optional` pool | a partial grant drops from the front of the mesh stream, the farthest |
| A mesh not resident | — | its particles are not drawn and are counted in `MeshParticlesUnresolved` |

The default scratch slice is 3 MiB, so 100k particles (3.2 MiB) cannot all be
drawn in one frame at the defaults; the budget's default keeps the request
within the slice. Being in the `Optional` pool, particles take only what the
pools with floors leave: world instance data, UI and skinning keep their floors
and effects degrade first. The mesh budget is separate because a mesh instance
costs its mesh's vertices where a quad costs four: 16384 chunks of a 36-index
cube are 590k indexed vertices. Every particle left undrawn, by any limit (a mesh
particle whose mesh is not resident included), is added to
`RenderFrameHealth::ParticlesDropped`, which makes
`RenderFrameHealth::LostWork()` true, so a benchmark that dropped particles
fails. Scratch failures log through the scratch's own per-tag failure log.

## Ordering

Quads and ribbons draw after every mesh, blended ones included: blended mesh
surfaces are sorted privately inside `MeshForwardPass`, and the particle stream
is drawn after that pass. **A quad or ribbon behind a glass surface draws over
it.** This is a known v1 limitation, not a defect to be fixed by reaching into
the forward pass; merging the two blended streams is a forward-renderer change
(`docs/deferred.md`, "Particles behind blended meshes"). Mesh particles are
opaque and drawn before the meshes, so they do not share it. A ribbon is one
emitter's strip, drawn in spawn order: where it crosses itself, the later
segment blends over the earlier whatever is nearer.

## Instrumentation

| Counter / scope | Producer |
|---|---|
| `ParticlesVisible`, `ParticleEmittersCulled` | extraction: the particles after culling, and the emitters culled whole |
| `ParticlesDrawn`, `ParticleDrawCalls`, `ParticleUploadBytes` | `ParticleRenderFeature::OnDraw` |
| `ParticleMeshesVisible` | extraction: mesh particles after culling |
| `ParticleMeshesDrawn`, `ParticleMeshDrawCalls`, `ParticleMeshUploadBytes` | `ParticleMeshRenderFeature::OnDraw` |
| `CpuScope::ParticleExtract` | `DefaultRenderPipeline::ExtractParticles`, quads, ribbons and meshes together |
| `GpuScope::Particles`, `GpuScope::ParticleMeshes` | the two features' `OnDraw` |
| `scratch_particle_view_uniforms_*`, `scratch_particle_instances_*`, `scratch_particle_mesh_instances_*` capture columns | the scratch's per-tag counters |

## Coverage

`test/runtime/ParticleExtractionTests.cpp` covers empty populations, culling by
reach, emitter and particle order, the budget's degradation and the record's
packing. `test/runtime/ParticleFacingTests.cpp` covers each facing's record and
the quad the shader builds from it (through a CPU copy of the shader's corner
math), the stretch's clamp, the still particle, local space, every corner
within `MaxReach`, culling that never hides a quad in view, and the
demonstration effects `spark_shower` and `splash_ring`. The golden scene
`particle_facing` (`GoldenImage.ParticleFacingDrawsFlatUprightAndStillQuads`)
draws still flat, upright and velocity-facing (and so camera-facing) particles;
a stretched quad moves, so the golden host's wall-time clock would not
reproduce it, and extraction tests cover it instead. The golden scene `particles` (`GoldenImage.ParticlesDrawInTheScene`)
renders a still effect through `vfx.emit` from the render host
(`render_host.particles`): sorted alpha puffs from a flipbook, additive emissive
sparks and untextured half-additive squares. The golden scene
`particle_emitter` (`GoldenImage.APlacedParticleEmitterDrawsFromItsCookedLevel`)
draws a placed `ParticleEmitter` from a cooked level, in local space on an
entity turned a quarter about z. The golden scene `particle_lit`
(`GoldenImage.LitSoftParticlesTakeTheScenesLight`) draws still lit quads of three facings with soft edges where they
meet the floor and walls.

`test/runtime/ParticleRibbonTests.cpp` covers spawn order through expiry and
block reuse, the strip reaching its emitter, joints and segments through a CPU
copy of the shader's ribbon math, a teleport breaking the strip and the break
surviving the particle that carried it, culling counting the head, a lost
anchor, the budget's boundary ribbon, local space, the compiler's refusals and
the demonstration `ribbon_trail`. `test/runtime/ParticleMeshTests.cpp` covers a
mesh's scale against `MaxReach`, tumbling and velocity orientation through a CPU
copy of the shader's turn, runs and the mesh budget, an unresolved mesh and the
compiler; `ParticleCollision.ARestingParticleHoldsItsTurn` covers a settled quad
and mesh holding their turn, and `TheDemonstrationEffectsDoWhatTheyAreFor` the
mesh `settling_debris` settling. The golden scene `particle_ribbon_mesh`
(`GoldenImage.ParticleRibbonsAndMeshesDrawStill`) draws a ribbon through twenty
still particles and opaque cube chunks lit by the ambient hemisphere: the
ribbon's particles all spawn in its first twentieth of a second and nothing
moves or turns afterwards, so the wall-time clock does not change the picture
(four runs matched exactly before the reference was kept). A ribbon reaching a
moving emitter and a tumbling chunk move, so extraction tests cover them.

## Outstanding limitations

- Quads and ribbons always draw over blended meshes (above).
- A lit quad takes no shadow and no probe: one in a light's shadow is as bright as out of it
  (`docs/deferred.md`, "Particles lit by the scene's shadows and probes").
- Mesh particles are lit by the ambient hemisphere only: no point or spot
  lights, no shadows cast or received, no probes, no materials or normal maps
  (`docs/deferred.md`, "Mesh particles lit by the scene's lights").
- A ribbon has no bursts and not both a rate and a per-metre emission; it does
  not twist (it always faces the camera), its texture runs along life rather
  than distance, and it may fold where it turns sharply against the view.
- A velocity-oriented mesh particle that slows to a stop turns to its tumbling
  orientation.
- Mesh particles are drawn from their mesh's whole index range: section masks
  and per-section materials do not apply.
- An axial quad turns toward the camera's position, which under an
  orthographic camera is close to, not exactly, its view direction; an upright
  quad seen from straight above turns with the camera's up.
- A velocity-facing particle's stretch is its stored velocity: turbulence does
  not stretch it, and a local-space one stretches relative to its moving emitter.
- One draw for every particle: the order is per emitter and, opt-in, per
  particle, never across emitters that interpenetrate.
- Extraction derives every visible particle every frame; it spreads over the
  frame lane only past `kParallelRecords`, and a sorted emitter or a ribbon is
  one range however large, so one huge sorted emitter is written by one thread.
