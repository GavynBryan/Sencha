# Shadows

Two pools, one arbiter, one depth pass. Everything CPU-side is deterministic:
identical request and event sequences produce identical slot assignment, atlas
placement, and view schedules.

## Projected object shadows: removed

The Source-1-style grounding silhouettes (silhouette atlas, per-caster derived
direction, receiver re-draw with a screen-space union mask) shipped and were
then removed by owner ruling (2026-08-23): the target games do not want the
look, and the technique's post-multiply application can never agree with real
shadow maps where they overlap -- a projected shadow inside a shadow-mapped
region reads as cut off, which is inherent to multiplying final colour rather
than participating in the light term. Skinned meshes therefore cast no
shadows at all right now: a recorded stylistic ruling, not a gap.

The reusable arithmetic survives as `render/TextureProjectionPolicy` (ortho
fit, swept bounds, receiver gather, screen rects, atlas tiling), and
`docs/renderer/texture-projection.md` records how to rebuild the illusion --
or a decal system -- from it. Commit `e18ebe9a` holds the last complete
implementation.

## Storage

| | Spot | Point |
|---|---|---|
| Image | one 2048x2048 `D16_UNORM` 2D | one `D16_UNORM` cube array, 4 cubes = 24 layers |
| Per view | a quadtree tile, 256 / 512 / 1024 | one 512x512 face |
| Slots | 8 (`kMaxSpotShadows`) | 4 (`kMaxPointShadows`) |
| Views per slot | 1 | 6 |
| Fixed memory | 8 MiB | 12 MiB |
| Sampler | comparison, linear, clamp to **border**, opaque black | comparison, linear, clamp to **edge** |
| Descriptor | set 2 binding 0, `sampler2DShadow` | set 2 binding 1, `samplerCubeArrayShadow` |

Both images are owned by `LightBindings` and created in
`ShadowRenderFeature::Setup`. Creation failure is survivable: the tiny dummy
depth images stay bound and every comparison sample reads fully lit.

Border clamp with opaque black on the atlas is what makes a spot's out-of-tile
sample read lit. The cube pool uses edge clamp because a cube face has no
meaningful border.

### Guard bands

`kSpotShadowTileExtent = 512`, `kSpotShadowGuardTexels = 8`, so the logical
interior of a 512 tile is 496 texels. The depth pass sets the viewport to the
inset rect and the scissor to the whole tile, so the clear covers the guard band
and geometry cannot write into it. `kSpotShadowFilterReachTexels = 7` is
`static_assert`ed to be less than the guard, which is what proves the 3x3 tent
filter at maximum softness cannot reach a neighbouring tile.

`ShadowAtlasAllocator::InsetScaleBias` produces the `AtlasScaleBias` the shader
uses: it maps light-space UV `[0,1]` onto the inset interior, not the physical
rect.

## Atlas allocation

`ShadowAtlasAllocator` is a quadtree over the fixed atlas. Levels run from the
whole atlas down to `kSpotShadowMinTileExtent = 256`; each node is `Empty`,
`Split` (something is allocated below it), or `Allocated`.

Allocation scans the target level in **Morton order**, taking the first `Empty`
node whose ancestors are all non-`Allocated`, then marks the ancestor chain
`Split`. Morton order fills an already-split parent's remaining children before
opening a fresh parent, so small tiles pack together instead of fragmenting
every large-tier node. Freeing clears the node and collapses `Split` ancestors
whose subtrees emptied.

The allocator only satisfies or rejects an exact power-of-two size. Tier
downgrade policy lives one level up, in the arbiter:
`ShadowResidency::AllocateWithDowngrade` tries the requested size, then halves
until `kSpotShadowMinTileExtent`, and returns the null allocation if nothing
fits.

## The residency arbiter

`ShadowResidency` (`engine/src/render/ShadowResidency.cpp`) decides which light
holds which slot, when cached content re-renders, and which views run this
frame. It is CPU only and holds no Vulkan objects.

`Update()` runs this fixed sequence:

```
++FrameNumber
IntakeEvents          caster-diff events invalidate intersecting OnChange slots
MatchRequests         bind each request to the slot its RenderEntityKey owns
MatchPointRequests
EnforceSlotBudget     release lowest-scored live slots down to the budget
EnforcePointSlotBudget
GrantFreeSlots        give free slots to ungranted requests, strongest first
GrantFreePointSlots
ApplyHysteresisAndSteals
ApplyPointHysteresisAndSteals
ScheduleViews         pick this frame's views under the shared budget
BuildGrants           publish (light index -> slot) for slots with usable content
UpdateLightImages     serve lights carried through links out of what is left
```

Then `ApplyGrants(lights)` writes `ShadowIndex` onto the granted lights and
copies each live slot's **last rendered** record into `RenderLightSet`.

