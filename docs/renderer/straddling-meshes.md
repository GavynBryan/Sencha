# Straddling meshes

A mesh reaching through an opening it stands in front of is drawn as two halves:
the near half where the mesh is, keeping only what lies in front of the aperture it
reaches into, and the far half carried through the link's mapping, keeping only
what lies in front of the far aperture. No view draws the whole mesh while it
straddles, so a character half way through a portal does not poke out of the wall
behind it or vanish at the plane. Links, their frames and their mappings are in
[`docs/zone/links.md`](../zone/links.md); the views through them are in
[linked-views.md](linked-views.md).

## The table

`StraddlingMeshTable` (`render/extract/StraddlingMeshes.h`) is built once a frame by
`DefaultRenderPipeline::ExtractRender`, inside `CpuScope::Extraction` and before
any view extracts ([frame.md](frame.md#extract)). It does not change after that:
the main view, every linked view and the shadow caster gather read the same entries.
It is geometric and names no kind of entity: a character, a bolt, a crate and anything else
whose root carries `WorldTransformHistory` straddle by the same test.

With no active link `Build` clears the table and returns: one resource lookup
(`ActiveLinksOf`) and an emptiness check. With links it runs four steps.

1. **Ends.** Each end of each active link a mesh may be drawn through (see
   [Admission](#admission)). None, and the table stays empty.
2. **Roots near an opening.** A cached query over roots carrying
   `WorldTransformHistory` (entities without `Parent`), walked only in the visible
   partitions holding an end plus the persistent partition, less the roots
   `DisplacedEntities` records as standing in a zone outside them (what stands
   elsewhere has its position in that zone's space), and plus the roots it records
   as standing in one of those partitions while stored in another
   ([`docs/zone/membership.md`](../zone/membership.md#standing-in-another-zone)),
   each tested once. A root qualifies for an end when the point it crosses by, as
   presented, lies in front of the aperture's plane, no farther than
   `kStraddlingRootReach` from it, and inside the rectangle grown by that reach
   (`PointInFrontWithinApertureReach`). That point is the root's origin, or for a
   physics body near an opening its centre of mass (`CrossingPoints`, `zone/`): a car
   crosses with its origin still behind the exit, and its trailing half would
   vanish until the origin came out.
   Level geometry carries no history and is never walked.
3. **Groups.** Each near root's descendants come from the transform propagation
   order (`PropagationOrderCache::AppendDescendantsOfRoot`), so children and
   attachments (`PresentedWith`) go with their root, in whatever partition they are
   stored. The work is proportional to the near roots' own descendants: parented
   entities elsewhere in the World are not visited.
4. **Classification.** Each member with a visible static or skinned mesh is tested
   against its root's ends, first match wins: its local bounds, placed at the
   presented pose, reach through the aperture (`PlacedBoxReachesThroughAperture`).
   That is the box's section by the plane meeting the rectangle, or, for a box
   wholly behind the plane, its shadow along the normal meeting it. A box reaching
   past the plane beside the rectangle does not straddle: it is in the wall.

Each entry carries the entity, the partition storing it, the link, the near side,
the pose and the pose carried through the link, both planes, and the key scope of
the far half.

### Admission

An end admits a root when it shows the way through (`ShowsWayThrough`: travellers
may enter there and the far zone is drawn), or when the root came out of the link
at that end (`RecentLinkExits`, [`docs/zone/links.md`](../zone/links.md#recent-exits)).
The second is how a one-way link draws its traveller: at the exit, which lets no
one in, the traveller's back half is still in the link as it steps out.
`ShowsWayThroughTo` is the one answer.

### Bounds

The test uses the mesh's local bounds. A static mesh's are exact. A skinned mesh
answers with its rest-pose bounds, since the posed bounds are computed on the GPU;
a limb posed far outside the rest box is not seen to reach through
(`docs/deferred.md`, "Posed bounds for straddling skinned meshes").

## Where each half draws

Each view that holds the near partition (the zone of the end reached into) draws
the near half; each view that holds the far partition draws the far half. The main
view standing on the near side draws the near half; the linked view through the
link draws the far half; a main view whose visible set holds both zones draws both.
Camera exclusion is decided for each half by itself ([below](#what-a-camera-excludes)).

The ordinary walks skip an entry: `StraddlingMeshTable::WithholdFrom` marks it
withheld in the view's `DisplacedInView` before the walk, with the pattern a
displaced entity uses (`docs/zone/membership.md`, "Standing in another zone").
Straddling halves are emitted after the ordinary walk.

The near half keeps the baked lighting of the zone storing it. The far half has
none, since that lighting belongs to another place: it samples probes, as any
moved object does.

Shadow casters follow the same table. The near half casts under the entity's own
`RenderEntityKey`, the far half under `{ kCarriedHalfCasterScope, Entity }`. An
entity straddles at most one link a frame (the table keeps the first end it reaches
through), so the scope only has to tell its two halves apart and names no link. Each
half is a distinct caster and is clipped like its draw.

A skinned mesh is posed once. Both halves share one `PoseRegistration`, so the
second half reuses the slot the first registered, and pose instances keep scope 0.

## What a camera excludes

An excluded entity has two images: itself where it stands, whole or as its near half,
and the half carried through a link. An eye stands somewhere too: with its camera, or
past the links it was carried or looks through. A camera skips the excluded entity only
in the image on the eye's own side, the one whose inside it would otherwise see
(`CameraRenderData::Excludes`).

`EntityImage` (`render/extract/EntityImage.h`) names both with one value:
`WhereItStands()`, `CarriedOutOf(link, side)` for the half a link carried out of that
side, or `None()`. Two images are equal only when they name the same kind, link and
side; nothing is packed, so every link id is distinct. `StraddlingMesh::Carried` is a
far half's image and `CameraRenderData::ExcludedImage` the eye's:

| Eye | `ExcludedImage` |
|---|---|
| The main view, with its camera | `WhereItStands()` |
| The main view, carried through a link by its presented offset | that link, out of the side it came out of |
| A linked view of an eye standing with its camera | the link it looks through, out of the far side |
| A linked view back in through the end the eye was carried out of | `WhereItStands()` |
| A linked view of a carried eye through any other end | `None()`: a half is carried through one link, so nothing of the body is there |

`ImageSeenThrough` is the step from a view to the one through an aperture. So, for a
first-person player and a camera excluding their body:

- walking into an aperture, neither the near half nor the half past the aperture
  appears in front of the eye, in the main view or in the aperture;
- the same aperture still shows their whole body where it stands in sight of the far end;
- an exit in sight of the main view shows their far half coming out of it.

A camera that excludes nothing, such as a third-person one, draws every image.

## Clip plane

A half carries `std::optional<Plane> ClipPlane` through `MeshDrawInstance`,
`RenderQueueItem`, `ShadowCasterItem` and `ShadowCasterState`. The world matrix of
a mesh instance is affine, so its bottom row is always `(0, 0, 0, 1)`; a clipped
instance writes its plane's `(Normal, D)` there instead
(`InstanceWorldWithClipPlane`, `graphics/vulkan/MeshClip.h`). The instance stream
keeps its size and layout, and an unclipped draw writes what it always wrote: the
function is inline, and its unclipped path is a test and a copy, since every draw of
every game passes through it. The clipped shader variants rebuild the affine matrix
from the top three rows and read the plane from the fourth (`mesh_instance.glsli`). A
vertex keeps `Dot(Normal, position) + D >= 0`.

The clipped bit sits in the opaque sort key (bit 52, taking one bit from the
material field), and run merging compares clippedness, so a clipped item never
merges into an unclipped run. Clipped items merge with each other: the plane is
per instance.

The drawn-in-part variant is the clipped variant, and it also cuts a link's opening out of the wall it lies on
([linked-views.md](linked-views.md#the-wall-an-opening-lies-on)). An item is drawn in part when it has a
plane or an opening to be cut at (`RenderQueueItem::IsDrawnInPart`), one or the other. An item with only
an opening writes the affine bottom row, whose plane `(0, 0, 0, 1)` keeps every vertex, and a half's mask of
openings is zero. Items cut at different openings do not merge.

A half cut by clip distance shares the variant that discards, so it loses early depth rejection
as an item cut at an opening does, though the rasterizer alone would drop what lies behind its plane.

## Clip method

The device decides, once, how a clipped variant drops what lies behind its plane:

| Method | When | What the variant does |
|---|---|---|
| `ClipDistance` | the device has `shaderClipDistance`, requested as an optional feature through `VulkanBootstrapPolicy::OptionalDeviceFeatures`, and the graphics config leaves `clipDistance` on | the vertex shader writes `gl_ClipDistance[0]`; the rasterizer clips |
| `Discard` | otherwise | the vertex shader passes the distance in location 6 and the fragment shader discards behind the plane; a clipped shadow caster loses early depth rejection, as every clipped colour draw does |

`VulkanDeviceService` logs which on device creation ("clip distances enabled" or
"not enabled"). `SENCHA_CLIP_DISTANCE=0` or `"clipDistance": false` in the
graphics config forces the discard path; the golden test
`GoldenImage.AMoverHalfwayThroughALinkIsDrawnByDiscarding` draws the head-on figure
that way. Its image differs from the clip-distance one in 7 pixels by one level: the
rasterizer interpolates across the triangles clipping makes, the discard across the
whole ones.

The same plane clips the forward colour, the outline mask and the shadow depth
pass, and the clipped vertex shaders keep the shared `invariant` position, so a
half's outline and its colour agree to the pixel. The shaders are compiled twice
from one source (`sencha_compile_shader(... VARIANT ...)`, [shaders.md](shaders.md)).

The clipped pipelines and shader modules are built before the first half is drawn,
not when it first shows: in the first frame with an active link, or with a clipped
item, whichever comes first, that a view has something to draw. Extraction says so in the data the passes read:
`RenderQueue::LinksActive` and `ShadowCasterSet::LinksActive`, set from
`StraddlingMeshTable::LinksActive`. Both the forward pass and the shadow pass then
build their clipped opaque and transparent families, so no half is the frame that
compiles pipelines (`PipelineVariantSet.h` says why that hitch is visible). Links
become active mostly at level load, where the build lands, but a zone streaming in
can activate one mid-play and that frame pays it; the build's CPU time is not
measured (it needs a device). A game with no links never builds them.

A pass's clipped modules are all or none: a build that gets some and not others
destroys what it made. A clipped family that fails to build is not retried until the
pass is torn down, and is logged once by each pass. Its halves are drawn whole, the
plane dropped from the instance and the ordinary pipeline used, and a wall is not cut, so a mesh half way
through a link shows in full in each view holding a half, poking through the wall in
the main view, instead of vanishing.

A material shader names its own fragment inputs, so the discard variant's location
6 could collide with them. Under `Discard`, a half with a material shader
falls back to the built-in shading; under `ClipDistance` it keeps its material
shader. A wall cut at an opening keeps its material shader under either: the cut is in `MeshOutput`.

## Limits and cost

| What | Value | Past it | Reported |
|---|---|---|---|
| Reach of a root | `kStraddlingRootReach`, 2.5 m from the plane and past the rectangle's edge | a root whose origin stands farther does not straddle, even if its mesh reaches through; it is drawn whole | not counted: `docs/deferred.md`, "Meshes reaching past the mover reach" |
| Recent exits | `kMaxRecentLinkExits`, 256 roots | a root coming out of a one-way end is not recorded and is drawn whole there | `RecentLinkExits::Refused`, logged once at each end of a run |
| Entries | no cap of their own: the meshes within reach of an opening that reach through it, two draws each in a view holding both zones | the halves are queue items like any other, under the frame scratch instance grant (`features-and-passes.md`, the short-grant rule) | `InstancesDropped` |

The walk is linear in the history roots stored in the partitions holding an active
end, and the groups in those roots' descendants, not in the World: parented
entities elsewhere are not visited. The lookup of a root's descendants is built by
the first frame with a root near an opening after the hierarchy changes, 35
instructions a parented entity, so a game with no active link never builds it.
Measurements are in
[`docs/plans/evidence/spatial-portals/straddling-meshes/`](../plans/evidence/spatial-portals/straddling-meshes/README.md).
A spatial index replaces the walk in `CollectRootsNearOpenings`
(`docs/deferred.md`, "Spatial index for straddling roots").

## What is not cut

- A client's mirror of an entity coming out of a one-way link has no exit record,
  so it is drawn whole at the exit (`docs/deferred.md`, "Recent exits on clients").
