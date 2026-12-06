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
A record is everything one camera's extraction produces: the camera and its
untilted projection, the render queue, the light set (which carries the view's
ambient and sky switch), the particle draw set, the shadow requests, the link
apertures it draws flat, and whether the frame's linked views show on its
apertures (the main view's, when the frame chose any). The main view is record
zero; linked views take records 1 to `kMaxLinkedViews`.

| Piece | Where | Does |
|---|---|---|
| `RenderViewExtraction` | `render/extract/` | fills records from the World: queue, lights, particles, and the linked views; needs no device |
| `LinkedViewSelection` | `render/LinkedViewSelection.h` | ranks the frame's requests, picks the views, lists the apertures drawn flat |
| `CarryCameraThroughLink` | `render/LinkedViewCamera.h` | the carried camera with the oblique near plane |
| `LinkedViewFrame` | `render/LinkedViewFrame.h` | the chosen views and their outcomes; the scratch admission |
| `ViewShadowRequests` | `render/ViewShadowRequests.h` | every view's shadow requests merged for the one residency update |
| `ISceneViewContent` | `render/SceneViewContent.h` | what a MainColor feature draws, for any record |
| `LinkedViewRenderFeature` | `render/feature/`, Offscreen | records each chosen view into its target through the content features |
| `LinkedViewCompositeFeature` | `render/feature/`, MainColor | draws each aperture's surface, in the scene and in a view |
| `LinkedViewRecorder` | `graphics/vulkan/` | the views' targets and the scope a view records in |
| `LinkedViewSurfacePass` | `graphics/vulkan/` | the surface's own pipeline and box |

What a scene view draws has one owner per part: the sky, mesh particle, surface,
mesh and particle features each implement `ISceneViewContent::RecordView` for a
record, and record the main view through it in their `OnDraw`. After the
renderer commits the features, the pipeline hands the linked view feature those
content features in the order the resolver gave them in MainColor
(`Renderer::FeaturesInPhase`), so the order a view draws in is the feature
graph's, written once. Outlines and debug lines are main-view only. The
editor's viewports still compose their own scene (`docs/deferred.md`,
"Editor viewports on the scene view content").

The main view is not a `FrameComposition` view. It is drawn inside the scene
scope the renderer opens, and the presentation's scene target is not a store
target a `FrameView` could name. The linked views are declared through a
`FrameComposition` inside their feature; their dependence on the shadow atlas
and the posed skinned meshes is the feature's declared dependency on the shadow
feature, the mechanism `FeatureRegistrationOrder` owns for work between features.

## Choosing views

Each frame, after the main view's lights, `ExtractLinkedViews` reads
`ResolvedLinks` and the main camera. The camera is the presented one, built from
`PresentationPoseOf`, so on the frame a character crosses the side the eye is
drawn on decides the view: before the crossing fraction the eye is still on the
entry side and the view is the far side; after it the eye is there. Both images
are the same scene from the same place, so the crossing shows no cut.

The presented eye is not always where its body is. The bob sways it about a
centimetre to each side and drops it at each footfall, a shake translates it, and a
character may stand with its centre a hair in front of a plane, so the eye can be
past a plane its body has not crossed. `PresentCameraView` decides that side, once:
when the step from the camera's placed pose (on its body's side, from
`PresentationPoseOf`) to the presented eye passes through an aperture's rectangle
from the front, and that end shows its far side (`ShowsWayThrough`: a traveller may
enter there and the far zone is drawn), the view, and the offset carried to what the
camera holds, go through that link's mapping. The main view is then drawn from the
camera a view through that aperture would have used, and selection runs from there
like any other frame. An eye past the plane beside the rectangle, or behind an end
drawn flat, is not carried. With no resolved link this costs one resource lookup.

An end of an active link asks for a view when:

