# Linked views

A linked view is the scene in front of a link's far aperture, drawn from the
main camera carried through the link's mapping and shown on the near aperture.
Links themselves, their mapping and their resolution are in
[`docs/zone/links.md`](../zone/links.md). This document is the renderer's half.

A view may meet another aperture and show a view through it in turn: a portal seen
through a portal, or a corridor of facing ends. Every view, at any depth, comes
from one budget a frame, spent best first by how much of the screen each covers
("Choosing views"). Kyusu's viewports draw no linked views; play in
editor does (`docs/deferred.md`, "Linked views in Kyusu viewports").

## Views in the runtime frame

`DefaultRenderPipeline` holds the frame's views as `RenderViewFrame` records
(`render/RenderViewFrame.h`) in a `RenderViewRecords`
(`render/RenderViewRecords.h`). The main view's record is built in and never moves,
so features bind it once. The linked views' records are allocated together by the
first view drawn and kept from then on: a game that never draws a linked view never
holds them (`RenderViewRecords.LinkedStorageIsMadeByTheFirstLinkedViewAndKept`).
A record is everything one camera's extraction produces: the camera and its
untilted projection, the render queue, the light set (which carries the view's
ambient and sky switch), the particle draw set, the shadow requests and the link
apertures it draws flat. The main view is record zero; linked views take records
1 to `kMaxLinkedViews`, in the order selection chose them, so a view's record
always comes after the record of the view it is seen in. A linked view's record is
one past its slot, and it names the record it is seen in (`LinkedView::Parent`,
the main view's for the first level); a view's record is also its eye's number in
the selection (`LinkedViewRequest::SeenBy`). Extraction never chooses more views
than it has records and targets for: the budget it hands selection is
`render.linked_views.max` bounded by `kMaxLinkedViews`, and zero when the
target extent is empty, so every chosen request gets the next record, and a request
that somehow did not would be counted with those past the cap rather than lost
(`LinkedViewExtraction.EveryRequestIsAViewOrCountedPastTheCap`). A content feature
is told which record it draws (`ISceneViewContent::RecordView`'s `record`); none
works it out from an address.

| Piece | Where | Does |
|---|---|---|
| `RenderViewExtraction` | `render/extract/` | fills records from the World: queue, lights, particles, and the linked views; needs no device |
| `LinkedViewSelection` | `render/LinkedViewSelection.h` | plans the frame's views best first, nested ones included, and lists the apertures drawn flat and the view each is seen in |
| `CarryCameraThroughLink` | `render/LinkedViewCamera.h` | the carried camera with the oblique near plane |
| `LinkedViewFrame` | `render/LinkedViewFrame.h` | the chosen views, the record each is seen in, and their outcomes |
| `LinkedViewDrawPlan` | `render/LinkedViewDrawPlan.h` | which chosen views draw (scratch, target, parent) and the order they record in; needs no device |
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
content features in the order the resolver gave them in MainColor, then in Blended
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

The presented eye is not always where its body is. The rig may hold it ahead of
or above the body's centre, the bob sways it about a centimetre to each side and
drops it at each footfall, a shake translates it, and a character may stand with
its centre a hair in front of a plane, so the eye can be past a plane its body has
not crossed. Nothing here names an effect: whatever moved the eye, the step from
the rig to it says which side it is on. `PresentCameraView` decides that side, once:
when the step from where the camera's rig root is drawn (`PresentationRootOf`,
the entity a relocation moves, so the one whose side the simulation decides) to
the presented eye passes through an aperture's rectangle
from the front, and that end shows its far side to the rig (`IsOpenTo` with `LinkEntry::Shown`: a
traveller may enter there and the far zone is drawn, or the rig itself just came out
there, [`docs/zone/links.md`](../zone/links.md#recent-exits)), the view, and the offset carried to what the
camera holds, go through that link's mapping. The main view is then drawn from the
camera a view through that aperture would have used, and selection runs from there
like any other frame. An eye past the plane beside the rectangle, or behind an end
drawn flat, is not carried. A camera with no parent, such as an orbit camera its
own system stands on a link's far side, is its own anchor. With no resolved link
this costs one resource lookup; with links, one crossing search a frame.

An end of an active link asks for a view when:

- its zone participates visibly (`ResolvedLink::Participation`, the frame's),
- the eye is in front of it (`ClassifyApertureSide`, `PlaneSide`), or within that
  tolerance of the plane inside the rectangle: that eye is stepping through, the
  opening is its whole view, and dropping the aperture for the frame would show
  what lies behind it,
- its rectangle meets the frustum and covers a nonzero share of the screen.

It is drawn flat instead when its link's `Directions` do not carry a traveller in
through it (a view shows where you would go), when the far zone does not participate
visibly (presentation transforms are propagated over visible zones only, so
anything outside them would be stale), or when it covers less of the
screen than `render.linked_views.min_area`. The resident end of a link waiting
on its other zone is drawn flat when its zone is visible.

Requests rank by, in order: the eye's near volume reaching the aperture (the
distance to the near plane's corners, main eye only), projected area, the
shallower view, link id, side A first, and last the view's path. A request that
drew last frame counts its area `kHeldViewAreaMargin` (1.25) times, so two
similar apertures at the cap do not trade the view each frame. Nothing in the
key depends on entity allocation or zone load order. Ranking ignores occlusion:
an aperture hidden behind a wall still takes a view (`docs/deferred.md`,
"Occlusion-aware linked view ranking").

### Views inside views

`LinkedViewSelection::Select` plans the frame best first. It starts from the
main eye's requests and repeatedly takes the best one still waiting. A view once
taken looks for the apertures it meets: every end standing in its far zone, in
front of its carried eye, inside its own frustum (whose near plane is the exit
plane) and on the part of the screen the view covers. Each becomes a request one
level deeper, carrying the view's camera through that end's link, its screen
bounds clipped to the view's own. Taking stops at `render.linked_views.max`
views. A nested view is a view like any other: it competes for the same budget
by the same rank, and the smallest share of the screen is drawn flat first,
whatever its depth.

A view's identity from frame to frame is its path, the chain of link ends it is
seen through (`LinkedViewPath`, an FNV-1a fold of each end). The same end seen
directly and through another link is two views with two paths. The order the
planner takes views does not depend on the budget, so raising it adds views and
never changes which views a lower budget drew
(`LinkedViewSelection.TwoChainsShareTheBudgetBestFirstByArea`).

A request is drawn flat instead of taking a view when:

- it is past `render.linked_views.max_depth` levels (1 is one hop, no view
  inside a view), counted in `linked_views_depth_limited_count`;
- it covers less of the screen than `render.linked_views.min_area`, or, below
  the first level, less than `render.linked_views.nested_min_area` (0.1% of the
  screen, about 2,000 pixels at 1080p), counted in
  `linked_views_below_area_count`. In a corridor of facing ends each level is
  smaller than the last, so the chain ends where a level would be too small to
  read;
- the budget is spent: the requests left over draw flat in the view they are
  seen in, counted as dropped.

Depth never changes a view's resolution. Every view, at any depth, draws into a
target `render.linked_views.scale` times the main extent, and a nested view
lines up with the screen like the first: its scissor is its clipped screen
bounds in target pixels. A level past what the frame can afford is drawn flat,
never coarser.

A view's flat surfaces, waiting ends and requests past the budget are listed
with the view that sees them (`LinkedViewFlatAperture::SeenBy`), and extraction
puts each in that view's record.

## Extracting a view

For each chosen request, into the next record:

1. **Camera.** `CarryCameraThroughLink`: the view matrix is the seeing eye's
   composed with the inverse mapping, so the carried camera has the main
   projection apart from its near plane and its image lines up with the main
   image on screen. The oblique plane is built on the main view's untilted
   projection at every depth, so a view carried twice is the main eye carried
   through both mappings (`CarriedCamera.CarriedAgainItIsTheEyeCarriedThroughBothMappings`).
   It excludes the entity the seeing view does, in the image that
   stands around the carried eye (`ImageSeenThrough`,
   [straddling-meshes.md](straddling-meshes.md#what-a-camera-excludes)). Looking
   into the aperture a first-person player is walking through, that is the half of
   their body already past it; their body standing in sight of the far end is
   another image and is drawn. When the main eye was itself carried through a link
   away from its camera, the view back in through the end it came out of stands
   where the camera stands, inside the body, and hides the body there.
   `PresentedView` records that carry (`CarriedThrough`, `CarriedOutOf`) from the
   same decision that moved the eye, whatever offset caused it; nothing downstream
   names an effect. Two hops from the main eye the image is never the body's, so
   a nested view hides nothing (`EntityImage::None`).
2. **Partitions.** The far zone's and the persistent partition
   (`PartitionsSeenThrough`). Never every resident zone, so a zone beyond the
   far zone (another room through a doorway past the exit) does not appear in
   the view: its doorway shows whatever the far zone holds behind it, usually
   the sky. What a view draws follows where an entity stands, not which
   partition stores it. Mesh, light and shadow-caster extraction also take every
   entity standing in the far zone while another zone stores it, such as a bolt
   fired through a link from the near side, which stays stored where it was
   launched, and skip an entity the far zone stores but that stands in another
   zone, such as that bolt seen from a view back into the zone it was fired from
   (`CollectDisplacedInto`, `docs/zone/membership.md`, "Standing in another
   zone"). A view holding both zones draws it once. The main view does the same
   over its visible set, so every view uses one rule.
3. **Queue.** `RenderExtractionSystem::Extract` with that camera and set into the
   record's own queue. Extraction culls and depth-keys against the camera it is
   given, whose side planes are first narrowed to the view's scissor
   (`NarrowFrustumToBounds` over `ScissorScreenBounds`), so what lies beside the
   aperture on screen is not extracted. No outlines: they are a main-view effect.
4. **Lights.** The main view's light set copied whole for its tunables, then
   `LightExtractionSystem::Extract` and the far zone's probe volumes into it, then
   the light images the view draws: lights carried into the far zone through any of
   its links that carry live light ([linked-lights.md](linked-lights.md)). The main
   view takes its own before the first linked view is extracted.
5. **Particles.** Extracted and sorted for the carried camera, with what the
   main view and the views before it left of the drawn-particle budget
   (`ParticleBudgetLeft`). The oblique near plane clips particles behind the
   exit plane.
6. **Apertures met.** Selection already found them. Every aperture it drew flat
   for this view, and every request seen in it past the budget, goes into the
   record's `FlatApertures`; the views seen in it are drawn by the composite from
   their own targets. The far aperture itself is behind the exit plane and is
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

The shadows of lights carried through links are merged beside them: each image once, at the
highest score any view gives it, the best `render.light_images.max_shadowed` of them asked
for after every other light ([linked-lights.md](linked-lights.md#shadows)). A frame whose
main view draws such an image takes the merged path even with no linked view.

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
  included when it has one, opened by `MakeSceneViewScopeDesc` in exactly the
  scene scope's formats, so every pipeline's single `PipelineVariantSet` key
  serves both scopes;
- `WithinFrame` lifetime: written in Offscreen, sampled by the composite in
  MainColor, ordered by the session's barriers (`docs/renderer/resources.md`);
- extent the main extent times `render.linked_views.scale`, each side clamped to
  16..4096 (`LinkedViewTargetExtent`);
- a target no view drew for the store's quiet interval (120 frames) has its
  images evicted; a slot never used holds none.

A view draws only inside a scissor around its aperture's screen bounds
(`ScissorForBounds`). Its scope's render area is that scissor, so the clear and
the attachments' load and store cover only the aperture
(`MakeSceneViewScopeDesc`); `MakeSceneViewPassContext` gives the passes the
target's whole extent, for the viewport, and the scissor. Both are in
`graphics/vulkan/SceneViewScope.h`, which the pictures of rooms draw through too.

## Clipping at the exit plane

The carried projection's near plane is the far aperture's plane in view space
(`MakeObliqueProjection`, after Lengyel). It needs no device feature and no
shader change. The exit plane is at the near depth; the oblique plane redistributes depth inside
the view only, and nothing outside it reads that depth. The far plane tilts to
pass through the original far corner opposite the near plane, so at steep angles
distant geometry near one corner of the view is clipped earlier than in the main
view. The carried frustum's near plane is the exit plane itself, so extraction
culls what the GPU would clip.

An eye nearer the plane than the main camera's near distance (`NearPlaneDistance`,
1 cm when the projection names none) keeps the main projection, near plane and
all. An oblique plane that close would pass through the eye, and moving it
forward to the near distance would clip a strip of the far side along the plane,
a seam at the aperture's edge while the eye stands in it. Nothing is lost by not
clipping at the plane: a ray through the aperture crosses only the sliver behind
the far end that is nearer than the near distance. In a recess that is the empty
space a traveller passes through; at a flush wall it holds the face the far end is
set on, seen from behind and culled (a double-sided material there would show).
So the view draws what the main view will draw once the eye has crossed, and the
frames either side of a crossing agree.

A per-draw clip plane is a different mechanism, for meshes straddling an
aperture ([straddling-meshes.md](straddling-meshes.md)); the view draws such a
mesh's far half clipped to the exit plane, as every view does.

## The surface

`LinkedViewSurfacePass` draws each aperture's rectangle, in its plane and a hair larger
([why](#the-wall-an-opening-lies-on)), and nothing behind it, so what lies behind the plane, a flush wall, a recess or open space, is the
designer's choice (plan D6). A wall lying in the plane is cut away there
([below](#the-wall-an-opening-lies-on)), so the surface takes no depth bias: a mesh in
front of the plane draws over it however near, and one behind it does not. Each fragment samples the view's target at its own
screen position (the target lines up with the screen), or writes the flat colour
(`render.linked_views.fallback_r/g/b`, linear) when the aperture has no view.
Depth is tested and written. The fragment shader can discard, so the surface is
depth-tested after shading; it covers a few apertures a frame.

**The near plane.** The main view draws its surfaces with depth clamp
(`LinkedViewSurfaceNearPlane::Clamp`; `depthClamp` is a required device
feature). As the camera nears an aperture, the fragments its near plane would cut
take the near depth and are still drawn, so the cut shows the far side and never
the wall the aperture is set on. Only the surface clamps; every other pipeline
clips (`GraphicsPipelineDesc::DepthClamp` is off by default). A linked view draws
its flat surfaces clipped (`Clip`): its near plane is the exit plane, and nothing
between the carried eye and that plane may show.

**An eye in the opening.** An eye within `PlaneSide` of the plane inside the
rectangle (`EyeInApertureOpening`, the test selection uses for an eye whose whole
view is the opening) sees the rectangle edge-on, which covers no pixel. For that
eye the surface is the screen on the side where its rays head behind the plane
(`LinkedViewSurfaceShape::ScreenBehindPlane`, the line from
`ScreenSideBehindAperture`), at the near depth. Just outside the tolerance the
rectangle covers the same pixels but for rays within a hair of the plane.

An orthographic eye has no such shape: its rays are all parallel, so
`ScreenSideBehindAperture` returns nothing and the surface stays the rectangle
(`MakeLinkedViewSurface`). That is exact for it: a pixel's ray crosses the plane
inside the rectangle or outside it, and the rectangle covers the pixels whose rays
cross inside, none when the view runs along the plane. What an orthographic eye
does not get is the whole screen showing the far side, because it has no point of
view to step through
(`LinkedViewSurface.AnOrthographicEyeInTheOpeningStaysTheRectangle`).

**Facing.** Back faces are culled. A surface is drawn only for an eye in front of
the plane or in the opening (`SeeAperture`); an eye that passes the rectangle has
been carried through (`docs/plans/spatial-portals/03-linked-views.md`, section
8), and the main view is drawn from the far side. In front the rectangle covers
the opening, in the opening the screen side does, and once past it the near
aperture is behind the eye, so no frame shows a back face or a gap.

**The far plane.** Depth clamp removes far clipping as it removes near clipping:
a fragment past the far plane takes the far depth and is drawn. A rectangle that
straddles the far plane is drawn whole, its far part over the sky and the clear
where every mesh behind it is clipped, so it can show the view's image or flat
colour where the main view draws nothing else.

`LinkedViewCompositeFeature` draws, in each record, the surfaces of the views
seen in it and the apertures it draws flat (`LinkedViewFrame::AppendSurfacesIn`):
in the scene, the first level's views; inside a view, the views seen through it.
A view's surface is never drawn in another view. It records after the sky and the mesh particles and
before the meshes: opaque surfaces in front of an aperture pass the depth test
over it, those behind it fail, and blended surfaces and particles draw over it
afterwards as over any opaque surface. Drawn before the opaque meshes rather than
between the opaque and blended halves of the forward pass, which records both in
one call, it gives the same image with one exception: under the Overdraw debug
view the surface writes its own colour where the view expects the clear. A
mesh no opening touches is drawn by the ordinary shader, which knows nothing of links. Linked views are not
post-processed: they are composited into scene colour before post, so post
applies once to the final image.

## The wall an opening lies on

An *opening* is the rectangle of a link end's aperture, set in a plane. Its *surface* is what
`LinkedViewSurfacePass` draws over it: the view's image or the flat colour. A *view* is one record of
the frame: the main one, or a linked one drawn from the far side of a link.

An opening set flat on a wall lies in the wall's face, and two things drawn in one plane tie in
depth. Nothing settles the tie: each view cuts the opening out of the meshes it touches, so
inside the rectangle there is only the surface.

**Which meshes, and with what.** Once the views are chosen,
`RenderViewExtraction::CutOpenings` takes each view's record and every surface that view will
draw: those of the views seen in it, then its flat apertures. `RenderQueue::CutAtOpening`
gives a bit of `RenderQueueItem::OpeningCutMask` to each item whose bounds reach the opening's plane
inside its rectangle (`BoxTouchesAperture`); a mesh whose bounds only meet the rim is not cut. The bits
name entries of the view block's `OpeningCuts`, and a draw's push constant carries them to the shader. The cuts are made from the
list of surfaces, so a view has no hole without a surface over it: past the view cap, below an
area floor, waiting or dropped, an opening shows the flat colour in its hole, and a link that goes
inactive has neither in that frame
(`LinkedViewExtraction.TheWallIsCutAtEveryOpeningTheViewDrawsASurfaceFor`,
`.AWallIsWholeAgainTheFrameItsLinkGoesInactive`). An opening that touches no mesh takes no entry,
and a frame with no link makes no test.

**What is cut.** The drawn-in-part shader variant ([straddling-meshes.md](straddling-meshes.md#clip-plane))
discards a fragment seen inside the rectangle, within a millimetre of its plane, and on a face lying
along the plane, its normal within 60 degrees of the opening's (`LiesInOpening` in
`mesh_material.glsli`). The back of a recess, a frame around the opening, a body, a bolt and a decal a centimetre
in front are not in that slab, whatever their bounds touch. A floor, a jamb or the inside of an arch
that ends on the plane faces another way and is whole to its last pixel, though it be one mesh with the
wall. What does lie there and is meant to show is lost with the wall: a decal less than a millimetre in
front of the opening. No test is for a wall: whatever lies in the plane is cut.

A half of a mesh reaching through an opening is never cut: its own plane ends it there.

**The edge.** The surface is the larger, so no pixel is left to the clear colour between it and the
wall. Going out from the rectangle:

- The cut reaches past it by `PositionRoundingMetres`, so the wall's rounding cannot leave a sliver.
- The surface reaches past the cut by as much again (`SurfaceOverCut`, which also bounds the part of
  the screen a view is drawn in).
- The surface then grows by an eighth of a pixel on the screen, worked out at each corner in
  `linked_view_surface.vert.glsl`. The rasterizer snaps a corner to a sixteenth of a pixel (the 4 bits
  of subpixel precision Vulkan guarantees), which moves an edge by up to a sixteenth, and the cut
  does not move with it, so the surface grows by twice that.
- A surface at most doubles: the growth is capped at the rectangle's own half extent, which only an
  opening thinner than an eighth of a pixel on the screen reaches.

In that rim the surface lies over wall that is still there and either may win a pixel; inside the
rectangle nothing is left to tie. An opening with its foot on the floor has no line of wall between
the floor and the picture, and the surface's rim below is behind the floor.

**A wall a little off the plane.** A wall half a millimetre from its opening is still cut, but the eye
sees it and the surface in different places: at a shallow angle the ray through a point of the wall
meets the plane well past it. The rectangle is therefore tested where that ray meets the plane
(`SeenOnPlane`), which is where the surface covers the pixel. Tested at the wall's own point, the clear
colour showed along the rim from about a metre away, and more the nearer the eye (`linked_rim_proud`
and `linked_rim_sunk`, half a metre away at 5 degrees). A wall further off than the cut's half
thickness, a millimetre plus rounding, is drawn whole and ties with nothing.

**Rounding.** The wall's positions come from its corners, the cut from the opening's frame and
the surface from the opening's corners, each rounded to a float. `PositionRoundingMetres` is:

- what it measures: the farthest coordinate of the opening from the world's origin, taken as at least
  200 m so the wall's own corners (up to 200 m from the origin) are covered;
- how big: eight float spacings (`kMarginInFloatSpacings`, `StoredNumberSpacing`) at that coordinate,
  0.12 mm at 200 m, 1 mm at 2 km, 2 mm at 4 km;
- why: a position is rounded at each of the three steps, and the margin is what they can differ by
  with room to spare
  (`OpeningCut.CutsAllTheWallInsideAnOpeningAndNoneAtTheEdgeOfItsSurface`).

**Who agrees.** The forward colour with its material shaders, the debug views and the outline
mask make the same cut in the same place, in every record and so at every depth. Kyusu's viewports draw
no linked views, so they cut nothing and show every wall whole.
Shadows do not: a wall with an opening on it casts the shadow of a whole wall.

**The limit.** A view block holds sixteen cuts (`kMaxOpeningCuts`). Openings with a view behind them
come first and always fit (`kMaxLinkedViews` is eight). A flat opening past the sixteenth is closed
for that frame: its surface is not drawn and its wall stays whole, counted in
`linked_openings_closed_count` and logged once when a run of such frames starts and once when it
ends (`LinkedViewExtraction.OpeningsPastTheCutsOfAViewAreClosedCountedAndLoggedOnceAtEachEnd`).

If the drawn-in-part pipelines cannot be built, walls are drawn whole and tie with the surfaces on them; the
forward pass logs that once.

## What a view draws

A view's queue and lights hold what its partitions store and what stands in
their zones from another zone's storage (step 2 above); particles are drawn by
position, not partition. A displaced entity draws without baked lighting, since
it has moved, and casts no shadow while the zone storing it is outside the
visible set (`docs/deferred.md`, "Shadows of displaced entities").

A mesh reaching through an opening is drawn as two clipped halves, from one table
built before any view extracts: the view of the far zone draws the half carried
through the link, the view of the near zone the half still there, and neither draws
the whole mesh ([straddling-meshes.md](straddling-meshes.md)). Any active link makes
the clipped pipelines ready, before a half appears in any view.

`LinkedViewRenderFeature` (Offscreen, after shadow and pose) clears the target's
scissor to the scene clear (`kSceneClear`) and records, inside the scissor, every content
feature's `RecordView` for the view's record, in that order: the sky (from
the untilted projection, since the sky reads only directions), the mesh
particles, the flat surfaces of the apertures it meets, the opaque and then the blended
meshes through the main view's forward pass, then the particles. Nothing in it can sample the
view's depth, so a fluid's surface seen through a link is as dark as deep fluid and has no foam. The forward
pass overwrites its stats per draw, so the content features add them up per
view. One GPU scope, `LinkedViews`, brackets all the views; it is recorded only
when a view draws. A view samples the targets of the views seen in it, so
`LinkedViewDrawPlan::Declare` declares the drawn views deepest first: each view
produces a dependency point (`linked_view_<slot>`) and depends on the drawn views
seen in it, and the frame composition orders the recording and the barriers. A
view is drawn only when the view it is seen in is drawn
(`LinkedViewOutcome::ParentNotDrawn` otherwise), so a target a view samples always
holds this frame's image, and no view waits on one that was not declared
(`LinkedViewDrawPlan.ViewsRecordAfterTheViewsSeenInThemAndOnlyInsideAViewThatDraws`).

## Limits

Recorded in [`constraints.md`](constraints.md#linked-views) with their counters.

| Limit | Default | Set by | Past it |
|---|---|---|---|
| Linked views per frame, every depth together | 4, at most `kMaxLinkedViews` (8) | `render.linked_views.max`, live | the lowest ranked requests draw flat in the view they are seen in; counted as dropped |
| View depth | 4, 1..`kMaxLinkedViewDepth` (8) | `render.linked_views.max_depth`, live | deeper apertures draw flat; counted in `linked_views_depth_limited_count` |
| Nested projected area | 0.001 | `render.linked_views.nested_min_area`, live | below it, past the first level, drawn flat; counted in `linked_views_below_area_count` |
| Target scale | 1.0 | `render.linked_views.scale`, live | clamped to 0.25..1; each side to 16..4096 |
| Target bytes | extent x (8 + depth texel) per view drawn | derived | a view whose target cannot be made draws flat; counted |
| Projected area | 0 | `render.linked_views.min_area`, live | below it, no request: drawn flat; counted in `linked_views_below_area_count` |
| Openings cut out of walls, per view | 16 | `kMaxOpeningCuts`, fixed | a flat opening past it is closed: no surface, its wall whole; counted in `linked_openings_closed_count`, logged |
| Surfaces per record | the apertures the view draws; the World pool's floor holds `kMaxOpeningCuts` of them (401 KiB with the instances) | `graphics.scratchWorldFloorBytes` (`EngineGraphicsConfig::ScratchWorldFloorBytes`) | one that cannot be given scratch or a pipeline leaves a hole; counted in `linked_surfaces_missing_count`, logged once at each end of a run of such frames |
| Main view-uniform floor | 64 KiB, the main view's block and three linked views' | `graphics.scratchViewFloorBytes` | a linked view that would leave any of the main view's known scratch unservable sheds its optional work, then is dropped and counted |

`render.linked_views.max_depth 1` chooses exactly the views the one-hop selection
chose at the same `render.linked_views.max`; it does not restore the old cost by
itself, because the default `max` rose from 2 to 4. A game with links that kept the
defaults now draws up to four views, nested or not, and its worst-case target memory
doubles (about 63 MiB to 127 MiB at 1920x1080, 253 MiB to 506 MiB at 3840x2160, with a
64-bit depth); setting `max 2` and `max_depth 1` gives the previous selection and
target memory.

Linked views record before the main view, so `LinkedViewDrawPlan::Decide` takes
each in the order chosen and admits it against the room the slice still has
(`ScratchRoom`: each pool's unused floor, and the shared space counted once)
beside what the main view cannot be drawn without (its view uniforms, instance stream
and surfaces) and everything the views drawn before it take. The main view's particles and
decals count only against another view's: a view gives up its own for them, but a view is never
dropped for them, so a room covered in decals loses decals and not a link
(`LinkedViewScratch.DecalsPastTheSliceCostNoView`). The surfaces a view draws are part of what it cannot be drawn without, since the walls
they lie on are cut away (`LinkedViewScratch.AViewsSurfacesAreNotAmongWhatItCanBeDrawnWithout`).
A view inside one that is dropped is dropped without reserving anything: it
could not be shown. A view whose scratch fits then asks for its target, and only a
view that gets one reserves its scratch: a view without a target holds no room
from the views after it, and neither do the views inside it
(`LinkedViewScratch.AViewWithoutATargetReservesNoScratchForItselfOrTheViewsInsideIt`).
No target is asked for a view the scratch cannot carry. Each view's need includes the
worst-case padding the ring puts before its uniform block (the uniform alignment
less the stream alignment), which it charges to the block's pool. A view that fits only
without its optional work (particles, mesh particles, decals) draws
without them, counted in `particles_dropped_from_linked_views_count` and `decals_dropped_count`; one that
does not fit at all is dropped. The main view's outlines and debug lines are not
reserved: they are small and have no count at admission time. Dropping logs a warning when it
starts, splitting the frame's drops into those past the cap, those without a target, those
without frame scratch and those inside a view not drawn, and a line when it stops, and counts between
(`LinkedViewFrame::FinishRecording`). Ends drawn flat because their far side is waiting or not
visible, their direction refuses the traveller, they are under an area floor, or they are past
the depth limit are not drops: they are the image asked for, counted and not logged.

## Cost

With no resolved link and no waiting end, each frame costs: one resource lookup
and an emptiness check in `DefaultRenderPipeline::ExtractLinkedViews`, which reads no
cvar and no cache until a link exists; a CPU scope timer; `LinkedViewFrame`'s
begin and finish (fixed arrays, a drop period closed); the offscreen feature
quieting eight empty target slots; and the composite's emptiness check. Only the
main record is reset, and shadows take the direct path. No view, linked record, target, scratch
block, pass or allocation follows (`LinkedViewFeatures.WithNoLinksNothingIsExtractedRecordedOrAllocated`,
`TheWrapperBuildsNoInputsForAWorldWithNoLinks`).
Particle detail builds the main viewer as before and looks up the resolved
links. Measured against the build before nesting, frame time is inside the
run-to-run spread and the `Extract/LinkedViews` scope is about 0.1 microseconds
(`docs/plans/evidence/spatial-portals/nested-view-cost/README.md`).

A wall cut at an opening is drawn by a shader that can discard, so it loses early depth
rejection. The cut is asked of a mesh's bounds, and cooked brushes are merged by material, so most
of a room's few draws touch an opening in it: 2 to 4 of the 4 to 7 draws of the main view in
`portal_demo`, and 2 to 6 of 4 to 11 in `momentum`. What that costs in time is not measured. Marking walks each queue once and costs one
bounds test per queued item per opening the view shows, so openings times items, and only in a
frame with an active link; the items it touched are kept in storage the queue retains, and each cut
queue is sorted once after all the openings, not once per opening.

With links, selection is linear in active link ends for the main eye and again
for each view taken (at most `kMaxLinkedViews` times), and each drawn view costs a
culled extraction of its far zone and the persistent partition, a pass over the
displaced entities (at most `kMaxDisplacedEntities`, none in a world without
them, which holds no resource) for its queue and again for its lights, a light
selection, a particle extraction, and the forward draws of what it sees inside
its scissor. Its extraction is culled to the scissor and its clear covers only
the scissor, so a view's cost follows how much of the screen it covers. Nothing
is proportional to total resident content.

## Counters

`RenderStats`: `linked_openings_closed_count`, `linked_surfaces_missing_count`, `linked_views_requested_count`, `_drawn_count`,
`_dropped_count`, `_depth_limited_count`, `_below_area_count`,
`linked_view_target_pixels_count`, `_drawn_pixels_count` (the scissor pixels the
drawn views cover, the work they cost), `_target_bytes`,
`_targets_resident_count`, `_queue_items_count`, `_draw_calls_count`,
`_composite_draws_count`, `_fallback_draws_count`, and
`particles_dropped_from_linked_views_count`. CPU scope `Extract/LinkedViews`, GPU
scope `LinkedViews`. With profiling off nothing is recorded.

## Particle detail

`ParticleEnvironment::Viewers` holds the cameras the frame may draw particles
for. `ParticleSystem` builds it from the presented camera and the camera of every
request `LinkedViewSelection::Select` makes, nested ones included, with the
render's cvars (`ReadLinkedViewSettings`) and the largest budget
(`kMaxLinkedViews`), so an instance only a link can see is not paused, and one
near any view emits its whole rate (`AppendLinkedViewers`,
`LinkedViewParticleViewers.AFacingPairHasAViewerAtEveryLevelTheRendererMayDraw`).
It is the planner the render uses with the same settings, but without the render's
memory of last frame's views. A view the render draws has its viewer when the view it
is seen in is the main view or one of the eight views this plan takes. Only a view
the render takes for the margin it gives last frame's views (`kHeldViewAreaMargin`),
past those eight, can break that: the views seen inside it may have no viewer, and
for that frame their effects are treated as unseen. The viewers are not capped;
their number is bounded by the links, as [`constraints.md`](constraints.md#linked-views) states.

## Golden figures

The `linked_*` golden images (`test/render_golden/GoldenImageTests.cpp`) are drawn in
`levels/golden_linked_views`, placed by `render_host.link`. The camera at (0, 3, 10)
looks down -Z across room A (gray floor, a blue cube at its left) to a gray wall at
z 4..4.2 with an opening x -1.5..1.5, y 0.8..3.2. Room B, at x 32..48, has a blue floor,
a gray back wall at z -6, a tall red pillar at x 38.9 z 1.3, a low green block at
x 40.8..42 z 2..3, a green beam at x 39.6..40.4 y 0.9..1.3 running z 4..8, a red cube at
(40, 2.2, 9), and a shadowed light at (41.5, 3.5, 3.5). The far end for most figures
stands at (40, 2, 6) looking -Z, so the carried eye is at (40, 3, 11.8): the beam
crosses its exit plane and the red cube lies between the carried eye and that plane.
Behind the wall a thin red plate (x 4.4..5.0, y 1.0..1.6, z 3.99..3.995) stands a
centimetre in front of the wall's back face, out of the golden camera's sight. The
`flush` figure sets an end flat on that back face at (3.75, 2, 4), facing -Z, with solid
wall behind it, joined to the usual far end; its figures place the camera with
`render_host.camera.pose`. Each entry says what the image shows and what it would show
if the figure's claim were broken.

- `linked_head_on`: The opening shows room B: blue floor, the red pillar a little left
  of centre, the green block low right, the back wall above, the beam's front half at
  the bottom ending at the plane. A wrong mapping shows the wall or room A's gray floor;
  a mirrored one swaps pillar and block; a misaligned one shears room B against the
  opening's edges; a wrong scale changes the pillar's height against the opening; a
  missing clip fills the centre with the red cube.
- `linked_oblique`: A free-standing end left of the opening, turned 40 degrees from head
  on and seen from the camera about 77 degrees off its normal, so the aperture is a
  steep, narrow parallelogram: the mapping turns the carried eye 40 degrees, so room B
  is seen looking toward its -X side, the back wall slanting across. Without the turn
  the framing is head_on's; with the wrong sign it looks toward +X, where room B's floor
  runs out to sky.
- `linked_grazing`: Right of the opening, turned 115 degrees from head on and seen about
  80 degrees off its normal, ten degrees from edge-on: oblique mirrored, room B's floor
  running out to sky toward -X with the beam across the foot. A projection that fails
  near the plane shows noise or the clear colour; a dropped view shows the flat surface.
- `linked_one_pixel`: Eight millimetres across on the wall above the opening, under a
  pixel: it covers no pixel centre, so the image is the scene without it. A zero-area
  scissor that still draws shows room B as a speck or patch elsewhere.
- `linked_full_screen`: Forty centimetres from the camera and larger than the view: the
  whole frame is room B from just behind its far end, pillar and block large. A near
  plane that cuts the surface shows room A's wall in a band; a wrong near volume rank or
  a failed oblique push shows clipped or missing geometry at the bottom.
- `linked_exit_plane`: The far end moved back to z 9.602, 2 mm in front of the red
  cube's front face at 9.6: the cube lies wholly behind the plane, which is what the
  view shows, so it fills the opening's centre. A clip forward of the plane (the head_on
  plane at z 6, or the near end's) cuts the cube open or away and shows room B through
  it. A missing clip changes nothing here, since nothing lies between the carried eye
  and the plane; head_on is where the cube is clipped away.
- `linked_through_link`: head_on at `render.linked_views.max_depth 1`, plus a second
  link whose end stands in room B left of the pillar, at x 37, facing the carried eye:
  a flat dark square there. A view drawn through it, a depth limit not applied, would
  show what its carried eye sees, clear colour and the floor's edge; a missing flat
  surface shows the back wall.
- `linked_nested`: linked_through_link at `render.linked_views.max_depth 2`: the square
  left of the pillar now shows its far side, a view two links deep from (3, 1.7, 8.8)
  looking past the end at (0, 0.3, -6): clear colour with a thin dark strip across it, the
  unlit end of room A's floor from the exit plane at z -6 to its edge at z -8, nearly
  edge-on. Everything else is head_on. The flat dark square means the nested view was not
  drawn; room A's wall or room B's back wall inside the square means the nested camera was
  carried through the wrong mapping or not twice.
- `linked_corridor`: The `corridor` figure, the opening's end joined to an end at
  (0, 2, 11) facing it, 6.8 m apart with the camera between, at `max 4`, `max_depth 4`:
  the opening shows room A again from 6.8 m farther back, its wall and opening smaller and
  nearer the eye's level, inside it the same again, four levels in all, the fifth a small flat
  dark rectangle. Each level's edges are as sharp as the first's. Fewer levels means a
  view was dropped or a depth limit misapplied; a level shifted against the one around it
  means its camera was not carried from the view it is seen in; a level cleared to the
  scene colour outside its aperture shows a render area wider than the scissor.
- `linked_corridor_budget_1`: The same at `max 1`: the first level only, its opening
  the flat dark rectangle. A second level means the budget does not count nested views.
- `linked_corridor_half_scale`: linked_corridor at `render.linked_views.scale 0.5`:
  every level equally softer, none smaller or offset. A level at a different softness
  means depth changed a view's resolution; one at half size in a corner means a nested
  target is not stretched back over the screen.
- `linked_particles`: The particle figure emitted in room B between the pillar and the
  block, seen only through the link. Particles drawn with the main camera land far from
  the opening or not at all; unsorted for the carried camera, the puffs overlap in the
  wrong order.
- `linked_particles_through`: head_on, with a burst of orange sparks fired from 0.8 m
  in front of the opening straight into it, slowed to rest by drag half a metre to a
  metre past room B's end (`docs/particles/runtime.md`, "Through a link"): the sparks
  float just behind the opening's plane, over room B, and none in room A. Sparks not
  carried through the link come to rest behind the wall in room A's space, where the
  surface hides them, so the opening is head_on's; carried without the mapping's turn
  they rest away from room B's end, out of the opening's frame.
- `linked_far_shadow`: The far end raised and pitched down 35 degrees over room B: the
  floor, the pillar and its shadow from room B's light. Only the linked view asks for
  that light's shadow; if its grant did not reach the view's lights the shadow is
  missing, and with another light's slot it falls the wrong way.
- `linked_light_through`: head_on with the link set to carry live light
  ([linked-lights.md](linked-lights.md)). Room A's light at (0, 4.5, 7.5) stands 3.3 m
  in front of the opening, so its image stands 3.3 m behind the far end and lights, through
  that end's rectangle only, a widening patch of room B's floor from z 5.3 back to about
  z -2, the green block, the beam's top and the foot of the pillar. Room B's light, which casts
  shadows, lights a patch of room A's floor the same way, with the beam's shadow in it left of
  centre. The rest of room A is head_on's.
  An opening identical to linked_head_on means the link's choice never reached the
  extraction or the shader; light on room B's back wall or outside the patch's straight
  edges means the aperture test is not applied.
- `linked_light_shadows`: The far floor from inside room B, at (45, 3.5, 5), with the level's own
  lights off and one shadow-casting light at (0, 4.5, 7.5) in room A, carried through head_on's link.
  A post stands between the light and the opening, and a blue crate on room B's floor at x 40.75, z 4.4.
  In the lit patch a wide dark band, the post's shadow, runs from the patch's near edge past the green
  block, and shorter shadows run from the crate, the beam and the block. The band missing means the casters of the
  light's room are not carried; the others, that the lit room's are not drawn; no patch at
  all means a wall shadowed its own opening. The beam's long side is turned from the light and
  evenly dark: slanting bright stripes on it mean the fade at the light's horizon is gone. The
  dots down the crate's left edge are its checks, seen nearly edge on.
- `linked_light_blocked`: The same with, in place of the post and the crate, a wall between the light and
  all of the opening but a strip at its right: a lit band across the block and the floor on its near
  side, and beam, pillar and the rest of the floor dark. The patch of linked_light_shadows there
  is the light leaking through the wall.
- `linked_light_flush`: The flush end on the solid wall, carrying light, from (4.9, 3.1, 0.2) in front
  of it, with one light at (3.75, 3.6, 1.6) and a post before the opening: room B's
  floor, beam, block and pillar are lit but for the post's shadow, whose edge crosses the block and
  the floor in front of it. A dark room B means the solid wall the end lies on shadowed the opening.
- `linked_cap_zero`: No view to spare: the opening shows the flat surface, a uniform
  dark colour. Room B in the opening means the cap is not applied.
- `linked_half_scale`: head_on drawn into a half-size target: the same room B, softer. A
  target that is not stretched back over the screen shows room B at half size in a
  corner.
- `linked_lifecycle`: A live view rescaled, capped to nothing and back, and its link
  destroyed and placed again before the capture, which shows head_on at half scale. A
  stale target shows last scale's image misaligned; a leaked view shows the flat
  surface.
- `linked_flush_near_head_on`: The eye 5 cm in front of the flush end, looking
  through it: the near plane (0.1 m) cuts the whole rectangle, and the frame is room B
  from just behind the far end. Without depth clamp the cut shows what lies past the
  wall, room A's lit side through the hole the near plane leaves.
- `linked_flush_near_oblique`: An eye 5 cm in front at (3.4, 2.2, 3.95), turned 50
  degrees and pitched down 10: room B across the rectangle, the part nearer than the
  near plane included, and the wall's back face past its edge. Without depth clamp a wedge beside the eye shows room A
  through the cut; a wall not cut speckles the rest gray.
- `linked_flush_on_plane`: The eye exactly on the flush end's plane, at (3.75, 2, 4)
  inside its rectangle, looking through it: the whole frame is room B from its far end,
  and no wall anywhere. A surface that stays the rectangle shows nothing from there, so
  the wall's back face fills the frame gray; a screen side chosen the wrong way shows
  room A.
- `linked_flush_coplanar`: From (0, 2.4, 2.5), about 68 degrees off the end's normal and
  4 m away: the whole rectangle shows room B with straight edges against the wall, the
  red plate over its lower right. A wall not cut shows gray speckle or
  bands across the rectangle.
- `linked_flush_far`: In `levels/golden_linked_far`, whose two rooms each stand over 200 m
  from the origin: an end of 2 m by 2.6 m flat on the gray wall at x 212, joined to one flat
  on a wall at x -180. From (208.15, 1.37, -57.64), 3.9 m in front and nearly head on: the
  whole rectangle shows room B, the red pillar on its blue floor with an edge of the green
  block at the right, with straight edges against the wall. A wall not cut, or
  cut too shallow for the rounding there, covers part of it up to a ragged edge.
- `linked_flush_far_oblique`: The same from (208.83, 1.8, -60.49), 3.2 m from the wall and
  about 40 degrees off the end's normal: the whole rectangle again, the green block at its
  left. A dotted line of wall between the floor and the picture means the cut stops short of the
  rectangle's foot.
- `linked_flush_mesh_in_front`: From (6.5, 1.6, 2.8), about 56 degrees off the normal
  and 2.2 m from the plate: the plate, a centimetre in front of the plane, is drawn
  whole over room B. A cut deeper than a centimetre takes the plate's
  face away and shows room B through it.
- `linked_arch_behind_eye`: In `levels/golden_linked_arch`, whose pointed arch is a metre
  deep, with an end at the back of it whose 2 m by 3 m rectangle encloses the arch. From
  (0.3, 1.6, 0.68), 0.32 m inside and pitched up 27 degrees, so that the rectangle's foot
  is behind the eye; the surface is flat magenta. It fills the arch's pointed outline,
  stone either side. A surface given a depth bias that grows with its depth behind the eye
  draws the whole rectangle over the stone.
- `linked_straddle_flush`: The cube of the straddle figures, 0.3 m in front of the flush end on the
  solid wall, seen from the side at (0.6, 2.9, 2.6): its near half stands out of the wall and its
  lit far half continues it inside room B with no gap along the line where they meet. The wall runs whole
  round the opening. A row of clear-coloured dots along that line means the surface is drawn in
  front of its plane.
- `linked_rim_near`: A free-standing wall high over the level with nothing behind it, an opening
  20 m by 12 m on its face, turned and tilted so that its corners round, the surface flat magenta
  and no view to spare. The eye is 2.6 m before the opening's near edge and 0.41 m off the wall: a
  magenta band with the dark wall either side. Any pixel along its edges that is neither, the gray
  of the sky, is a gap between the cut and the surface: with the surface no larger than the opening
  there are five.
- `linked_rim_far`: The same wall from 100 m, ten degrees from edge-on: a magenta sliver in the dark
  wall, and no gray pixel at its edges.
- `linked_rim_far_out`: An opening of 4 m by 3 m on a turned and tilted wall 2 km from the origin,
  from 2.2 m off the wall: one unbroken magenta shape with straight edges. Stripes of wall in it
  mean the cut is shallower than the positions round there; gray dots along its edges, that it
  reaches past the surface (270 with the surface no larger than the opening).
- `linked_rim_proud`: The same wall as `linked_rim_near` (the figure `free_wall_proud`), its face
  half a millimetre in front of the opening's plane, seen at five degrees from 3 m, the surface flat
  magenta: a magenta band with the dark wall either side. A gray pixel along its far edge is a gap the
  cut leaves where the eye's ray meets the plane beside the wall's own pixel.
- `linked_rim_sunk`: The same with the face half a millimetre behind the plane (`free_wall_sunk`), seen
  from the other side so that it is the near edge that matters.

- `linked_own_body_head_on`: linked_straddle_head_on with the cube excluded from the
  camera, as a first-person camera excludes its own body: head_on with no cube on either
  side of the opening, only its shadow on the beam's front. A blue cube filling the
  opening means its far half was drawn in the image its eye stands in.
- `linked_own_body_exit_in_sight`: The same cube and opening, the far end standing free in
  room A at (3.4, 2, 5.5) facing the camera. No cube in the opening, which shows room A's
  floor behind the camera and clear colour; the far end, at the right, shows the same
  with a whole cube half way out of it. Its left face changes from dark to lit at the
  end's plane: behind the plane it is the cube where it stands, facing away from room A's
  light. No cube there means every image of the body was hidden; half a cube means one was.

The `linked_oblique`, `linked_grazing` and `linked_through_link` references moved
when the recess box behind the aperture was removed. The first two lose the strip
where the box's side faces drew the far side over the opening's reveal;
`linked_through_link` moves one column at the flat surface's edge.

The references were drawn before lights shone through links
([linked-lights.md](linked-lights.md)). A link carries live light only when set to, and
only the `light_*` figures set it, so every other figure draws no light image and is
unchanged. Each room's light stands in front of its end of the link in most figures: set
on any of them, the far room would gain a patch of light in front of the opening only,
sharp at the opening's outline, and unshadowed by room A, whose light casts none; room A
would gain one from room B's light, which does cast shadows.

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
Player Start, so the fps template starts its pawn at its default position,
(0, 2, 0), and the render host, which registers no template components, loads
the world too.
`PortalDemoWorld.*` (level cook tests) checks that the links validate and stay
upright, that a character walking into every aperture against the demo's brushes
crosses and walks out of the far end, that both resolve Active, and what each
still's pose sees. `FpsPortalDemo.*` (template
tests) walks the fps pawn through the real module and input path into each
aperture from across its width, straight, angled, diagonally and jumping, and on
out of the exit.

Cook (from the repository root, after building):

```sh
R=$PWD/templates/fps/assets
SENCHA_COOK_WORLD=$R/portal_demo.sworld SENCHA_COOK_ROOT=$R build/test/level_cook_tests --gtest_filter=CookWorld.Generate
SENCHA_COOK_LEVEL=$R/prefabs/player_pawn.sscene,$R/prefabs/bolt.sscene SENCHA_COOK_ROOT=$R build/test/level_cook_tests --gtest_filter=CookLevel.Generate
```

Play (the dev build writes the template's module to `templates/fps/build/game.so`):

```sh
build/app/app --game templates/fps/build/game.so --content-root templates/fps/assets +world portal_demo
```

Stills, through the render host and `render_host.camera.pose` (`x,y,z,yaw,pitch`,
yaw about up from -Z), each written to `/tmp`:

```sh
still() { SENCHA_PRESENT_MODE=IMMEDIATE build/app/app --settings none \
    --game build/test/fixtures/render_host/game.so --content-root templates/fps/assets \
    +world portal_demo +set render_host.camera.pose "$1" \
    +render.screenshot "/tmp/portal_demo_$2.png" 150 +set app.exit_after_frames 300; }
still 0,1.7,-2,0,0 a_arch       # (a) facing the arch: the room through it
still 6,1.7,-8,90,0 b_side      # (b) beside the arch, along its thickness: a thin frame
still 0,1.7,-14.5,180,0 c_back  # (c) behind the arch: courtyard only
still 11,1.7,-1,0,0 d_turn      # (d) facing the turning arch: the hall, heading east
still 200,1.7,2,180,0 e_inside  # (e) in the room after crossing, looking back: the courtyard
```
