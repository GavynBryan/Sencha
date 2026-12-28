# Features, Phases, and Passes

## `IRenderFeature`

The one runtime seam between render policy and the backend. Declared in
`engine/include/graphics/RenderFeature.h`, and backend-neutral: a feature is
declarable without a graphics API in scope.

```cpp
class IRenderFeature
{
public:
    virtual RenderPhase GetPhase() const = 0;
    virtual bool Setup(const RenderFeatureServices& services) = 0;
    virtual void OnDraw(const RenderFrame& frame) = 0;
    virtual void Teardown() {}
};
```

| Hook | When | Contract |
|---|---|---|
| `GetPhase` | any time | one feature, one phase, constant for its lifetime |
| `Setup` | at `AddFeature`, or at `CommitStagedFeatures` for a staged batch -- there in dependency order, so a feature's Setup can build what another's reads | cache what the feature needs, create up-front GPU resources. Returning `false` means the feature is unusable: it is torn down and not registered, and the rest of its batch is withdrawn with it |
| `OnDraw` | once per frame, in phase order, in resolved dependency order within a phase | record commands, through the passes the feature drives. For `MainColor` the command stream is already inside the swapchain rendering scope. Other phases open their own |
| `Teardown` | at `RemoveFeature`, or in `~Renderer` in reverse resolved order, after the device is idle | release everything the feature still holds, including state borrowed from the host -- a host removes the feature while that state is still alive |

Order between features is declared, not implied by the call order: a host stages
features with the ids they depend on and commits the batch, and the resolver
produces setup, recording, and teardown order from those edges. Ties break by
staging index. A batch commits whole or not at all. A graph fault -- unknown id,
duplicate, cycle -- registers nothing, and a Setup that returns `false` tears
down, in reverse, every member of the batch already set up. So a host reads one
bool: true and every pointer `StageFeature` returned is live, false and none is.
A host can therefore never hold a pointer to a feature the renderer has dropped,
nor lose track of one it still runs.

`AddFeature` is a batch of one, committed alone: anything another host has
staged and not yet committed stays staged, and neither succeeds nor fails with
it. A feature added with an id is checked like a staged one -- the id must be new
and every dependency already registered -- so another feature can order against
it, and `RemoveFeature` refuses to remove it while one does.

Degradation versus failure is a real distinction here. `ShadowRenderFeature::Setup`
returns `true` even when `LightBindings::Setup` fails, because the frame still
presents without lit shadows; that is deliberate policy, not a broken feature.
Returning `false` is for "this feature cannot record legal commands".

### Phases

```cpp
enum class RenderPhase : uint8_t
{
    Offscreen = 0, MainColor = 1, Mirrored = 2, Blended = 3, Post = 4, Output = 5,
    ApplicationUi = 6, Screen = 7, DevelopmentOverlay = 8, Count
};
```

| Phase | Rendering scope | Used by |
|---|---|---|
| `Offscreen` | none is opened. The feature owns its own passes, targets, and image barriers | `ShadowRenderFeature`, `SkinnedPoseRenderFeature`, `UiTextureRenderFeature`, `FluidRippleRenderFeature`, `LinkedViewRenderFeature`, `EditorRenderFeature` |
| `MainColor` | the scene target plus depth scope is already open | `SkyRenderFeature`, `ParticleMeshRenderFeature`, `MeshRenderFeature`, `LinkedViewCompositeFeature` |
| `Mirrored` | an image of its own is open, half as wide and high as the scene, clear and with no depth. Recorded only when a `Blended` feature's `ReadsOfScene` asks for it, with the scene's depth and copy to read | `MirroredMeshRenderFeature` |
| `Blended` | the scene target is open, over every opaque surface. The depth is tested and not written; when a feature here answers `ReadsOfScene`, the scope is one of its own, `FrameContext::SceneDepthBindless` names the depth and, if its colour was asked for, `SceneColorBindless` a copy of the opaque scene. `MirroredBindless` names what `Mirrored` drew | `PolishedMeshRenderFeature`, `BlendedMeshRenderFeature`, `ParticleRenderFeature` |
| `Post` | none is opened. The feature owns its own passes, reading the scene through `FrameContext` | `PostRenderFeature` |
| `Output` | the swapchain scope is already open, and this is its first draw | `OutputRenderFeature` |
| `ApplicationUi` | the same swapchain scope | `UiRenderFeature` |
| `DevelopmentOverlay` | the same swapchain scope | the ImGui debug overlay |

Adding a phase means adding an enum value before `Count` and a `RecordXPhase` in `Renderer`;
the feature interface does not change. The phase bucket array is sized by
`RenderPhase::Count`, and an empty bucket costs one branch.

### `RenderFeatureServices` and `RenderFrame`

`Setup` receives everything at once and features cache what they need. There
are no service lookups in the hot path.

| `RenderFeatureServices` field | Meaning |
|---|---|
| `Logging` | the logging provider |
| `Instrumentation` | the profiling bundle (see below) |
| `Buffers` / `Images` | create, upload, and destroy GPU resources by neutral description |
| `Scratch` | the per-frame bump allocator |
| `Backend` | the active backend's service bundle. Only a feature driving a recording pass touches it, and only to hand it through |