- its zone participates visibly (`ResolvedLink::Participation`, the frame's),
- the eye is in front of it (`ClassifyApertureSide`, `PlaneSide`),
- its rectangle meets the frustum and covers a nonzero share of the screen.

It is drawn flat instead when its link's `Directions` do not carry a traveller in
through it (a view shows where you would go), when the far zone does not participate
visibly (presentation transforms are propagated over visible zones only, so
anything outside them would be stale), or when it covers less of the
screen than `render.linked_views.min_area`. The resident end of a link waiting
on its other zone is drawn flat when its zone is visible.

Requests rank by, in order: whether the main view may see the aperture (one
proven hidden ranks last, see below), the eye's near volume reaching the aperture
(the distance to the near plane's corners), projected area, link id, side A first.
A request that drew last frame counts its area `kHeldViewAreaMargin` (1.25) times,
so two similar apertures at the cap do not trade the view each frame. Nothing in
the key depends on entity allocation or zone load order. The first
`render.linked_views.max` requests get a view; the rest are drawn flat and counted
as dropped, except a hidden one, which nobody sees drawn flat.

### Hidden apertures

An aperture behind a wall still asks for a view, and with more requests than the
cap it could take a slot a visible one needs: far ends hundreds of metres away
inside closed rooms do exactly that. So when, and only when, the frame has more
requests than `render.linked_views.max`, `LinkedViewSelection` asks of each one
whose near volume the eye does not reach whether the main view can see it at all
(`ApertureHidden`, `render/ApertureOcclusion.h`). A hidden request still asks for
a view and still gets one while a slot is free; it only ranks after every visible
one, ties keeping the order above. Within the cap nothing is tested.

The test is a grid of sight lines from the presented eye to the aperture's
rectangle, cast with `TestSight` through `PhysicsQueries` against the level's
collision during extraction, on the frame thread after the frame's ticks. An
aperture is hidden only when every line first meets drawn level geometry: static
collision (`IsLevelGeometry`) owned by an entity in a partition the frame draws,
whose hit lies inside no blended or alpha-masked item of the main view's queue
(`CollectSeeThroughBounds`, so glass and grates hide nothing). A line that reaches
the aperture, or first meets a moving body, a character, a trigger, collision in a
zone the frame does not draw, or a see-through surface, makes the aperture visible.
False "hidden" would draw a visible aperture flat; false "visible" only costs a slot,
so every doubt goes to visible:

- the lines stand at the centres of a square grid over the rectangle, about
  `kApertureSightSpacingPixels` (4) pixels apart at most across its unclipped screen
  bounds, so a visible part narrower than that between two lines can be missed;
- an aperture needing more than `kApertureSightLinesPerSide` (8) lines along a
  side, larger than 32 pixels on screen, is not tested and counts as visible;
- an aperture whose bounds take the whole view is not tested.

Only collision can hide an aperture, so geometry drawn without collision hides
nothing.

Cost: nothing below the cap. Past it, per requesting aperture, one ray for a
visible one in the usual case (the first line that reaches it ends the test) and
up to 64 for a hidden one, plus one box test per see-through item for each line
that hits level geometry. A far end 200 to 400 metres off is a few pixels tall and
takes one to six lines. The alternative, a depth pyramid of the previous frame's
main view, sees exactly what is drawn, but the renderer has none: it needs a
reduction pass and a readback per frame in flight, answers two or three frames
late (so an aperture coming out from behind a corner would rank hidden for those
frames), and cannot run headless. Not measured: the rays are Jolt queries against
the static broadphase, a few microseconds each.

## Extracting a view

For each chosen request, into the next record:

1. **Camera.** `CarryCameraThroughLink`: the view matrix is the main view's
   composed with the inverse mapping, so the carried camera has the main
   projection apart from its near plane and its image lines up with the main
   image on screen. The carried camera excludes no entity: an eye seen through a
   link sees whoever stands there, its own body included.
2. **Partitions.** The far zone's and the persistent partition
   (`PartitionsSeenThrough`). Never every resident zone, so a zone beyond the
   far zone (another room through a doorway past the exit) does not appear in
   the view: its doorway shows whatever the far zone holds behind it, usually
   the sky.
3. **Queue.** `RenderExtractionSystem::Extract` with that camera and set into the
   record's own queue. Extraction culls and depth-keys against the camera it is
   given. No outlines: they are a main-view effect.
4. **Lights.** The main view's light set copied whole for its tunables, then
   `LightExtractionSystem::Extract` and the far zone's probe volumes into it.
5. **Particles.** Extracted and sorted for the carried camera, with what the
   main view and the views before it left of the drawn-particle budget
   (`ParticleBudgetLeft`). The oblique near plane clips particles behind the
   exit plane.
6. **Apertures met.** `CollectAperturesSeenInView`: every end in the far zone in
   front of the carried eye and on its screen goes into the record's
   `FlatApertures`. The far aperture itself is behind the carried eye and is
   never among them.

### Shadows

`ShadowResidency::Update` advances its frame counter per call, so it runs once a
frame over every view's requests (`ViewShadowRequests::Merge`): the main view's
in order, then each light only a linked view asks for. A light both views see is
requested once, with the main view's score. Each merged request's light index is
its own position, so a grant names the request it answers, and
`ViewShadowRequests::ApplyGrants` stamps it on each view's light by the light's
key, then copies the slot records every view samples. The existing budgets
apply; a linked view's light that gets no slot is unshadowed and counted as a
denied request. With only the main view the pipeline skips the merge and runs
the direct update and `ApplyGrants`, which the merged path reproduces exactly
for one view (`ViewShadowRequests.OneViewIsGrantedExactlyAsTheDirectUpdate`).

A shadow view whose recording fails (frame scratch exhausted) is revoked from
every view's lights: the shadow feature hands `ShadowDepthPass` the linked
views' light sets beside the main one.

### Skinned meshes

Posed vertex buffers are keyed by `RenderEntityKey`, so an entity extracted by
two views must have one pose instance. Before each linked view extracts,
`SkinnedPoseFrameData::IndexInstances` sorts the instances so far, and a view
meeting an entity an earlier view posed reuses its slot: two queue items share a
`PoseSlot`. Instances a linked view adds are marked `LinkedOnly`, and pose
selection serves every main-view instance (never posed, longest waiting, then
nearest) before any linked-only one, which then rank by their depth along the
carried camera. Under the pose budget the main view wins.

## Targets

`LinkedViewRecorder` owns a `RenderTargetStore` with one target per view slot,
created the first time the slot draws:

- colour `kSceneColorFormat` and the presentation's depth format, stencil
  included when it has one, opened by `MakeLinkedViewScopeDesc` in exactly the
  scene scope's formats, so every pipeline's single `PipelineVariantSet` key
  serves both scopes;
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
view. When the eye is closer to the plane than that,
the plane is held the main camera's near distance in front of it
(`NearPlaneDistance`, 1 cm when the projection names none), which keeps the
projection finite and clips exactly what the main view will clip once the eye
has crossed, so the frames either side of a crossing agree. The carried frustum's near plane is the exit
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
one call, it gives the same image with two exceptions: under the Overdraw debug
view the surface writes its own colour where the view expects the clear, and an
opaque surface exactly coplanar with an aperture's front draws over it
(`LESS_OR_EQUAL`, recorded later) where drawn after it would not. The ordinary opaque shader knows nothing of
links. Linked views are not post-processed: they are composited into scene colour
before post, so post applies once to the final image.

## What a view draws

`LinkedViewRenderFeature` (Offscreen, after shadow and pose) clears the target
to the scene clear (`kSceneClear`) and records, inside the scissor, every content
feature's `RecordView` for the view's record, in MainColor order: the sky (from
the untilted projection, since the sky reads only directions), the mesh
particles, the flat surfaces of the apertures it meets, the opaque and blended
meshes through the main view's forward pass, then the particles. The forward
pass overwrites its stats per draw, so the content features add them up per
view. One GPU scope, `LinkedViews`, brackets all the views; it is recorded only
when a view draws.

## Limits

Recorded in [`constraints.md`](constraints.md#linked-views) with their counters.

| Limit | Default | Set by | Past it |
|---|---|---|---|
| Linked views per frame | 2, at most `kMaxLinkedViews` (4) | `render.linked_views.max`, live | the lowest ranked requests draw flat; counted as dropped |
| Target scale | 1.0 | `render.linked_views.scale`, live | clamped to 0.25..1; each side to 16..4096 |
| Target bytes | extent x (8 + depth texel) per view drawn | derived | a view whose target cannot be made draws flat; counted |
| Projected area | 0 | `render.linked_views.min_area`, live | below it, no request: drawn flat |
| Sight lines per aperture side | 8, 4 pixels apart | `kApertureSightLinesPerSide`, `kApertureSightSpacingPixels` | the aperture is not tested and counts as visible |
| Main view-uniform floor | 24 KiB | `graphics.scratchViewFloorBytes` | a linked view that would leave any of the main view's known scratch unservable sheds its optional work, then is dropped and counted |

Linked views record before the main view, so `AdmitLinkedViews` admits each
against the room the slice still has (`ScratchRoom`: each pool's unused floor,
and the shared space counted once) beside everything the main view will take
(its view uniforms, instance stream, particles, mesh particles and surfaces)
and everything the views admitted before it take. Each view's need includes the
worst-case padding the ring puts before its uniform block (the uniform alignment
less the stream alignment), which it charges to the block's pool. A view that fits only
without its optional work (particles, mesh particles, flat surfaces) draws
without them, counted in `particles_dropped_from_linked_views_count`; one that
does not fit at all is dropped. The main view's outlines and debug lines are not
reserved: they are small and have no count at admission time. Dropping logs a warning when it
starts, splitting the frame's drops into those past the cap (a hidden request past it is no drop), those without a target and those
without frame scratch, and a line when it stops, and counts between
(`LinkedViewFrame::FinishRecording`). Ends drawn flat because their far side is waiting or not
visible, their direction refuses the traveller, or they are under `render.linked_views.min_area`
are not drops.

## Cost

With no resolved link and no waiting end, each frame costs: one resource lookup
and an emptiness check in `DefaultRenderPipeline::ExtractLinkedViews`, which reads no
cvar and no cache until a link exists; a CPU scope timer; `LinkedViewFrame`'s
begin and finish (fixed arrays, a drop period closed); the offscreen feature
quieting four empty target slots; and the composite's emptiness check. Only the
main record is reset, and shadows take the direct path. No view, target, scratch
block, pass or allocation follows (`LinkedViewFeatures.WithNoLinksNothingIsExtractedRecordedOrAllocated`,
`TheWrapperBuildsNoInputsForAWorldWithNoLinks`).
Particle detail builds the main viewer as before and looks up the resolved
links. None of this was measured; it is a handful of branches beside a frame's
extraction.

With links, selection is linear in active link ends, and each drawn view costs a
culled extraction of its far zone and the persistent partition, a light
selection, a particle extraction, and the forward draws of what it sees inside
its scissor. Nothing is proportional to total resident content.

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

## Demo

`templates/fps/assets/portal_demo.sworld` is a one-zone world made to show space
that is not Euclidean. A bright courtyard (40 m square, gray floor, low green
walls) holds two freestanding gray arches:

- **The room arch**, 8 m north of the start (aperture at z -7.8, facing south).
  Through it is a small, dim room with blue walls, a green and gray tiled floor
  and a red pillar, 200 m east of the courtyard and entered through its south
  wall. Around and behind the arch is plain courtyard, and a blue cube.
- **The turning arch**, 10 m east of the room arch (aperture at x 10, z -5.8,
  facing south). Walking north through it comes out heading east, through the
  west wall of a long green hall 400 m away, with red pillars along its north
  side. A yaw of 90 degrees, so the link stays upright and characters cross it.

Both links are `WorldLink`s in `levels/portal_demo_world.sscene` naming
`LinkAperture`s in `levels/portal_demo.sscene`; the remote ends stand in wall
openings with a closet-deep recess behind them. The world authors no
`player_start`, so the fps template starts its pawn at its default position,
(0, 2, 0), and the render host, which registers no template components, loads
the world too.
`PortalDemoWorld.*` (level cook tests) checks that the links validate and stay
upright, that behind every aperture the fps pawn's whole capsule is free a radius
plus margin deep wherever in the rectangle its centre may pass, that each
opening's rim closes the rectangle's edges within the capsule's skin, that both
resolve Active, and what each still's pose sees. `FpsPortalDemo.*` (template
tests) walks the fps pawn through the real module and input path into each
aperture from across its width, straight, angled, diagonally and jumping, and on
out of the exit, with no recess reported too shallow. `PortalDemoWorld.TheRankingStillsFarRoomEndIsHiddenBehindTheRoomsWalls`
checks still (f) with the brushes as level collision.

Cook (from the repository root, after building):

```sh
R=$PWD/templates/fps/assets
SENCHA_COOK_WORLD=$R/portal_demo.sworld SENCHA_COOK_ROOT=$R build/test/level_cook_tests --gtest_filter=CookWorld.Generate
SENCHA_COOK_LEVEL=$R/prefabs/player_pawn.sscene SENCHA_COOK_ROOT=$R build/test/level_cook_tests --gtest_filter=CookLevel.Generate
```

Play (the dev build writes the template's module to `templates/fps/build/game.so`):

```sh
cd templates/fps && ../../build/app/app --game build/game.so +world portal_demo
```

Stills, through the render host and `render_host.camera.pose` (`x,y,z,yaw,pitch`,
yaw about up from -Z), each written to `/tmp`:

```sh
cd templates/fps
still() { SENCHA_PRESENT_MODE=IMMEDIATE ../../build/test/fixtures/render_host/app --settings none \
    +world portal_demo +set render_host.camera.pose "$1" \
    +render.screenshot "/tmp/portal_demo_$2.png" 150 +set app.exit_after_frames 300; }
still 0,1.7,-2,0,0 a_arch       # (a) facing the arch: the room through it
still 6,1.7,-8,90,0 b_side      # (b) beside the arch, along its thickness: a thin frame
still 0,1.7,-14.5,180,0 c_back  # (c) behind the arch: courtyard only
still 11,1.7,-1,0,0 d_turn      # (d) facing the turning arch: the hall, heading east
still 200,1.7,2,180,0 e_inside  # (e) in the room after crossing, looking back: the courtyard
still -10,1.7,5,-64,0 f_rank    # (f) both arches and the room's far end ask, over the cap of two:
                                #     the far end, hidden by the room's walls, is drawn flat, no drop logged
```

An eye carried through a link ahead of its body needs a body and a bob, which the
render host's camera has neither of, so no still shows it. In play, face east or west
and strafe north through the room arch: the bob then sways the eye across the plane, and
around the crossing the frame shows the room or the courtyard you came from, never the
courtyard behind the arch.
