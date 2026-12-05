# Linked views

A linked view is the scene in front of a link's far aperture, drawn from the
main camera carried through the link's mapping and shown on the near aperture.
Links themselves, their mapping and their resolution are in
[`docs/zone/links.md`](../zone/links.md). This document is the renderer's half.

One hop only: a view never asks for another view, and an aperture met inside a
view shows the flat surface. Kyusu's viewports draw no linked views; play in
editor does (`docs/deferred.md`, "Linked views in Kyusu viewports").

## Views in the runtime frame

`DefaultRenderPipeline` holds the frame's views as a fixed array of
`RenderViewFrame` records (`render/RenderViewFrame.h`), the main view first.
A record is everything one camera's extraction produces: the camera, the render
queue, the light set (which carries the view's ambient and sky switch), the
particle draw set, and the shadow requests. The features drawing the main view
bind record zero; the linked views take records 1 to `kMaxLinkedViews`.

| Piece | Where | Does |
|---|---|---|
| `LinkedViewSelection` | `render/LinkedViewSelection.h` | ranks the frame's requests, picks the views, lists the apertures drawn flat |
| `CarryCameraThroughLink` | `render/LinkedViewCamera.h` | the carried camera with the oblique near plane |
| `LinkedViewFrame` | `render/LinkedViewFrame.h` | the frame's chosen views and flat surfaces; shared by the two features |
| `ViewShadowRequests` | `render/ViewShadowRequests.h` | every view's shadow requests merged for the one residency update |
| `LinkedViewRenderFeature` | `render/feature/`, Offscreen | draws each view into its target |
| `LinkedViewCompositeFeature` | `render/feature/`, MainColor | draws each aperture's surface in the scene |
| `LinkedViewRecorder` | `graphics/vulkan/` | the views' targets and the passes that draw a view's sky, particles and flat surfaces |
| `LinkedViewSurfacePass` | `graphics/vulkan/` | the surface's own pipeline and box |

The main view is not a `FrameComposition` view. It is drawn by the MainColor
features inside the scene scope the renderer opens, and the presentation's scene
target is not a store target a `FrameView` could name. The linked views are
declared through a `FrameComposition` inside their feature, which orders them;
their dependence on the shadow atlas and the posed skinned meshes is the feature's
declared dependency on the shadow feature (and through it the pose feature),
which is the mechanism `FeatureRegistrationOrder` already owns for work between
features.

## Choosing views

Each frame, after the main view's lights, `ExtractLinkedViews` reads
`ResolvedLinks` and the main camera. The camera is the presented one, built from
`PresentationPoseOf`, so on the frame a character crosses the side the eye is
drawn on decides the view: before the crossing fraction the eye is still on the
entry side and the view is the far side; after it the eye is there. Both images
are the same scene from the same place, so the crossing shows no cut.

An end of an active link asks for a view when:

- its zone's partition is in the frame's visible set,
- the eye is in front of it (`ClassifyApertureSide`, `PlaneSide`),
- its rectangle meets the frustum and covers a nonzero share of the screen.

It is drawn flat instead when its link's `Directions` do not carry a traveller in
through it (a view shows where you would go), when the far zone's partition is
not in the visible set (presentation transforms are propagated over that set
only, so anything outside it would be stale), or when it covers less of the
screen than `render.linked_views.min_area`. The resident end of a link waiting
on its other zone is drawn flat when its zone is visible.

Requests rank by, in order: the eye's near volume reaching the aperture (the
distance to the near plane's corners), projected area, whether the request drew
last frame, link id, side A first. Nothing in the key depends on entity
allocation or zone load order. The first `render.linked_views.max` requests get
a view; the rest are drawn flat and counted as dropped.

## Extracting a view

For each chosen request, into the next record:

1. **Camera.** `CarryCameraThroughLink`: the view matrix is the main view's
   composed with the inverse mapping, so the carried camera has the main
   projection apart from its near plane and its image lines up with the main
   image on screen. The carried camera excludes no entity: an eye seen through a
   link sees whoever stands there, its own body included.
2. **Partitions.** The far zone's and the persistent partition
   (`PartitionsSeenThrough`). Never every resident zone.
3. **Queue.** `RenderExtractionSystem::Extract` with that camera and set into the
   record's own queue. Extraction culls and depth-keys against the camera it is
   given. No outlines: they are a main-view effect.
4. **Lights.** `LightExtractionSystem::Extract`, the render cvars, and the far
   zone's probe volumes, into the record's own light set.
5. **Particles.** Extracted and sorted for the carried camera, with what the
   main view and the views before it left of the drawn-particle budget
   (`ParticleBudgetLeft`). The oblique near plane clips particles behind the
   exit plane.
6. **Apertures met.** `CollectAperturesSeenInView`: every end in the far zone in
   front of the carried eye and on its screen is drawn flat in the view. The far
   aperture itself is behind the carried eye and is never among them.

### Shadows

`ShadowResidency::Update` advances its frame counter per call, so it runs once a
frame over every view's requests (`ViewShadowRequests::Merge`): the main view's
in order, then each light only a linked view asks for. A light both views see is
requested once, with the main view's score. Each merged request's light index is
its own position, so a grant names the request it answers, and
`ViewShadowRequests::ApplyGrants` stamps it on each view's light by the light's
key, then copies the slot records every view samples. The existing budgets
apply; a linked view's light that gets no slot is unshadowed and counted as a
denied request. With one view this is exactly the direct update and
`ApplyGrants` (`ViewShadowRequests.OneViewIsGrantedExactlyAsTheDirectUpdate`).

A shadow view whose recording fails (frame scratch exhausted) is revoked from
every view's lights: the shadow feature hands `ShadowDepthPass` the linked
views' light sets beside the main one.

### Skinned meshes

Posed vertex buffers are keyed by `RenderEntityKey`, so an entity extracted by
two views must have one pose instance. Before each linked view extracts,
`SkinnedPoseFrameData::IndexInstances` sorts the instances so far, and a view
meeting an entity an earlier view posed reuses its slot: two queue items share a
`PoseSlot`. Pose selection then runs once over the union. An instance ranks by
the depth of the view that registered it: the main view's when it sees it, the
carried camera's when only a link does. Under the pose budget the main view's
meshes keep their own rank; a linked-only mesh close to the carried camera can
still outrank a far one in the main view.

## Targets

`LinkedViewRecorder` owns a `RenderTargetStore` with one target per view slot,
created the first time the slot draws:

- colour `kSceneColorFormat` and the presentation's depth format, stencil
  included when it has one, so the forward pipelines' single
  `PipelineVariantSet` key serves both scopes;
- `WithinFrame` lifetime: written in Offscreen, sampled by the composite in
  MainColor, ordered by the session's barriers (`docs/renderer/resources.md`);
- extent the main extent times `render.linked_views.scale`, each side clamped to
  16..4096 (`LinkedViewTargetExtent`);
- a target no view drew for the store's quiet interval (120 frames) has its
  images evicted; a slot never used holds none.

A view draws only inside a scissor around its aperture's screen bounds
(`ScissorForBounds`). `FrameContext::Scissor` carries it to the passes; every
scope starts with none, so outside a linked view nothing changes.

## Clipping at the exit plane

The carried projection's near plane is the far aperture's plane in view space
(`MakeObliqueProjection`, after Lengyel). It needs no device feature and no
shader change. Depth stays `[0, 1]`; the oblique plane redistributes depth inside
the view only, and nothing outside it reads that depth. The far plane tilts to
pass through the original far corner opposite the near plane, so at steep angles
distant geometry near one corner of the view is clipped earlier than in the main
view. When the eye is closer to the plane than `kLinkedViewMinPlaneDistance`
(1 cm) the plane is pushed to that distance, which keeps the projection finite;
the cost is that a centimetre of the far side next to the aperture is clipped
while the eye stands on the plane. The carried frustum's near plane is the exit
plane itself, so extraction culls what the GPU would clip.

A per-draw clip plane is a different mechanism, for meshes straddling an
aperture, and is not used here.

## The surface

`LinkedViewSurfacePass` draws a box per aperture: the front is the aperture's
rectangle, the other faces reach `render.linked_views.surface_depth` (0.25 m)
behind it, inset a millimetre at the back so the sides never lie on the recess
walls. Depth is tested and written, culling is off. Each fragment samples the
view's target at its own screen position (the target lines up with the screen),
or writes the flat colour (`render.linked_views.fallback_r/g/b`, linear) when
the aperture has no view. As the camera nears the aperture its near plane cuts the
front face and meets the box's inner faces, which sample the same image, so the
recess never shows. The depth must exceed the camera's near plane and stay inside
the recess, which character traversal already requires to be a capsule radius
plus margin deep.

`LinkedViewCompositeFeature` draws, in the scene, every chosen view's aperture
and every aperture drawn flat. It records after the sky and the mesh particles and
before the meshes: opaque surfaces in front of an aperture pass the depth test
over it, those behind it fail, and blended surfaces and particles draw over it
afterwards as over any opaque surface. Drawn before the opaque meshes rather than
between the opaque and blended halves of the forward pass, which records both in
one call, it gives the same image. The ordinary opaque shader knows nothing of
links. Linked views are not post-processed: they are composited into scene colour
before post, so post applies once to the final image.

## What a view draws

`LinkedViewRenderFeature` (Offscreen, after shadow and pose) clears the target,
then draws with the view's camera, inside the scissor: the sky (from the
untilted main projection, since the sky reads only directions), the mesh
particles, the flat surfaces of the apertures it meets, the opaque and blended
meshes through the main view's `MeshForwardPass` with the view's
`DrawContext`, then the particles. The forward pass overwrites its stats per
draw, so the feature adds them up per view. One GPU scope, `LinkedViews`, brackets
all the views; it is recorded only when a view draws.