`RenderFrame` is the entire per-frame payload handed to `OnDraw`:

| Field | Meaning |
|---|---|
| `FrameInFlightIndex` | slot index, for anything the feature keeps per slot |
| `TargetExtent` | render-target dimensions |
| `Phase` | which bucket is being recorded |
| `Retirement` | fence-anchored frame clock, for releasing GPU resources safely |
| `Instrumentation` | the bundle again, so `BeginGpuScope` needs nothing else |
| `Backend` | the backend `FrameContext` -- the command stream, attachment formats, and depth view a recording pass needs |

The backend halves (`RendererServices`, `FrameContext`, declared in
`graphics/vulkan/Renderer.h`) are what the recording set consumes. A second
backend defines its own behind the same forward declarations.

`Instrumentation` is a stable pointer to a bundle whose **members flip** with
`render.profile.mode`. Cache the bundle, re-read its members per frame, never
cache the members.

## The built-in features

### `ShadowRenderFeature` (Offscreen)

Owns the lighting bindings' lifetime for the game renderer and records the
residency arbiter's scheduled views each frame through `ShadowDepthPass`.

```
Setup:  LightBindings::Setup  (layout, set, dummy images)
        LightBindings::CreateAtlas      -> warns and continues on failure
        LightBindings::CreateCubePool   -> warns and continues on failure
        ShadowDepthPass::Setup          (shaders, layout, prewarm pipelines)
OnDraw: ShadowDepthPass::Draw(frame, lights, scheduledViews, scheduledFaces,
                              casters, meshes, &residency)
        publish DrawStats into RenderStats
Teardown: pass, then bindings
```

### `SkyRenderFeature` (MainColor)

Drives `SkyGradientPass`, and is the only place that decides where the
background's colours come from — today `RenderLightSet::AmbientSky` and
`AmbientGround`, which is where `render.ambient.*` lands. `MeshRenderFeature` **declares a dependency on it**, because
the pass fills the view without a depth test and so must record first within
the phase.

`render.sky.enabled false` skips it, leaving the host's flat clear.

### `MeshRenderFeature` (MainColor)

A thin wrapper that holds the queue, caches, camera, and light set, and drives
`MeshForwardPass::DrawOpaqueThenDecals`: the opaque items, then the decals on them. The draw itself lives in the pass so the
editor can reuse it.

### `PolishedMeshRenderFeature` (Blended)