### Slot records are what was rendered, not what was requested

A slot's `Rendered` field is written only when a view is actually scheduled. The
forward pass therefore always samples cached content against the state it was
drawn with. A light that moved this frame but whose slot did not re-render
samples last frame's matrix, which is correct for the pixels in that tile, and
the slot is already marked invalid so it re-renders as budget allows.

### Ownership, scoring, hysteresis

- A slot's effective score is its request's score times
  `kHolderScoreMultiplier = 1.25`.
- Contenders (ungranted requests, already score-descending) pair with holders
  (live slots, weakest first). A holder's `OutscoredFrames` counter grows only
  while its paired contender strictly beats it and resets otherwise.
- A steal happens only after `kStealOutscoredFrames = 30` consecutive
  outscored frames.

Together these stop equal-importance lights from trading a slot back and forth
every frame.

A tier change on an existing slot (the request now asks for a different tile
size) frees the old allocation and re-acquires through the downgrade chain, then
marks the slot never-rendered: the old tile's contents are meaningless in a
differently placed rect. Freeing first is what guarantees the downgrade chain
terminates in a fit.

### Lights carried through links

The image of a shadowed light carried through a link ([linked-lights.md](linked-lights.md#shadows))
is drawn as one view into one tile of the spot atlas, whatever the type of its light. It
uses the spot pool's slot records, atlas, view budget, failure path and scheduling, but
every ordinary light comes first: what the two pools do in a frame is what they would have
done had no image asked.

`Update` keeps to that by working in order. It frees the images' tiles, runs the sequence above for
the two pools as if there were no images, and then, for the images' requests, strongest first:

1. takes back each image's own tile where it was, if no ordinary light took its record or
   its place in the atlas (`ShadowAtlasAllocator::Reallocate`), so its map need not be drawn again;
2. marks stale the maps whose placing or casters changed;
3. gives the rest the records and tiles still free, with the usual tier downgrade, within
   `MaxSlots` for both kinds together;
4. schedules their views with what the pools left of `MaxViewsPerFrame`.

An image whose map has not been drawn, or that got no tile, is drawn unshadowed and counted in the frame's
report (`LightImageShadowReport::Unshadowed`, the counter `light_image_shadows_denied_count`).
`ShadowFrameStats::LightImages` counts as the pools' do: an image holding a tile not yet drawn is held, and only
one with none is denied. A grant's `LightIndex` is the request's own, as the pools' are.

A tile granted smaller than asked for, for want of room, is asked for at its full size again every frame, as an
ordinary light's is, and is drawn again only if it lands somewhere else. The images never take more views than the
ordinary lights leave, whatever `MinInvalidatedViewsPerFrame` reserves.

An image that is not asked for in a frame gives up its slot at once; an ordinary light that stops asking keeps its
slot and its map until something needs the room. An image may take such a slot only when its light has not asked for
`kUnrequestedFramesBeforeImageTakesSlot` frames, so a light that a glance away hid for a moment finds its map again.

`ScheduledViews` lists the images' views after the ordinary ones, marked by `CarriedThrough`,
which tells the pass which casters to draw.

### Update policies

`ShadowUpdatePolicy` on the light component:

| Policy | Re-renders when |
|---|---|
| `EveryFrame` | it is scheduled, every frame budget allows |
| `OnChange` | its state hash changes, or a caster event intersects its volume |
| `Static` | only through `InvalidateAll` (the `render.shadow.invalidate` command, or an editor edit that bypasses extracted state) |

The state hash is FNV-1a over the view-projection, sampling params, and tile
size for spots (`HashSpotShadowState`), and over position/far and params for
points (`HashPointShadowState`).

Point slots track `PendingFaces`, a six-bit mask. A point light stays ungranted
until every face has rendered at least once, which is why a newly acquired point
slot bursts its faces -- and thereafter it holds its grant through rotations and
re-renders: pending faces mean the schedule owes work, not that the cube is
unsampleable, and a slightly stale face beats a flickering shadow.
`MarkPointInvalid` re-dirties all six, including faces a previous invalidation
already re-rendered, because a state change moves the whole cube.

### View scheduling order

One budget, `MaxViewsPerFrame` (default 12), shared by both pools. A point face
costs one view, the same as a whole spot tile.

```
reserve = min(MinInvalidatedViewsPerFrame, total pending invalidated views)

1. never-rendered slots, oldest acquisition first, spot before point on ties
     spot tiles may consume the full budget
     point face bursts stop short of the reserve
2. the reserve, oldest invalidation first
     a point slot re-renders one face per reserved view and keeps the rest pending
3. EveryFrame slots in stable slot order: spot pool, then point pool
     a point slot refills its face rotation only once the previous one finished,
     so a budget clamp still cycles coverage over all six faces
4. remaining budget drains the rest of the invalidated backlog
```

The reserve exists so `EveryFrame` demand and never-rendered point bursts cannot
starve the oldest invalidations indefinitely.

Cross-pool ordering is total: by frame stamp, then spot before point, then slot
index. There is no unordered container anywhere in the schedule.

The schedule and every mechanical pool rule are written once over the
pool-neutral slot state (`render/ShadowSlotPool.h`): a pool is a span of
slots plus its sub-view mask (one bit for a spot tile, six face bits for a
point cube) and two hooks, and `ShadowResidency` composes the two pools
while owning the atlas allocator, the typed rendered records, and the
per-pool invalidation policies. "Spot before point" is "lower pool ordinal
wins"; a third pool would be one more descriptor entry, not another copy of
the scheduling.

### Failure handling

`ShadowDepthPass` reports back into the arbiter:

- `MarkViewFailed(slot)`: clears `EverRendered`, marks invalid, and erases the
  slot's grant from this frame's list.
- `MarkPointFaceFailed(slot, face)`: re-sets that one pending bit and erases the
  grant for the failure frame. The slot's other faces already match its
  rendered record, so only the failed face re-queues, and the grant returns
  from the cached faces on the next frame while it waits.

Both are paired with `RevokeGrant` on the light set, so nothing samples a slot
whose content does not match its published record.

### Introspection

`SlotInfo` / `PointSlotInfo` return per-slot snapshots (owner, allocation,
policy, ever-rendered, invalid, pending faces, frames since acquired, frames
since rendered). The editor lighting panel reads these through
`ShadowResidencyReadout`; the runtime publishes aggregates through
`ShadowFrameStats`.

## Caster extraction and invalidation

`ShadowCasterExtractionSystem::Extract` walks every active registry and appends
one `ShadowCasterItem` per masked, shadow-casting section of every visible
mesh whose component has `CastShadows`. A section contributes only if its
resolved material has `CastShadows`; the item records whether that material is
double-sided, which selects the depth pipeline.

The per-entity record table is built **only when `emitRecords` is true**, which
`DefaultRenderPipeline` sets from `ShadowResidency::HasOnChangeSlots()`. With no
on-change slot resident, nothing consumes the table and it is not built.

`ShadowCasterState` is what a silhouette change means:

| Field | Why |
|---|---|
| `WorldBounds` | quantized to 1/16 world unit, so float noise in transform propagation cannot read as movement |
| `Mesh`, `Materials` | swapping either changes the silhouette |
| `EffectiveShadowSectionMask` | which sections actually cast |
| `ShadowMaterialStateHash` | FNV over (section index, cast flag, double-sided flag) for every resolvable masked section, so a base-color edit does not read as a change |

`ShadowCasterDiff::Apply` sorts this frame's records by key, sorted-merges them
against the retained previous table, and emits `Added` / `Removed` / `Changed`
events. `Removed` carries the previous bounds and `Changed` carries the union of
previous and current, so a caster leaving a shadow volume still invalidates it
at the departure site. The table is swapped whether or not events were emitted,
which keeps it current while no consumer wants events.

## Sampling

`engine/shaders/shadow_sampling.glsli`. `PlaceInSpotShadow` and `PlaceInPointShadow` find a surface's place in a
light's map, or that the map does not cover it; the functions that read the map there differ only in how many
samples they take. What follows is the filtered pair, which opaque and blended meshes use.

### Spot

```glsl
receiver = worldPos + geometricNormal * SamplingParams.x * SamplingParams.z
clip     = shadow.ViewProjection * vec4(receiver, 1)
bail lit if clip.w <= 0, or z outside [0,1], or uv outside [0,1]
atlasUv  = logicalUv * AtlasScaleBias.xy + AtlasScaleBias.zw
softness = clamp(SamplingParams.y, 0.5, 4.0)
3x3 tent (offsets -1.5, 0, 1.5, weights 1/2/1) scaled by softness * texelSize
visibility = weighted sum / 16
```

`SamplingParams.x` is the world size of one texel at the far plane, computed at
extraction as `2 * range * tan(outerAngle) / kSpotShadowInnerExtent`. The
arbiter rescales it when a request was downgraded to a smaller tile, so a
downgraded tile offsets by its own coarser texels. `SamplingParams.z` is the
per-light `ShadowBiasScale`.

Offsetting the receiver along the geometric normal (not the shading normal) is
the primary acne control; the pipeline depth bias is the secondary one.

`clip.z` and the depths in the maps follow the renderer's one convention
([depth.md](depth.md)): the light's near plane is at 1, the maps clear to 0, and a
receiver is lit when it is at least as near as what the map holds.

### Point

Same structure adapted to directions. The depth reference is computed from the
major-axis distance so it matches what the cube face's projection wrote:

```glsl
reference = near * (far - d) / ((far - near) * d),  d = majorAxis, near < d < far
```

Five taps: the direction itself plus four offset along a tangent basis, each
re-normalized, averaged. The filter offset is
`clamp(softness, 0.5, 4.0) * 2 / cubeExtent`.

The `w` component of the cube coordinate is the array index, which is the slot
index directly (one cube per slot).

### Visibility composition

`ResolveFilteredShadowVisibility` returns 1.0 immediately when the material has
`ReceiveShadows = false`, and otherwise lerps the filtered result toward 1.0 by
`render.shadow.darkness`. `ResolveSingleShadowVisibility` is the same with one hardware-filtered sample, for a
surface that hides the stepped edge itself: `sencha.fluid_surface` moves the sample with its ripples. Both are 1.0
when `ShadowIndex >= Count`, which is how a revoked or never-granted light reads
as unshadowed.

## Far from the origin

The shadow passes work in world positions. `shadow_depth.vert.glsl` multiplies a light's
view-projection by an instance's world matrix, and `PlaceInSpotShadow` multiplies it by the
fragment's world position. Nothing is subtracted first, as the main view does
([shaders.md](shaders.md#projecting-from-the-eye)), so the sums carry terms as large as the
coordinates. A point light's receivers are placed by `receiver - light`, which two nearby floats
subtract exactly.

How far that moves a surface in its light's map is measured by
`ShadowPlacementFarFromOrigin` (`test/runtime/ShadowPlacementFarFromOriginTests.cpp`). A floor of
metre tiles and a turned post are lit by the default spot light (10 m range, 35 degrees, a 512
tile), the default point light, and a point light carried 2 m behind a link's far end. The whole
figure is moved off every axis. Each floor point and each caster vertex is projected in 32 bits as
the passes project it, then compared, in 64 bits, against the same light's map built at the
origin. The worst of each, receiver and caster added together along the ray:

| Light | Distance | Along the ray | Share of the normal offset | Across |
|---|---|---|---|---|
| Spot | 2 km | 0.19 mm | 0.7% | 0.01 texel |
| | 10 km | 1.4 mm | 4.8% | 0.08 texel |
| | 50 km | 6.6 mm | 23% | 0.46 texel |
| Point | 2 km | 0.09 mm | 0.2% | 0.01 texel |
| | 10 km | 0.75 mm | 1.9% | 0.04 texel |
| | 50 km | 2.9 mm | 7.3% | 0.17 texel |
| Carried through a link | 2 km | 0.28 mm | 0.9% | 0.01 texel |
| | 10 km | 2.2 mm | 6.6% | 0.11 texel |
| | 50 km | 9.6 mm | 30% | 0.29 texel |

The normal offset (28 mm for the spot, 39 mm for the point, 33 mm for the carried light) is what
keeps a surface from shadowing itself, so an error well inside it cannot cause acne. To 10 km
the error is about one step of the 16-bit map, 1.9 mm at 5 m from the spot, and a shadow's edge
moves by a tenth of a texel at most. At 50 km an edge can be half a texel from where it would be
at the origin, and can shimmer by that much as its light moves. The test's bounds tighten with
distance: 0.1% of the offset and 0.01 texel at the origin, 2% and 0.03 texel at 2 km, 10% and
0.2 texel at 10 km, and 40% and 0.6 texel at 50 km.

The test mirrors the shaders' placement by hand, in C++. If a shader changes and the mirror does
not, the test goes on measuring the old placement; the twins below render the real one and guard
against that drift.

Making the product light-relative would not remove all of it. The fragment's world position is
itself a 32-bit float: floats are about 1 mm apart at 10 km and 4 mm apart at 50 km, and the
forward pass would have to carry positions measured from the eye to do better.

The `ShadowTwin` golden tests check the same on the GPU, with three figures of the render host
(`shadow_spot`, `shadow_point`, `shadow_light_image`). Each is drawn 120 m over
`levels/golden_linked_views`, clear of its rooms, and again 2, 10 and 50 km from there, and
each far picture is compared with its twin, not with a stored reference
([golden-images.md](golden-images.md#the-shadow-twins)). They catch a shadow moved by about a third
of a texel; the tenth of a texel above rests on the headless model, not on the pictures. At 10 km
the hard edge of the carried light's patch moves about a pixel. That is an edge rounding as a
mesh's does, not a shadow error, and the twins leave it out. Its strip of light meets the floor
at a grazing angle, where a small shift moves the stairs along a long shadow edge, so that
figure is allowed more.

## Known artifact: the spot wedge

Spot shadows can show a wedge-shaped umbra near the cone rim. This was
investigated and the volume math verified correct: the wedge is physically what
a cone-projected shadow of a finite occluder looks like at that angle. It is not
a bug. The knobs that change its severity are authoring and quality settings:
cone falloff angles, PCF softness clamp, and the per-light receiver bias scale.