## Limits

Recorded in [`constraints.md`](constraints.md#linked-views) with their counters.

| Limit | Default | Set by | Past it |
|---|---|---|---|
| Linked views per frame | 2, at most `kMaxLinkedViews` (4) | `render.linked_views.max`, live | the lowest ranked requests draw flat; counted as dropped |
| Target scale | 1.0 | `render.linked_views.scale`, live | clamped to 0.25..1; each side to 16..4096 |
| Target bytes | extent x (8 + depth texel) per view drawn | derived | a view whose target cannot be made draws flat; counted |
| Projected area | 0 | `render.linked_views.min_area`, live | below it, no request: drawn flat |
| Main view-uniform floor | 24 KiB | `graphics.scratchViewFloorBytes` | a linked view that would leave the main view's block or instance stream unservable is dropped and counted |

Linked views record before the main view, so each is admitted against what the
main view and the views admitted before it will take (`AdmitLinkedViewScratch`):
the main view's uniform block is never starved. Dropping logs a warning when it
starts and a line when it stops, and counts between (`LinkedViewFrame::FinishRecording`).

## Cost

With no resolved link and no waiting end, extraction costs one resource lookup;
no view, target, scratch block, pass or allocation follows. With links, selection
is linear in active link ends, and each drawn view costs a culled extraction of
its far zone and the persistent partition, a light selection, a particle
extraction, and the forward draws of what it sees inside its scissor. Nothing is
proportional to total resident content.

## Counters

`RenderStats`, capture schema 14: `linked_views_requested_count`, `_drawn_count`,
`_dropped_count`, `linked_view_target_pixels_count`, `_target_bytes`,
`_targets_resident_count`, `_queue_items_count`, `_draw_calls_count`,
`_composite_draws_count`, `_fallback_draws_count`, and
`particles_dropped_from_linked_views_count`. CPU scope `Extract/LinkedViews`, GPU
scope `LinkedViews`. With profiling off nothing is recorded.

## Particle detail

`ParticleEnvironment::Viewers` holds every camera the frame may draw particles
for. `ParticleSystem` builds it from the presented camera and the camera carried
through every link end that requests a view, capped or not, so an instance only a
link can see is not paused, and one near any view emits its whole rate.