Draws the queue's smooth opaque items a second time, over themselves, by a stage that adds what they mirror on screen
(`MeshForwardPass::DrawPolished`; [reflections.md](reflections.md#polished-surfaces)). It asks for the scene's depth and
colour only while such an item is in view with a reflection volume, and draws before `BlendedMeshRenderFeature`, which
declares a dependency on it.

### `BlendedMeshRenderFeature` (Blended)

Draws the same queue's blended items through the mesh feature's pass
(`MeshForwardPass::DrawBlended`), farthest first. It reads of the opaque scene what the shaders of the
view's items are registered to (`SceneReads`)
([material-shaders.md](material-shaders.md)), and never in a debug view.

### `MirroredMeshRenderFeature` (Mirrored)

Draws those of the same items whose shader has a mirrored stage, by that stage, for their surfaces to read
(`MeshForwardPass::DrawMirrored`; [reflections.md](reflections.md#looking-in-the-frame-first)).

These features wrap their `OnDraw` body in a `CpuScopeTimer` and, when the mode
is Gpu or above, in a debug label plus a GPU timestamp scope.

### `FluidRippleRenderFeature` (Offscreen)

Moves the waves on fluids and draws the frame's `FluidRippleMap` of them, which `FluidRippleExtraction` lays out around
the main camera. Every view's meshes sample it, so the mesh and linked view features declare a dependency on it. With
still water, or none in view, nothing is drawn, and the map's `TextureIndex` says there is nothing to sample
([fluid-volumes.md](../physics/fluid-volumes.md#what-it-shows-of-what-moves-in-it)).

The waves' state outlives the frame in two `WithinFrame` images: a step draws every texel of one from the other, so
neither is ever loaded.

### `DebugLineRenderFeature` (MainColor)

Draws the frame's `DebugLineFrame`, which `DefaultRenderPipeline::ExtractRender`
fills from the World's `DebugLineChannels` (`debug/DebugLines.h`). It depends on
`runtime_mesh`, so depth-tested lines meet the scene's depth; on-top lines follow
with the depth test off. Neither writes depth. The pass, `DebugLinePass`, is a
LINE_LIST configuration of `ColoredVertexPipeline`
(`graphics/vulkan/ColoredVertexPipelines.h`): the same immediate-mode pipeline
and colored-vertex shaders the editor's overlays are built on.

A simulation system draws by owning a named channel. It replaces the channel's
lines when it has new state, and the channel keeps them until then, so a frame
that runs no fixed tick still shows the last tick and a catch-up burst shows its
final one. Nothing renders a channel's lines but extraction, so no simulation
code reaches the renderer. With every channel empty the cost is one loop over
the channel list and an early return in `OnDraw`. Perception's channel is the
first producer (`perception.debug.draw`, `docs/plans/perception.md`); the
golden `debug_lines` scene watches the path end to end.

### `ParticleRenderFeature` (Blended)

Draws the frame's `ParticleRenderFrame`, which `DefaultRenderPipeline::ExtractParticles`
fills from the World's `ParticleRuntime`, as one instanced stream through
`ParticlePass`: quads facing the camera, along an axis or across one as their
emitter's `facing` says, and ribbon segments, each from a joint to the record
after it. It depends on `runtime_blended_meshes`, so particles draw after every blended mesh. See [particles.md](particles.md).

### `ParticleMeshRenderFeature` (MainColor)

Draws the same frame's mesh particles through `ParticleMeshPass`: each run of
instances sharing a mesh is one indexed instanced draw through
`MeshDrawSubmitter`, opaque and depth-writing, lit by the frame's ambient
hemisphere (`RenderLightSet`). It is staged after `runtime_sky`, and
`runtime_mesh` depends on it; blended surfaces draw in the next phase, so they test
against mesh particles' depth. It holds its backend pass by value, licensed in
`cmake/CheckRenderIsolation.cmake`'s driver-backend pairs as the billboard
feature is; the recording set is unchanged. See [particles.md](particles.md),
"Mesh particles".

### `LinkedViewRenderFeature` (Offscreen) and `LinkedViewCompositeFeature` (MainColor)

The two halves of linked views, sharing one `LinkedViewFrame`
([linked-views.md](linked-views.md)). The Offscreen feature depends on
`runtime_shadow` and `runtime_mesh` and records each chosen view into its target
through `LinkedViewRecorder`, declared as views of a `FrameComposition`, under
one `LinkedViews` GPU scope. It draws nothing of its own: the sky, mesh
particle, surface, mesh and particle features implement `ISceneViewContent`
(`render/SceneViewContent.h`), record the main view through it, and record each
linked view's `RenderViewFrame` when the Offscreen feature calls them in their
resolved MainColor order. The
composite feature (`runtime_linked_view_surfaces`) depends on `runtime_sky` and
`runtime_particle_meshes`, and `runtime_mesh` depends on it, so it draws each
aperture's surface with depth after the background and before the meshes. With
no link in view neither records anything. Both hold their backend type by value,
licensed in `cmake/CheckRenderIsolation.cmake`; the Offscreen one is also a pass
driver for `MeshForwardPass`.

### `ReflectionCaptureFeature` (Offscreen)

Draws the faces extraction chose of one room's picture, after the shadows and the linked views, and in the frame after the
last of them blurs the picture into its slot ([reflections.md](reflections.md)). It draws the sky and then
`MeshRenderFeature`'s opaque and decal meshes, through `ISceneViewContent`. Kyusu runs one inside its own frame, through
`SceneReflections`.

## `RenderQueue`

`engine/include/render/RenderQueue.h`. Transient per-frame draw list. Reset at
the top of extraction, appended by `RenderExtractionSystem`, sorted once, then
consumed by the forward pass.

A `RenderQueueItem` is one section of one mesh instance:

| Field | Notes |
|---|---|
| `Mesh`, `Material`, `SectionIndex` | what to draw |
| `WorldMatrix` | row-major CPU side, transposed on upload |
| `WorldBounds` | world AABB, used by the frustum test during extraction |
| `CameraDepth` | view-space depth of the bounds center, positive forward |
| `Pass` | `ShaderPassId`, which of the queue's three lists `RenderQueue::Add` puts the item in |
| `DecalOrder` | which of two decals that overlap lies on top; read of decals only |
| `Mark` | set for a piece of a mark: the slot it draws from, its age and its opacity. It lies on `Mesh` and `SectionIndex` and draws neither. Marks lie over all other decals, and none shares a draw ([decals.md](decals.md#marks)) |
| `Pipeline` | `OpaquePipelineId`, derived from the material by `SelectOpaquePipeline` |
| `LightmapTextureIndex`, `AoTextureIndex` | bindless slots of the owning zone's baked planes, or `UINT32_MAX` |
| `LightmapScaleBias` | per-instance remap of lightmap UVs into the atlas rect |
| `SortKey` | computed on insert |

### Sort key layout

```
bits: [63:56 pass][55:54 pipeline][53:40 material][39:20 mesh][19:16 section][15:0 depth]
```

Depth contributes the top 16 bits of the float's bit pattern, so ascending key
order is front to back for positive depths. Material and mesh contribute
truncated slot indices, which is why run merging never trusts the key.

### Runs

`Sort` produces an order and runs for the opaque items and for the decals. For the opaque
ones that is `SortedOpaque()`: its `Order`, the item indices in draw order, and its `Runs`, maximal spans of consecutive order entries that share
**all** of pipeline, mesh, mesh section, material, pass, lightmap index, and AO
index. Each run becomes one `vkCmdDrawIndexed` with `instanceCount = run.Count`
and `firstInstance = run.First`.

Run identity is tested against the actual item fields, not the sort key, so the
truncated key bits cannot merge two draws that differ. The lightmap and AO
indices are part of the identity because they are uniform-per-draw push
constants: the same mesh resident in two zones must not share a run. The
lightmap scale/bias is per-instance vertex data and varies freely inside a run.

The sort scratch (`vector<pair<uint64_t,uint32_t>>`) is kept across frames so
the per-frame sort does not reallocate.

`SortedDecals()` orders by `DecalOrder`, then mesh and section, then the order the items came in, and never
by material or distance: which of two overlapping decals lies on top must not change with the
camera or with a material's slot. At one `DecalOrder` which lies on top is arbitrary and can change between
loads, so give the two different orders where it matters. Its `Runs` merge neighbours by the same identity as the
opaque runs. Decals of different orders may share a run, because the instances of one draw are
blended in the order they are given.

## `MeshForwardPass`

`engine/src/render/pass/MeshForwardPass.cpp`. Draws a view's queues, a layer at a time (`MeshLayer`).

| Call | Draws |
|---|---|
| `DrawOpaqueThenDecals(frame, queues)` | every queue's opaque items, then the decals of all of them by `DecalOrder` |
| `DrawBlended(frame, queue)` | one queue's blended items, farthest first |
| `Draw(frame, queues)` | both, for a view with nothing between them |

`DrawOpaqueThenDecals` takes all the queues of a view because a decal drawn with its own queue would be painted
over by the next one's surfaces: Kyusu draws a viewport and a level's thumbnail from several. `OrderDecalsOfQueues`
puts the decals of all of them in one order by `DecalOrder`, so a decal means the same whichever queue its surface is in; at one
`DecalOrder` a later queue's lies over an earlier one's. The pass draws each stretch of neighbours from one queue with an
instance upload of its own, so a view of one queue, as the game's is, draws all its decals in one. When frame scratch runs short, the
highest orders of all the queues go first. A queue's opaque items and its decals share one upload of the view's constants. It gives the decals only the frame
scratch that the queues' blended items, which ask for theirs later, do not need.

### Pipeline variants

Eight opaque pipelines, indexed by `OpaquePipelineId`. The index is three
independent bits rather than a list: bit 0 double-sided, bit 1 unlit, bit 2
alpha-masked. `SelectOpaquePipeline` sets them from the material, and the pass
reads them back the same way.

| Index | Name | `constant_id 0` (`MATERIAL_UNLIT`) | `constant_id 1` (`MATERIAL_ALPHA_MASK`) | Cull |
|---|---|---|---|---|
| 0 | `Forward/StandardLitBack` | 0 | 0 | back |
| 1 | `Forward/StandardLitDoubleSided` | 0 | 0 | none |
| 2 | `Forward/UnlitBack` | 1 | 0 | back |
| 3 | `Forward/UnlitDoubleSided` | 1 | 0 | none |
| 4 | `Forward/StandardLitBackMasked` | 0 | 1 | back |
| 5 | `Forward/StandardLitDoubleSidedMasked` | 0 | 1 | none |
| 6 | `Forward/UnlitBackMasked` | 1 | 1 | back |
| 7 | `Forward/UnlitDoubleSidedMasked` | 1 | 1 | none |

All eight share one vertex and one fragment module. Unlit and alpha masking are
specialization constants, not branches and not second shaders. Masking is a
variant rather than a branch for a reason worth keeping: a fragment shader that
can `discard` gives up early depth testing, and an opaque scene should not pay
that to serve the masked materials in it. Common state: front face
counter-clockwise, depth test and write on, `kNearestWins`, no blend, one color
attachment in the swapchain format, depth in the depth target's format.

The masked variants discard when the sampled base-colour alpha falls below
`MeshPushConstants::AlphaCutoff`. Shadow casters do not: `ShadowCasterItem`
carries no material and the shadow vertex layout no UVs, so a masked surface
still casts its whole silhouette.

Decals have their own family of the four unmasked variants, `Forward/Decal*`: the shader is compiled with
`MATERIAL_COMPOSITE` set to decal, which blends as glass does and scales the glow by alpha too, so that a clear part of a
decal does not glow; depth is
tested and not written, and the rasterizer pulls them toward the eye by `OverlayDepthBias` so that they show over the
surface they lie on ([depth.md](depth.md#winning-a-tie)). They are built at start beside the opaque ones.

Under `SENCHA_ENABLE_RENDER_PROFILING` there are two more families of four built
from `mesh_debug_view.frag.glsl`: `Forward/Debug{Back,DoubleSided}{,Masked}` and
`Forward/Overdraw{Back,DoubleSided}{,Masked}`. The overdraw family disables depth
test and write and uses additive blending; the pass clears the color attachment
before drawing with it. Those families carry the cull and mask axes but not
lit/unlit -- the channel is a view-uniform value, not a variant -- so
`DebugPipelineIndex` folds a queue item's id onto them. Masking survives the
fold deliberately: a debug view that kept the fragments the lit pass discards
would describe geometry that is not on screen. Decals are left out of every debug view but
overdraw, which counts them; overdraw clears once, before the first opaque item of a `DrawOpaqueThenDecals`.

The opaque, decal, transparent and debug families also come in a light image variant,
built from the same sources under `MESH_LIGHT_IMAGES`, which adds the loop over
the view's light images ([linked-lights.md](linked-lights.md#cost)). A view whose
light set has no images draws with the families above, whose fragment code is
what it was before light images existed; a view with images draws every item with
the variant. The variant is built on the first view that has images, not at
prewarm, and a build that fails is final: the views draw without images and the
pass logs once. Overdraw and the outline mask shade no light and have no variant.

Pipelines are built at the end of `Setup` (prewarm) rather than on the first
draw. Both formats are already known there, and driver compilation of the
variants costs tens of milliseconds: paid at load it is invisible, paid on the
first visible frame it is a hitch. `EnsurePipelines` still rebuilds if a format
changes later.

### Vertex input

Two bindings. Binding 0 is the mesh's `StaticMeshVertex` stream at vertex rate;
binding 1 is the per-instance stream written into frame scratch.

| Location | Binding | Format | Source |
|---|---|---|---|
| 0 | 0 | `R32G32B32_SFLOAT` | `StaticMeshVertex::Position` |
| 1 | 0 | `R32G32B32_SFLOAT` | `StaticMeshVertex::Normal` |
| 2 | 0 | `R32G32_SFLOAT` | `StaticMeshVertex::Uv0` |
| 3..6 | 1 | `R32G32B32A32_SFLOAT` | `MeshInstanceData::World` rows |
| 7 | 0 | `R32G32B32A32_SFLOAT` | `StaticMeshVertex::Tangent` (xyz tangent, w handedness) |
| 8 | 0 | `R16G16_UNORM` | `StaticMeshVertex::LightmapU/V` |
| 9 | 1 | `R32G32B32A32_SFLOAT` | `MeshInstanceData::LightmapScaleBias` |

`MeshInstanceData` is 80 bytes: a `Mat4` world matrix plus the lightmap
scale/bias. The world matrix is affine, so its bottom row is free: an ordinary
draw writes `(0, 0, 0, 1)` there and half of a straddling mesh writes its clip
plane (`InstanceWorldWithClipPlane`, [straddling-meshes.md](straddling-meshes.md#clip-plane)).

### Draw sequence

```
DrawOpaqueThenDecals(frame, queues)
  for each queue: its opaque layer                    (uploads and keeps the queue's view uniforms)
  for each stretch of OrderDecalsOfQueues:            (binds the uniforms its queue's opaque layer kept)
      that part of its queue's decal layer

one layer of one queue
  bail if the pipeline layout is null or the depth format is undefined
  bail if the layer is empty                          (not a skip: there is no work)
  EnsureShadedPipelines / EnsureDebugPipelines        (failure => Skipped)
  UploadViewUniforms   -> scratch AllocateUniform    (failure => Skipped)
  BindInstanceStream    -> scratch AllocateVertexElements, partial allowed
                           writes transposed world matrices + scale/bias
                           binds binding 1            (zero grant => Skipped)
  InstancesDropped = QueueItems - streamed
  BindFrameState: viewport, scissor, sets 0 (dynamic offset), 1, 2
  DrawRuns: for each run whose First < streamed
      clamp the instance count to the streamed prefix
      bind pipeline / vertex buffer / index buffer only when they change
      push constants (always, one per run)
      vkCmdDrawIndexed(section.IndexCount, drawCount, section.IndexOffset, 0, run.First)
```

Every early return after the "there is work" point sets `Skipped` and counts the
whole queue as dropped, so a frame that failed to render its scene cannot read
as a cheap frame.

The short-grant rule: a partial instance grant is treated as a **prefix** of the
draw order, not a gap in it. Draws index instances by queue position, and every
run left over would need slice space that the short grant just proved is gone.

Decals left undrawn set neither: they are counted apart, in `DrawStats::DecalsDropped` and
`RenderFrameHealth::DecalsDropped`, whether the frame scratch or a missing pipeline left them out, and cost no mesh
its place ([constraints.md](constraints.md#decals)).

### Push constants

`MeshPushConstants`, 124 bytes, visible to both stages. One
`vkCmdPushConstants` per run. `MaterialSwitches` counts these; it equals
`DrawCalls` until the pass starts skipping redundant material state, and the
counter exists to show exactly that.

| Offset | Field |
|---|---|
| 0 | `BaseColor` (material base color times the pass tint) |
| 16 | `EmissiveFactor` (rgb factor, w strength) |
| 32 | `NormalScale` |
| 36 | `RoughnessFactor` |
| 40 | `MetallicFactor` |
| 44 | `SpecularIntensity` |
| 48 | `BaseColorTextureIndex` |
| 52 | `NormalTextureIndex` |
| 56 | `OrmTextureIndex` |
| 60 | `EmissiveTextureIndex` |
| 64 | `ReceiveShadows` |
| 68 | `LightmapTextureIndex` |
| 72 | `AoTextureIndex` |
| 76 | `AlphaCutoff` |
| 80 | `Params` (`kMaterialShaderParamCount` vec4s, read by material shaders) |

The `tint` parameter of `Draw` multiplies base color at the draw level. The game
passes white; the editor uses it to dim context zones.

### Frame uniform block

`MeshViewUniforms` (`render/MeshViewUniforms.h`), 8064 bytes, uploaded once per **view** into scratch and
addressed through set 0's dynamic offset. Once per view, not once per frame:
`DrawOpaqueThenDecals` uploads one for each queue and `DrawBlended` another, and the editor issues several
queues per frame -- one per viewport, plus one per context zone. A four-viewport
editor frame spends around 80 KiB of its slice here. `ParticlePass` uploads its own, for the camera, the lights and the
scene's depth. Layout is asserted field by field in `MeshViewUpload.cpp` and mirrored in `engine/shaders/mesh_view.glsli`.

| Offset | Field | Notes |
|---|---|---|
| 0 | `EyeRelativeViewProjection` | `MakeEyeRelativeViewProjection(camera).Matrix`, already transposed; takes a world position less the camera position ([shaders.md](shaders.md#projecting-from-the-eye)) |
| 64 | `ViewPositionTime` | xyz camera position, w `CameraRenderData::TimeSeconds` |
| 80 | `AmbientSky` |  |
| 96 | `AmbientGround` |  |
| 112 | `DiffuseWrap` |  |
| 116 | `MinAmbient` |  |
| 120 | `ShadowDarkness` |  |
| 124 | `BakedDirectEnabled` |  |
| 128 | `LightCount` |  |
| 132 | `LightImageCount` | and two pads |
| 144 | `Lights[64]` | `GpuLight`, 64 bytes each |
| 4240 | `SpotShadowCount` |  |
| 4244 | `BakedAoEnabled` |  |
| 4256 | `SpotShadows[8]` | `GpuSpotShadow`, 96 bytes each |
| 5024 | `PointShadowCount` |  |
| 5040 | `PointShadows[4]` | `GpuPointShadow`, 32 bytes each |
| 5168 | `ProbeVolumeCount` |  |
| 5172 | `ReflectionVolumeCount` |  |
| 5184 | `ProbeVolumes[8]` | `GpuProbeVolume`, 64 bytes each |
| 5696 | `DebugView` | always present in the struct, written only in profiling builds |
| 5712 | `ReflectionVolumes[8]` | `GpuReflectionVolume`, 48 bytes each ([reflections.md](reflections.md)) |
| 6096 | `LightImages[8]` | `GpuLightImage`, 112 bytes each; last, and only the view's own are uploaded ([linked-lights.md](linked-lights.md)) |

### The lighting set

Set 2, owned by `LightBindings`. Every forward pipeline binds it.

| Binding | Holds | Until then |
|---|---|---|
| 0 | the spot shadow atlas, compared | lit everywhere |
| 1 | the point shadow cubes, compared | lit everywhere |
| 2 | the probe volumes, three textures each | no light |
| 3 | the reflection cubes, eight of 128 x 128 with seven levels by roughness | black |
| 4, 5 | the atlas and the cubes again, not compared, for the debug views of profiling builds | as 0 and 1 |

No binding is partially bound, so each names an image at all times: a single cleared texel until its own is
made, and then its own, which is cleared too before anything is drawn into it (`CreateCleared`). Nothing samples undefined memory. The
atlas and the point cubes are made by `ShadowRenderFeature::Setup`. The reflection cubes are made by the first
frame that draws a picture, so a game without reflection volumes holds none. Bindings 2 and 3 are written while
frames that hold the set are in flight, and are update-after-bind for it.

## `ShadowDepthPass`

`engine/src/render/pass/ShadowDepthPass.cpp`. Records the arbiter's scheduled views:
spot tiles into the atlas, point faces into the cube pool, one depth-only
dynamic-rendering scope per view.

### Pipelines

Three, all from `shadow_depth.vert/frag` with depth bias enabled and depth
format `D16_UNORM`:

| Variant | Front face | Cull | Used for |
|---|---|---|---|
| `ShadowPipelineId::Back` | counter-clockwise | back | spot views, single-sided casters |
| `ShadowPipelineId::FlippedBack` | clockwise | back | point faces, single-sided casters |
| `ShadowPipelineId::DoubleSided` | counter-clockwise | none | double-sided casters in either kind of view |

They live in a `PipelineVariantSet` keyed on `ShadowDepthBias`, so retuning
`render.shadow.bias_const` or `bias_slope` rebuilds the family once;
`SelectShadowPipeline` picks the variant.

The flipped variant exists because the unflipped cube-face projection mirrors
winding.

Bias values come from `render.shadow.bias_const` and `render.shadow.bias_slope`,
so they are baked into the pipeline. `EnsurePipelines` caches the last pair and
rebuilds all three when either changes. `Setup` prewarms the defaults.

Vertex input is deliberately narrow: binding 0 supplies only `Position` at
location 0, binding 1 supplies a bare `Mat4` per instance at locations 3 to 6.
The location numbers match the forward layout so both shaders can share the
same instance-matrix convention.

### Per-view sequence

```
Draw(frame, lights, views, pointFaces, casters, meshes, residency)
  bail unless (atlas exists and views nonempty) or (cube pool exists and faces nonempty)
  EnsurePipelines: on failure, mark every scheduled view failed, revoke every
                   grant, set Skipped, and return without touching a target

  spot:  TransitionAtlasForWrite
         for each view: RecordView into the tile
         TransitionAtlasForRead

  point: TransitionCubePoolForWrite
         for each face: RecordView into that cube layer
         TransitionCubePoolForRead
```

`RecordView`:

1. `GatherVisibleCasters`: for every caster, optionally reject with one
   light-sphere test (point faces only: a light cannot cast past its range, so
   one test rejects a caster for all six faces), then a frustum test against the
   view's own view-projection, then resolve the mesh and section. Survivors are
   sorted into draw-run order by (double-sided, mesh, section).
2. Upload the view-projection into scratch, then allocate the instance transform
   stream. **Either allocation failing returns false before the target is
   touched**, so cached content stays valid.
3. Open the depth scope with `LOAD_OP_CLEAR` and `STORE_OP_STORE`. A view that
   nothing casts into still renders: a cleared target is the correct depth for
   "nothing occludes".
4. Walk the sorted survivors, collapsing equal draws into one instanced call.

The view of a light carried through a link (`SpotShadowViewJob::CarriedThrough`) draws its own
casters, `CastersOf`: those of its two rooms as they stand in the lit one, some of them cut
([linked-lights.md](linked-lights.md#what-blocks-an-image)). Without the clipped pipelines it fails
like a view that could not allocate.

Spot tile viewports are inset by `kSpotShadowGuardTexels` on every side, while
the scissor covers the whole tile. The clear therefore covers the guard band and
the geometry cannot write into it.

### Failure and revocation

A view whose recording could not proceed is reported twice:

- `ShadowResidency::MarkViewFailed` / `MarkPointFaceFailed`, so the slot
  re-queues and its cached content is not treated as fresh.
- `RevokeGrant`, which clears `ShadowIndex` on every packed light pointing at
  that slot, so the forward pass this frame does not sample content against a
  record it was not rendered with.

## `SkinnedPosePass` and `SkinnedPoseRenderFeature`

`engine/src/graphics/vulkan/SkinnedPosePass.cpp` plus its Offscreen feature
in `engine/src/render/feature/SkinnedPoseRenderFeature.cpp`. The pre-skin dispatch
(pipeline Decision N, resolved to compute pre-skin): one compute invocation
per vertex blends the joint palette into the rest geometry and writes a
posed vertex buffer, which every geometry pass then draws exactly as static
geometry -- `MeshForwardPass` swaps which buffer it binds and nothing else
changes.

The split follows `SkyGradientPass`: the pass takes plain data (buffer
handles, counts, byte offsets) and owns the GPU resources -- the compute
pipeline, its descriptor pools, the posed buffers, and the one barrier
making the dispatch's storage writes visible to vertex fetches. The feature
owns the policy: which instances pose, where their palettes come from, and
the per-frame-in-flight buffer lifecycle (a frame still reading slot N's
buffer must not race the next frame's dispatch into it).

`SkinnedPoseFrameData` is the channel. Extraction fills one entry per
visible skinned entity, with its palette, and stamps the matching
`RenderQueueItem::PoseSlot`; the feature dispatches and fills in the posed
buffers; the forward pass reads them. A slot with no posed buffer -- the
pass hit its per-frame dispatch budget, or scratch had no room for the
palettes -- falls back to rest geometry, which is a visible degradation
rather than a dropped draw. `PoseSlot` joins the run-merge identity: two
entities sharing one skinned mesh pose independently and must not collapse
into one instanced draw.

An instance with no pose source poses at the bind identity, so the dispatch
reproduces its rest vertices bit-for-bit -- which is why `skinned_rest`
stays byte-identical through the compute path and is the gate for it.

A rigged entity's pose comes from the animation runtime's pose pass
(`anim/AnimPoseSystem.h`), which runs once per fixed tick after movement and
keeps the composed local pose of that tick and the one before in the World's
`AnimPosePool`. Extraction evaluates no animation for it: it interpolates the
two poses by the same share the entity's transform is drawn at (the latest
pose for an entity without transform history), composes model-space
transforms and builds the palette through `BuildSkinningPalette`. A slot is
used only when it was posed for the skeleton the mesh skins, and it is the
only pose source: a scene that plays one clip gives the entity a one-layer rig
whose behavior sets the clip's speed, start and loop. The `skinned_pose`
reference is the gate for this path: a rig holding a bend at 0.5s must draw the
pixels the clip player it replaced drew.

### Posed bounds

A skinned mesh is culled, outlined, cut at openings, tested for straddling and kept clear of marks by one
bound: `SkinnedMeshLocalBounds` (`render/extract/SkinnedMeshPose.h`). As a mesh loads,
`BuildSkinnedJointBoxes` finds the box, in each joint's own space, of the vertices that
joint moves. The bound is the union of those boxes under the posed joints. Skinning blends
a vertex between where its joints would each put it, so the union holds every vertex in any
pose. The boxes are derived, never cooked. A mesh nothing poses takes its rest bounds.

The union needs the pose blended to this frame and composed to model space, work a character
out of view would not otherwise be given. So extraction first tests a sphere about the
entity's origin, `PosedMeshReach`: how far the chain of joints could put a vertex anywhere
between the last two ticks. Only a character whose sphere meets the view is posed for its
exact bound, and what is drawn from that pose is not built again.

Extracting 256 characters of 62 joints costs the owner thread 0.07 ms with none in view,
0.18 ms with 32 and 0.98 ms with all of them; bounding every one exactly would cost 0.77 ms
with none in view. Finding the boxes of a 20,000-vertex mesh takes 0.27 ms, once, as it loads.
Measured 2026-12-24 by `SkinnedExtractionBench` under the profile preset, on the performance
cores of an i7-13620H.

The mesh drawn can briefly differ from its pose: one waiting for its first dispatch draws at
rest, and one past the dispatch budget holds the last pose it was given. Its bounds are the
current pose's either way. Skinned meshes cast no dynamic shadow, so nothing culls them there,
and a linked view culls with this bound under its own camera.

## `ShaderPairPipeline`

`engine/src/graphics/vulkan/ShaderPairPipeline.cpp`. What a pass that draws through one
vertex and fragment shader shares: the two shader modules, the pipeline layout over its one
push constant block, and building a pipeline from the pass's state for the attachment
formats it records into. The layout is `VulkanDescriptorCache`'s, so it has the frame set at
0 and the bindless set at 1 whether or not the shaders read them. A pass describes itself as
data: a `ShaderPairPipelineConfig` (shaders, push size and stages, name) and a
`GraphicsPipelineDesc` holding only its state: vertex input, topology, cull and front face,
depth, blend, stencil. `Build` fills in the shaders, the layout and the formats, and names the
pipeline. The pass keeps the pipelines it builds, in a `PipelineVariantSet` keyed by
`AttachmentFormatKey`, since it alone knows how many variants it has and when each is built.
`EnsureVariants` is the guarded fill of one such set. `Teardown` destroys the two modules; the
layout belongs to the descriptor cache and is never destroyed by a pass.

`BufferlessPass`, `ParticlePass`, `ParticleMeshPass`, `LinkedViewSurfacePass`, `UiDrawPass`
and `ImmediateBytePipeline` are built on it. `FullscreenPass` is not: it shares one vertex
shader among many fragment shaders and puts the bindless set at 0. `MeshForwardPass` and
`ShadowDepthPass` build families of shaders and layouts of their own.

`Setup` refuses a push block over `kGuaranteedPushConstantBytes` (128, the most Vulkan promises
on every device), or an empty one. On any failure it logs one error, naming the pass and the
cause (a missing service, the push block, a shader module, the layout), to the logger its pass
hands it, and destroys whatever it had made: the pair holds nothing and `Build` returns no
pipeline. Setting up a pair again tears it down first. `Push` refuses a block of another size
than the one declared, logging the first.
`FullscreenPass::Setup` refuses a large block the same way.

## `BufferlessPass`

`engine/src/graphics/vulkan/BufferlessPass.cpp`. Draws a fixed number of vertices that a
shader makes from `gl_VertexIndex`, with one push constant block as the whole input: no
buffers, no descriptor sets. The sky, the editor's grid and both editor backdrops are
each a `BufferlessPassConfig` and a push block over it. With no vertex shader of its own
a pass gets the shared triangle that covers its viewport.

It is a `ShaderPairPipeline` with no vertex input and no culling, depth tested or not and
never written, and its one pipeline per attachment formats. Given a region of the target, it
sets the viewport and the scissor. A pass that samples a bindless image is a `FullscreenPass`
instead.

## `SkyGradientPass`

`engine/src/graphics/vulkan/SkyGradientPass.cpp`. Fills the view with a vertical
gradient before anything else draws into it.

It lives in the backend rather than in `render/` because it takes a matrix and
two colours and names no render-domain type — no camera, no light set, no queue,
no cache. `SkyRenderFeature` and `EditorRenderFeature` each decide where those
values come from; the pass cannot know.

The gradient is not a decorative ramp. `mesh_forward.frag.glsl` lights every
surface with `mix(AmbientGround, AmbientSky, 0.5 + 0.5 * n.y)`, and this shades
the background with the same expression for the direction the eye is looking. So
the background *is* what the ambient term already claims the surroundings are,
and the two cannot drift apart.

### Why it draws first, without a depth test

Drawing it last at the far plane against cleared depth would skip the pixels
geometry already covers. It would also make correctness depend on each host's
draw order, and the editor viewport interleaves a backdrop, a grid, bodies, and
overlays whose depth behaviour differs. The game and the editor agreeing is the
requirement; one full-screen fill of a ten-instruction shader is the price.

A consequence worth keeping: with no depth state, the pass needs no depth
attachment and no second pipeline variant for hosts that lack one.

### Inputs

| Input | Source |
|---|---|
| inverse view-projection | `MakeInverseSkyViewProjection` in `render/CameraProjection.h`, which strips the view translation so the result is a direction and the gradient does not slide with the camera |
| `SkyGradientParams` colours | two linear-RGB values. The seam a future authored environment record fills instead of the cvars |

Everything fits in a 96-byte push block, so the pass binds no descriptor sets
and depends on neither the frame uniform nor the lighting bindings.

### Hosts

| Host | Where |
|---|---|
| `SkyRenderFeature` | game, `MainColor`, registered before `MeshRenderFeature` |
| `EditorRenderFeature` | inside the per-viewport `RenderScope`, **perspective viewports only** — ortho views keep `ViewportBackdropRenderer`, since a sky in a 2D working view describes nothing |
