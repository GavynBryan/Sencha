# World links

A world link joins two places that do not touch. It is a `WorldLink` entity in
the world scene, or in the level itself when the level has no world (see "A
level without a world"). With no endpoints it is a demand edge: the linked zone streams
in as a one-hop neighbour and nothing else happens. With two endpoints it is a
*spatial link* between two *apertures*, planar rectangles authored in zones. What
goes in at the front of one comes out at the front of the other, carried by one
rigid mapping. Designers call this a portal; engine identifiers use the
mechanism names here, because "portal" already names a navmesh polygon edge.

This document is the reference for what exists. The execution plan for the work
still to come (replicated traversal, bodies, dynamic light) is
`docs/plans/spatial-portals/`.

## Authored data

| Data | Where | Meaning |
|---|---|---|
| `LinkAperture { Vec2d HalfExtents }` | `zone/WorldConnectionComponents.h`, chunk `LAPT` | One end. The entity's transform is the frame. Default half extents 1 x 2 m. Placeable from the Entity tool. |
| `WorldLink::EndpointA`, `EndpointB` | same header, chunk `WLNK` | `PersistableRef`s to the two apertures. Both set: spatial. Neither: demand-only. One: invalid. |
| `WorldLink::ZoneA`, `ZoneB` | same | For a spatial link, the zones holding the apertures. They must agree. A same-zone link names one zone twice. |
| `WorldLink::Directions` | same | `DockDirectionAToB` lets a traveller enter A and leave B; `BToA` the reverse. |
| `WorldLink::CarriesLiveLight` | same | Live point and spot lights shine through the link ([Seen through](#seen-through)). Off by default and in a scene written before it existed. Baked light ignores it. |
| `WorldLink::MinimumExitRise` | same | How high, in metres, a character rises at least out of an end that lies in a floor ([Crossing upright](#crossing-upright)). 1 by default and in a scene written before it existed; below half the character's height plus 5 cm it warns, and 0 gives no help. |
| `WorldLink::Gravity` | same | Whether the gravity of a character or a projectile goes through the link with it: `preserved` leaves which way is down for it as it was, `carried` turns that with the doorway ([Carrying gravity](#carrying-gravity)). Preserved by default and in a scene written before it existed. |

An aperture holds nothing else: no partner, link id, matrix, zone, target, body
or state. Endpoint references are persistent entity ids, which are unique across
a world, so a reference needs no zone qualifier. A scene never holds the live
`EntityId` half of a reference. A `WLNK` chunk written before endpoints existed
reads as a demand-only link.

## Frame convention

- The origin is the aperture's world position.
- The front normal is the entity's forward (-Z local). Right is +X, up is +Y.
- The front has positive signed distance.
- A traveller enters through the front of one aperture and leaves through the
  front of the other. The mapping from A to B therefore includes a half turn
  about the aperture's up axis: entering A's front, your right becomes your left
  relative to B's axes, and up stays up.
- A valid aperture has a finite position and rotation, a rotation that
  normalizes, unit scale (`IsRigidMapping`, `math/geometry/3d/RigidMapping.h`),
  and finite positive half extents.
- A link is *upright* when its mapping turns world up onto world up within
  `ApertureTolerance::Upright`. Any valid link carries everything, characters
  included ("Crossing upright" below). Only a navigating agent needs an upright
  one, because its route is planned over floors as they lie.

`ApertureMapping(entry, exit)` returns a unit-scale `Transform3f`. Apply it to a
point with `TransformPoint`. Apply it to a direction, a linear velocity or an
angular velocity with `Rotation.RotateVector`; under a proper rotation an angular
velocity turns like any vector. Apply it to an orientation by composing
`Rotation * orientation`.

## Geometry kernel

`math/geometry/3d/ApertureFrame.h` holds pure functions over explicit values.
They touch no ECS, renderer, physics or cvar.

| Function | Answers |
|---|---|
| `CheckApertureFrame`, `MakeApertureFrame` | whether a transform and extents make a valid frame, and the frame |
| `IsValidApertureFrame` | whether a stored frame (a manifest's) is orthonormal with positive extents |
| `ApertureExtentsMatch` | whether two apertures are the same size within `MatchingExtents` |
| `ApertureSignedDistance`, `ClassifyApertureSide` | which side of the plane a point is on |
| `ApertureStandOff`, `ApertureReadBackError` | how far in front of the plane a point must be put to read back as in front ([Far from the world's origin](#far-from-the-worlds-origin)) |
| `ApertureCoordinates`, `InsideApertureRectangle` | where a point falls in the rectangle, with an explicit edge tolerance |
| `SphereSupportInterval`, `CapsuleSupportInterval` | the nearest and farthest signed distance a shape reaches |
| `CrossAperture` | where a segment passes through the rectangle, and which way |
| `CrossApertureFromFront` | the same, keeping only a crossing from front to back |
| `ApertureMapping` | the rigid transform between two frames; `KeepsWorldUp(mapping.Rotation)` (`math/geometry/3d/RigidMapping.h`) says whether it keeps up |

The plane belongs to the front for crossings. A segment that ends on the plane
has not crossed, and one that starts on it and goes behind crosses at fraction
zero, so consecutive segments count each crossing exactly once.

Tolerances are named, one per purpose, in `ApertureTolerance`: `PlaneSide`,
`RectangleEdge`, `TransmissionInset` and `Cover` (light: how far inside the
edge it must pass, and how close to the plane geometry covers the opening),
`UnitScale` and `Upright` (the general rigid-mapping
tolerances `kRigidScaleTolerance` and `kUprightCosineTolerance` under aperture
names), `MatchingExtents`, `Orthonormal`, and for character traversal
`CapsuleFit`, `ExitSeparation`, `ClearHysteresis`, `CollisionCut`,
`CapsuleRoom` and `FacesUp`.
`CapsuleOverlapsApertureRectangle` says whether a capsule's shadow along the
normal meets the rectangle. `ApertureFacesUp` says whether an aperture lies in a
floor for something whose up is given: its normal is within 45 degrees of that
up.

Dock focus (`AdvanceZoneFocus`, `zone/DockCrossing.cpp`) measures its side and
rectangle with the same kernel functions and the same `PlaneSide` tolerance. Its
crossing rule stays its own: a focus is a frame-rate sample, so it keeps a dead
band either side of the plane, a departure-from-the-plane rule and its own
suppression distance, none of which the half-open `CrossAperture` has, and its
plane faces into the zone it enters.

`FirstApertureCrossing` (`zone/ResolvedLinks.h`) is the one search for the
earliest front-to-back crossing (`CrossApertureFromFront`) of the resolved links' apertures, over active
links and the waiting ends of links awaiting a zone, with a caller's predicate
choosing which ends count and the same tie rule for every caller.
`ContinueThroughLinks` (`zone/ResolvedLinks.h`) is the one-hop segment
continuation that traces, projectiles, cameras and particles share; it is that
search over active links. Given a segment and the resolved links, it returns the
first aperture the segment enters from the front and the remainder carried
through the mapping, with the entered side's mapping. `LinkEntry::Travel`
enters only where the link's `Directions` let a traveller in and the far zone is
in the Physics set, so what the remainder meets there exists;
`LinkEntry::Shown`, a particle's, where the `Directions` let it in and the far
zone is drawn (`ShowsWayThrough`), since a particle is only seen
(`docs/particles/runtime.md`, "Through a link"); `LinkEntry::Sight`, a camera
boom's, enters either aperture. The earliest crossing wins. A tie goes to the lower link id,
then to side A. The remainder is not tested again.

The bake keeps its own continuation (`FindLinkedRayCrossing`,
`assets/cook/LinkedLightTransport.h`) on the same `CrossApertureFromFront`
primitive. A bake ray traces against the flow of light, so the direction bit
it honours is the reverse of a traveller's; each crossing selects a
per-link occluder BVH; a further aperture stops the ray; and the cook has no
runtime `EntityId`s to build `ResolvedLink` records from.

### Far from the world's origin

Positions are stored in single precision, so two neighbouring ones lie farther
apart the farther they are from the world's origin: 0.015 mm at 200 m, 0.24 mm
at 4 km, 0.49 mm at 8 km (`PositionSpacing`, `math/PositionSpacing.h`). A point
computed to stand on an aperture's plane reads up to 1.75 of those off it once
stored, in front or behind: half a spacing on each axis, so up to 0.87 along the
normal, once for the point and once for the step that places it.
`ApertureReadBackError` rounds that up to two, taken at the farthest coordinate
the rectangle reaches: the sum of the half extents added to the origin's
coordinate bounds every coordinate on it, whatever its tilt.

What must be *in front* of a plane is therefore put `ApertureStandOff` in front
of it: the larger of `PlaneSide` and the read-back error. For a door-sized
opening it is `PlaneSide` within about 500 m of the origin, 0.5 mm at 4 km and
1 mm at 8 km. That is where a refused centre is held, where a rest of a tick
stops at a second aperture, and where a projectile is put when its tick ends so
close past an exit that its stored position reads as behind it. Read as behind a
plane, the next sweep would find no crossing from the front: it would fly on
behind the aperture, or strike the wall the aperture is set on.

The read-back error is a distance along the normal, so a bolt that reaches a
second aperture stops short of it by that error over the cosine of the angle it
arrives at off head on: the stop grows the more obliquely it arrives. That moves
such a stop by under a millimetre within 500 m too: at 300 m the error is 0.06
mm, and from about 52 degrees off it exceeds `PlaneSide`. Arriving almost edge
on, the stop reaches back past the start of the rest of the tick, the rest is
dropped, and the next tick crosses.

The renderer's `PositionRoundingMetres` (`docs/renderer/linked-views.md`) is
eight of the same spacings, taken at 200 m from the origin at least.

Everything here holds to 4 km from the origin on every axis, at any tilt and
with one end far or both, and is tested to 8 km. Against the same run at the
origin:

| | 200 m | 1 km | 4 km | 8 km |
|---|---|---|---|---|
| A character walking 4 m through at 4.5 m/s | 0.5 mm | 1.3 mm | 4 mm | 1.4 cm |
| The same at 0.6 m/s | 3 mm | 7 mm | 2 cm | 11 cm |
| Where a ray through a link hits | 0.07 mm | 0.4 mm | 1.5 mm | 2.7 mm |
| Where a swept ball through a link hits | 1 mm | 2 mm | 8 mm | 2 cm |
| Where a camera's boom or a segment lands | 0.07 mm | 0.4 mm | 1.4 mm | 2.7 mm |
| Depth of the wall round the opening | 0.02 mm | 0.1 mm | 0.35 mm | 0.64 mm |

A character's share is its own steps, each rounded, link or no link: it builds up
before it reaches the opening. Slow enough, that can make it cross a tick sooner or
later, and the exit then places it up to 6 cm from where the other tick would
have, as it does at the origin for a start 5 mm nearer. One that leaves along the
side of an exit is held back by its edge on some ticks, at the origin too, and
rounding picks which: it ends within a tick's travel of the same place. The
mapping adds two positions of the apertures' own size, so its image is off by a
few spacings at the farther end. Particles cross the same apertures as at the origin, and on
workers exactly as on one thread.

Past 8 km nothing is tested. The stand-off grows with the spacing, so which side
of a plane a thing stands on still holds, but everything in the table doubles
with the distance. The other limit is the physics engine: Jolt is built in single
precision and solves in world space, and its own documentation
(Jolt's Architecture document, "Big Worlds") calls that accurate enough within
roughly 5 km of the origin. Resting contacts, stacks and joints past that are not
promised, at a link or away from one.

## Authoring

Kyusu makes and edits a link through the one link in its link host
(`WorldDocument::LinkHostDocument`: the world scene, or a level's own document)
and the two apertures in their zones. Every edit below is one undo step, however many
documents it writes, and finds its entities by persistent id when it runs, so a
step still lands after another step's undo restored them under new handles.
The commands it is built from do the same: a placement, a delete, a duplicate
(whose copies take their identities when captured) and a cross-zone move each
find their entities by identity. The kernels are `document/LinkAuthoring.h`;
the commands are `document/commands/LinkPairCommands.h`; the sheets and views
are `authoring/LinkEditorAdapters.cpp` and `authoring/LinkArrivalDisplay.cpp`, and the face verbs are
`workspace/SelectionActions`.
Which links name an aperture is indexed by `WorldDocument::ApertureClaims`,
rebuilt with the world's validation.

### Making a link

The commands write each document directly, as the cross-zone move does, so a
link is made from whatever document is focused and the focus never changes; a
focus change would clear the undo history. `MakePlaceLinkCommand` places an
aperture in each named zone and the `WorldLink` naming both, with `ZoneA` and
`ZoneB` written from where the apertures are. Each new entity carries an
identity chosen before it is made, so a redo restores the same apertures the
link names. Two ways in, both through `MakeLinkBetweenFaces`, and both
joining two brush faces:

- `link.place_at` (a level operation, World category) joins a face of each of
  two brushes, named by id or `@name` in any open zone and by the way the face
  looks, at any angle. `up_a` and `up_b` say where the top of an opening on a
  floor or ceiling points. In a world it is refused unless the world scene is
  focused; a level without a world holds the link itself. Before anything is
  made it is also refused while a draft is written, since a draft copies one
  document. It answers as every mutation does; a hint it could not use is a
  warning in `problems` (`link.top_hint_ignored`).
- **Mark Face for Link** on a selected face, then **Link to Marked Face** on
  a face selected in the same zone or another (the face verbs), makes the
  link with the second face's zone still focused, selecting its aperture. A
  floor, a ceiling and a slope are linked as a wall is.

`LinkFaceOf` reads a face where its scene places it, through
`MeshElements::TryGetFace`, as a face frame, the same way at every tilt. The
frame is right-handed: +Y is the top of the face, +Z points square to it and away
from the air the face borders, where a traveller stands, and +X is Y x Z. The origin is
the middle of the bottom of the box the face fills in that frame. +Z is the
face's outward normal on a volume or a cutter, whose air is inside it, and
against the normal on a solid brush (an inner room or passage included), whose
air is the side the face is seen from. `FitLinkToFaces` lays an aperture on each
with its front (its own -Z, its forward) looking into that air, as wide and as
tall as the smaller of the two faces, since both ends must match.

A face is one of three, by one angle: how far it leans from vertical or from
horizontal, as a sine, against `kFaceLean` (about 10 degrees).

- **Upright**, within `kFaceLean` of vertical. The frame stands exactly upright,
  through the middle of the lean, so a link between two such walls keeps world up:
  +Y is straight up and the opening stands on the middle of the face's bottom edge.
- **Floor or ceiling**, within `kFaceLean` of horizontal. The frame keeps the
  face's true normal, so the opening lies in the face. It has no uphill, so no
  bottom edge: the opening lies in the middle of the box, and its top is along the
  edge nearest to a hint, laid in the face. In Kyusu the hint is the way the active
  view looked when that face was marked or linked, so the top is away from the
  designer; in a view from straight above it is the top of the screen, and without
  an active view there is none. `link.place_at` takes it as `up_a` and `up_b`.
  A hint is snapped to the nearest edge, either way along it, and one halfway
  between two edges, like the edges of a square, gives the first of them in the
  face's corner order, the same whichever way the brush is turned. With no hint, or
  one pointing straight through the face, the top is along the longest edge.
- **Sloped**, any other face. +Y is world up laid into the face, uphill, and the
  opening stands on the middle of the face's bottom edge, lying in the face at its
  true tilt.

At the 10 degrees themselves the opening jumps to the other kind.

The opening is as wide and tall as the smaller of the two ends' boxes. On a
triangular or L-shaped face the box is not the face: the opening sits in the middle
of the box and may miss the face, or hang over its edge. A quarter turn (**Turn 90°**
below) may carry an oblong opening past its face for the same reason.

Both ends on the same face is refused (`link.same_face`), and so is a brush with no
face that way (`brush.no_face`). A dock stands upright, so `dock.place_at` asks for
an upright face (`dock.face_not_upright`). The link keeps no tie to
the faces: moving a brush afterwards leaves the apertures where they were. An aperture
placed alone from the Entity tool is unlinked until a link names it.

### Editing

The link's sheet shows the id, the directions, **Carries Live Light**, **Gravity on Arrival**, **Minimum Rise**,
both ends as entity references, the zones and its validation records. **Minimum Rise** is
read-only, its tooltip saying why, unless a traveller may come out of an end that lies in a
floor, or of one whose zone is closed, through a link that does not carry gravity. **Gravity on Arrival**
is a choice of "World stays down" and "Turns with the doorway"; `link.place_at` takes it as `gravity`,
`preserved` or `carried`. A link or dock added from a sheet's add
starts with a fresh id; **Generate** on the id mints another, repairing a
document saved without one. An end offers every aperture in an open
zone that no link names, and its own aperture, so picking it again is not
refused; picking writes the end's zone with the reference. A spatial link's
zones are read-only; a demand-only link's are chosen by hand as before. **Swap
Ends** turns references, zones and directions together (`SwapWorldLinkEnds`).
Each end's reference selects its aperture, focusing its zone.

The aperture's sheet shows its half extents, a read-only **Linked To** that
selects the link when clicked, the **Other End**, and the state; a click on
either with nothing to go to says so. Resizing an aperture, from
the sheet or by the rectangle's edge handles (`RectEditTarget`, as a dock's),
resizes the aperture at its other end in the same step, opening that zone if it
is closed. An edge drag moves the dragged aperture's centre and moves the other
end's by the mirror of that offset (`ShiftLinkedApertures`), so the mapping
between the two does not change and what lies beyond stays where it was. A
height typed on the sheet keeps both bottom edges where they stand. **Turn 90°**
turns the aperture about its normal, clockwise seen from in front, as one step.
The other end does not turn, so what crosses comes out a quarter turn round; an
oblong opening may then reach past its face.

### Copying, deleting and moving

- Copying an aperture makes an unlinked aperture.
- Copying a link that names apertures is refused, the same way by Kyusu's
  duplicate, the gizmo's Shift-drag (before it previews a copy) and
  `entity.duplicate` (`link.copied_alone`): `WorldConnectionCopyRefusal` says
  why, and the copy would claim the same apertures.
- **Duplicate Pair**, on either sheet, copies both apertures and the link under
  fresh identities and a fresh link id. The copied link's ends are remapped to
  the copies by `RemapWorldConnectionDuplicateSnapshots`.
- Deleting an aperture leaves its link invalid
  (`partition.link.endpoint_not_aperture`) and repairable by picking another
  end. **Delete Pair** removes the link and both apertures, each with its
  branch.
- Moving an aperture to another zone rewrites that end's zone on every link
  naming it, in the move's own step. The reference does not change.

### In the views

With a zone focused, each aperture draws its rectangle and an arrow out of its
front, coloured by state: linked, unlinked or invalid. A linked
aperture draws a line to its other end and that end's outline when that end's
zone is open. The link draws each aperture outside the focused document and the
line between them, and clicking either selects the link: with the world scene
focused, both. An aperture in the focused document draws itself, so in a level
without a world each aperture is drawn once, by itself. The
viewport does not draw the view through a link; play-in-editor shows it.

### Who arrives, and how they stand

With a link or one of its apertures selected, each end somebody can come out of (`Directions`) shows
a figure just outside the opening: the default character's capsule, a short line from its face the way they walk on, and
an arrow along its down. It is drawn from the link and both apertures as they stand, so it follows a
drag, a changed setting and an undo at once, and it is never picked: a click goes to what is behind it. The link's sheet
says the same in words under **Gravity on Arrival**: "Whoever comes out stands on a wall.", with one sentence for
each end where the two differ. A link with an error, or with an end in a zone that is not open, shows neither.

`ExpectedArrivalAt` (`document/LinkArrival.h`) works both out with what a crossing asks, `StancePast`
(`movement/StancePastLink.h`): which way is down for somebody past a link and where they look. `LinkArrival.*` (editor
tests) sends a real character through the same links and compares its up and its facing. The figure's
place is a drawing and not where a crossing puts a centre: its feet are on the lowest edge of the opening, or over the
middle of one that lies in their floor.

What they stand on is worked out in the same place, as one of four: the floor or the ceiling where it lies within about
10 degrees of level, a wall where it lies as near upright, and otherwise a slope (`TiltOf`, as for a face a link is
made on). The sentence words that, and the warning about a floor that tilts asks whether it is the floor.

A link does not store how somebody stood going in, so it is taken that they stood by the World's down. The exception is
an opening in a ceiling whose link would leave someone who stood so on something steeper than the 45 degrees a floor may
lie at (`ApertureTolerance::FacesUp`): only somebody already on a wall walks into that, so they are taken to stand along
the opening's own up. A floor joined to a ceiling hung a degree off level is no such link, and shows them on a floor that
leans by the degree. So the red doorway of
`carried_doorway` shows its arrivals standing on the blue wall, and the yellow one shows them back on the floor. A link
that leaves gravity as it was, or keeps world up, tilts nobody, so whoever comes up out of a floor through one
from a ceiling is shown upright.

## Cook

`CollectWorldCookInput` (`level/src/cook/WorldCook.cpp`) loads
every zone. `CollectAuthoredApertures` (`cook/LinkCook.h`) reads each zone's apertures
with their world transforms. `ValidateAuthoredLinks`
(`zone/WorldLinkValidation.h`) judges every link, and `JudgeAuthoredLinks` adds what only the editor works out. An error fails the cook and a
warning is logged. `CookWorldTopology` then writes each side's frame onto that
side's `LinkEndpoint::Aperture` in the cooked manifest. A demand-only link has no
frame. A spatial link puts its endpoint A in zone A and endpoint B in zone B, and
both in one zone when it is a same-zone link.

The live validation in Kyusu (`WorldDocument::RunValidation`) runs the same
rules against the zones that are open. A reference into a zone that is not open
is not judged.

`CookAuthoredLinks` (`level/src/cook/LinkCook.h`) is the one
compile both cooks call: persistent ids unique across every document read, no
link outside its host, `JudgeAuthoredLinks`, `CookWorldTopology`, each zone's
`WorldLinkNavLinks`, and the linked halos when a link carries light (below).

### Validation

Link records are sorted by link id, then rule. They are followed by the
unlinked-aperture warnings, sorted by aperture id, and those by the
`partition.link.arrives_tilted` warnings, sorted by link id, then end.

| Rule | Severity | Fires when |
|---|---|---|
| `partition.link.endpoint_one` | error | one endpoint is set |
| `partition.link.endpoint_not_aperture` | error | an endpoint names no aperture in the loaded zones, and its zone is loaded |
| `partition.link.endpoint_same` | error | both endpoints name one aperture |
| `partition.link.aperture_claimed_twice` | error | another link names the same aperture; reported on each link |
| `partition.link.aperture_invalid` | error | the aperture's frame or extents are invalid |
| `partition.link.extents_differ` | error | the two half extents differ by more than `MatchingExtents` |
| `partition.link.exit_rise_invalid` | error | `MinimumExitRise` is negative or not a finite number, on a link whose two apertures are valid |
| `partition.link.exit_rise_too_low` | warning | a traveller may come out of an end that lies in a floor, the link does not carry gravity, and the minimum rise is under half the default character's height plus 5 cm, `RiseToReachRim` ("Coming up out of a floor") |
| `partition.link.arrives_tilted` | warning | the link goes both ways, and somebody by the World's down who falls into an end that lies in a floor comes out standing on a wall, a ceiling or a slope, which only a link that carries gravity does ("Carrying gravity", "From the other end"). Judged by `JudgeAuthoredLinks` (`cook/LinkCook.h`), which Kyusu, `world.reachable` and both cooks call |
| `partition.link.zone_mismatch` | error | `ZoneA` or `ZoneB` is not the zone holding the aperture |
| `partition.link.zones_overlap` | error | the two zones' bounds overlap in volume and no dock joins them; one Jolt world means overlapping content would collide |
| `partition.link.aperture_unlinked` | warning | no link names an aperture |
| `partition.link.no_apertures` | error | a link names no aperture in a manifest of one zone, a level's or a world's: with one zone there is nothing to demand |
| `partition.link.zone_unknown` | error | a link names a zone the manifest does not hold. A world scene opened or cooked as a plain level lands here: its links name the world's zones, so the message says to open the `.sworld`. The cook fails with it |
| `partition.link.outside_world_scene` | error | in a world, a zone's document holds a link; a world's links belong in its world scene |

`partition.link.endpoint_invalid` (`WorldPartitionValidation`) also checks the
cooked manifest: either both endpoints carry a frame or neither does, and every
frame passes `IsValidApertureFrame`. Whether a spatial link has its frames at
all is the authored rules' to say, since only they know which zones were read:
a well-formed link in a zone Kyusu has not opened compiles without frames, and
the cook, which opens every zone, gives it them. A `DockEndpoint` holds its
rectangle as an `ApertureFrame` too, read and written by the same code.

`ApertureClaims` (`zone/ApertureClaims.h`) counts which links name each
aperture, for the authored rules and for resolution alike. The world cook's
files (`WorldTopologyCook`, `WorldLinkValidation`) are in the cook library
(`cook/include/zone/`).

The cook checks nothing behind an aperture: none is needed. A character
collides with the aperture's local collision set while it is in the opening
("Character traversal" below), and the composite surface draws with depth
clamp (`docs/renderer/linked-views.md`, "The surface").

### Cook identity

A link's frames live in the world manifest, written in id order, so input
order does not change its bytes. A zone's cooked content depends on a link only
when the link carries baked light into it (`docs/renderer/baked-lighting.md`,
"Light through links"): then its frames, direction and the source side's
nearby occluders and lights fold into that zone's lighting fingerprints. Moving
an aperture restales the zone holding it and the zones its link lights; editing
a link restales only zones it lights, and none at all where no zone bakes
through it.

### Baked light

The link cook builds one linked halo per direction a spatial link carries and
gives it to the zone holding that direction's destination aperture, after
`ValidateAuthoredLinks` and from the frames `CookWorldTopology` wrote. Baked
direct light and probe rays cross for one hop, in the link's authored
directions only.

## A level without a world

A bare `.sscene` holds links and apertures as a world does. The runtime loads it
as zone `kSceneLevelZone` (`zone/ZoneId.h`) with full participation, so a link
whose `ZoneA` and `ZoneB` are both that zone resolves and is crossed as any
same-zone link is; nothing in resolution or traversal knows the level has no
world.

Kyusu holds such a level as a one-zone world in memory. `WorldDocument` keeps
its document in the open zones under `kSceneLevelZone`, focused, with a manifest
of that one zone named for the file (renamed by Save As and by a move); there
is no world scene, and the level's document is the link host. Every link
command, sheet and operation works through `LinkHostDocument`, so the same code
serves both. What stays a world's alone is what a one-zone world has no use for:
saving (the level saves as one `.sscene`, with no `.sworld` and no sidecar),
the partition outline's zone tree, manifest edits, docks and zone bounds.
"One zone" is a fact of the manifest (`HoldsOneZone`, `cook/LinkCook.h`), not
of the mode, and one rule reads it: a one-zone manifest, a level's or a real
world's, gives a demand edge nothing to stream (the cook of a world of one zone
refuses a same-zone link without ends all the same), so it reports
`partition.link.no_apertures`, and a link's sheet shows no zone rows where there
is no zone to choose. A world of one zone can still hold spatial links
(`templates/fps/assets/portal_demo.sworld`). Picking an end writes `kSceneLevelZone` as that
end's zone, which repairs a link saved before its ends were picked; such a link
loads as written and reports `partition.link.no_apertures` until both are.

`CollectLevelCookInput` (`cook/LinkCook.h`), which `CookDocument`, the
dependent recook and Kyusu's Cook all use for a level, compiles the level's
links through `CookAuthoredLinks` over the one-zone manifest when the level
holds a link. Docks are not read: a dock joins two zones. A level holding no
link skips it and cooks exactly as before, the same bytes under the same
content hash, and says nothing of its apertures: a world's zone recooked on its
own holds apertures whose links are in the world scene, so only a level that
holds a link judges its apertures (the editor's validation still flags an
unlinked one). A level that fails the link rules fails its cook.

A world scene opened or cooked as a plain level fails those rules. Its links
name the world's zones, which the level's one zone is not, so validation and the
cook report `partition.link.zone_unknown` and say to open the `.sworld`. Its
world cook is unaffected: that cooks the scene as a document, not as a level.

What validation costs follows what the link host holds. The collectors read the
entities holding a link, an aperture or a dock through a query over those
components, so a level with none validates in time that does not grow with its
entity count, and removing the last link clears its records and claims on the
next validation.

## Resolution

`ResolvedLinks` (`zone/ResolvedLinks.h`) is a World resource.
`ResolvedLinksSystem` brings it up to date once a frame, in `PreSimulate`, after
zone residency and before any tick. The active span therefore does not change
during the frame's fixed ticks or its render extraction. Every host registers
the system. No worker writes the table.

Each authored link has one `LinkResolution`, recomputed in one function:

| State | Means |
|---|---|
| `DemandOnly` | no endpoints |
| `AwaitingA`, `AwaitingB`, `AwaitingBoth` | the named zone is not resident. This is normal and is not diagnosed. |
| `Active` | both apertures are resident and valid. The link appears in `Active()`. |
| `Invalid` | malformed, with a `LinkFault`, logged once when the link enters the state |

The faults of a link with endpoints are checked in this order: `NoId`, `SharedId`
(two links under one id: both are invalid, since everything downstream is keyed by
id), `OneEndpoint`, `SameAperture`,
`ClaimedTwice` (decided from authored data alone, so it does not depend on
residency), then per side `NotAnAperture` (the zone is resident but the
reference names no aperture there), `ZoneMismatch` and `InvalidFrame`, then
`ExtentsDiffer` and `Moved`. Endpoints are static. An aperture whose frame
changes after its link resolved invalidates the link with `Moved` until the
aperture is rebuilt, for example by its zone reloading.

A link made during play takes its id from `MintRuntimeLinkId`
(`zone/RuntimeLinkId.h`), which draws on the world's one mint of runtime
identities, so a saved game carries it on and no id is given twice. An id is never
used again: to put one end elsewhere, remove the link and make another.

A side resolves through `ResolvePersistableRef`. A stale cached `EntityId` is
dead, because entity ids are generational, so a reload resolves to the new
entity.

`Active()` and `States()` are sorted by link id. `Transitions()` lists each state
change from the last update once, with `Absent` for a link that appeared or went
away.

### When it rebuilds

An update rebuilds the whole table only when one of these may have changed:

- a `WorldLink` (a cached `Changed<WorldLink>` query);
- a `LinkAperture`, an aperture's `LocalTransform`, or its `WorldTransform`,
  which is how a parent's move reaches it (frames are composed from the parent
  chain with `ComposeWorldTransform`);
- a tracked link or aperture entity's life;
- the residency of a zone named by a link that got as far as resolving its
  sides. A link faulted from authored data alone (one endpoint, one aperture
  twice, an aperture two links name) depends on no residency.

Change queries compare one frame behind the last update. A write later in the
frame of an update is therefore still seen, and a change costs one redundant
rebuild on the following frame. An aperture parented under an entity whose
presented pose is rewritten every frame (a spawned root with transform history,
a projectile, an attachment with a presentation offset) would rebuild the table
every frame. Such an aperture is a moving endpoint, which links do not support;
author apertures under static scene roots. A quiet frame costs one empty pass of the four
change queries, plus a liveness check and two residency lookups per spatial
link. In a world with no links, the queries match no archetype and no entity is
read. A rebuild is O(L log L) in authored links and allocates. There is no cap:
the table holds exactly the authored links.

Each `ResolvedLink` also carries its zones' storage partitions and the link's
`CarriesLiveLight`, `Gravity` and `ExitRise` (`ExitRiseOf`: its `MinimumExitRise`, or zero where it carries gravity), set when it resolves, and its zones' participation,
refreshed every update without a rebuild, so a fixed tick reads the frame's participation from
the record. A link awaiting one zone whose other end resolved lists that end in `Waiting()`
(`WaitingLinkEnd`): what a traveller meets there is a door that does not open yet. `FrameOf`
answers either kind's frame.

`ZoneDemand` already treats a link as a one-hop edge, so a linked zone streams
in with neighbour participation (visible and physics by default). With
`HopCount` zero, a same-graph linked zone is not demanded and the link stays
`Awaiting`. Consumers must refuse to cross a link that is not `Active`.

## Debug

- `world.links` (console) prints every link's state and fault, `(not upright)` for an
  active link that is not, `(carries gravity)` for one that does, and the counters: active, awaiting, invalid,
  demand-only and total rebuilds.
- `world.links.debug.draw` (cvar, off) draws each active link's rectangles and
  front normals, coloured by whether the link is upright, and a marker behind
  aperture A together with where the mapping carries it. Link ids and states are
  read from `world.links`; the debug line channel draws no text.
- `ResolvedLinks::Stats()` holds the same counters for tools and tests.

## Character traversal

A character crosses a link at any tilt with its position and velocity
carried by the mapping and its aim turned by it, and stands upright on the far side ("Crossing upright"
below). The crossing is judged after every sweep of the character's capsule,
against the swept centre's segment, not a trigger.

### Where it runs

`AdvanceLinkCrossing` (`movement/LinkTraversal.h`) is the one crossing. It runs
after each sweep in both places a character is swept:

- `StepScaledCharacterTick` (`movement/CharacterTickStep.h`) calls it after each
  substep's sweep, with the substep's share of the tick, so a time-dilated
  character and prediction replay reproduce it with no code of their own;
- the bulk pass sweeps every undilated character in `CharacterMoverPool::Drive`
  during the physics phase. A crossing may relocate and move partitions, which
  must not happen inside that query, so while any link resolves Drive records
  each sweep (`RecordSweeps`), and `LinkTraversalSystem` judges them one
  character at a time right after `CharacterControllerSystem` and before
  `SensorOverlapSystem` observes the result. With no link resolved and no
  crossing in progress nothing is recorded, and a tick costs a resource lookup.

A world with no links pays for none of this. The frame that sees the last link
gone switches recording off, releases every local collision set and clears its
debug lines, once no straddler is left; from the next frame
`LinkTraversalSystem::PreSimulate` returns after one check, and
`ResolvedLinksSystem` does nothing past resolving. Both systems together then
cost about 780 instructions a frame (3,300 before), most of it
`ResolvedLinks::Update` asking whether a link was made, which is how a link made
during play is noticed, and the resource lookups each system makes. Measured with
`valgrind --tool=callgrind` on the Release `render_host --headless`,
`levels/bench_stress` (no links), 600 frames, then `callgrind_annotate --inclusive=yes`.

### State

`LinkCrossing` (`movement/components/LinkCrossing.h`) is on every character
through `CharacterMovement`'s derived set: the link's id, the aperture entered
and a `CrossingPhase`. It holds no entity or zone id; the link is looked up by
id every sweep, and a link that no longer resolves ends the crossing where the
character stands. It is not saved, and it is among the components prediction
replay resumes from.

A sweep goes through three steps, and only the last changes anything:

1. **Sense** (`SenseAperture`): the one aperture the sweep is judged at, and
   what the decision reads of it (`ApertureSight`): the capsule's contact with it
   (`ApertureContact`), whether it lies in a floor and, for a centre that passed,
   the zone and centre it comes out at (`ArrivalPlace`). The full arrival, with
   its mapping, stays in `LinkTraversal.cpp` for the apply step.
2. **Decide** (`DecideLinkCrossing`, `movement/LinkCrossingDecision.h`): from the
   crossing under way, what was seen and why the link would not take the
   character, if it would not, the next crossing, one action (`CrossingAction`) and
   the events to record. It reads no World, so `LinkCrossingDecision.*` tests it from values.
3. **Apply** (`AdvanceLinkCrossing`): the action is done, the crossing written and
   the events recorded in `LinkCrossings` (`movement/LinkCrossingLog.h`).

| Phase | Apart | Touching | Centre passed | Centre behind | Gone |
|---|---|---|---|---|---|
| `Clear` | stays | `Overlapping` | `Committed`, or `Overlapping` and held | `Overlapping`, held if refused | — |
| `Overlapping` | `Clear` (backed out) | stays | `Committed`, or held | stays, held if refused | `Clear` (abandoned) |
| `Committed` | `Clear` | stays | ends, and crosses back | held | `Clear` (abandoned) |

A relocation that refuses is one more refusal: the same sweep is decided again
with `RelocationRefused`, which holds the character. A move from elsewhere (the
`LinkCrossing` relocation rule) and the system's forced teardown end a crossing
by resetting the component.

- *Touching*: the capsule reaches the plane and its shadow meets the
  rectangle. Leaving a crossing in progress takes `ClearHysteresis` more.
- *Centre passed*: the swept centre went through the plane, front to back,
  inside the rectangle reduced by the radius and `CapsuleFit`, so the centre
  never passes where the capsule would clip the rim. The plane belongs to the
  front: a centre resting on it has not crossed. A crossing that began in front
  and finds its centre behind the plane inside that rectangle has passed too, at
  fraction zero. With no crossing under way, a sweep that begins behind the
  plane meets the back of the aperture, which is nothing: a crossing only ever
  begins in front.
- *Centre behind*: the centre is behind the plane outside that rectangle, which
  only an entry through the rim band reaches; authored geometry should make it
  impossible. It is counted (`CentresBehind`) and logged once per aperture,
  since it usually means the aperture is inset from its opening, and a solid
  aperture holds the character in front of the plane just as for a passed
  centre.
- With no crossing in progress, every resident end in a Physics zone is a
  candidate: the earliest passed centre wins, then a centre behind a plane, then
  the lowest link id the capsule touches, side A first. A crossing in progress is
  judged at its own aperture, a committed one at the exit (one link per character).
  While its centre has not reached that plane, a centre that reaches the plane of another
  aperture ends it and is judged there, in the same sweep: one that still touches a
  doorway as it walks through the next one goes through. Passing back through an exit
  still clearing ends the committed crossing and is judged as a new one too.

A relocation from anywhere else ends a crossing (`LinkCrossing`'s relocation
rule).

### Commit

The crossing relocates the character through `RelocateEntity` with the link's
mapping. Everything past the plane is carried through, so the rest of the
tick's displacement continues on the far side, and the centre is then placed at
least `ExitSeparation` in front of the exit plane. The tick fraction is where
the presented pose, blended from the sweep's start to that placed centre, crosses
the entry plane, not where the swept centre did: the placement moves the end of
the blend, and timing the crossing from the sweep alone left a frame drawn from
behind the aperture on a slow pass. The phase stays `Committed` until
the capsule clears the exit by `ClearHysteresis`. A character that turns
straight back makes an ordinary crossing the other way as soon as its centre
passes back through the exit inside the rectangle it fits; `ExitSeparation` is
what keeps that from happening by accident, since the centre has to move back
that far first, and no sweep crosses twice. Going back behind the exit outside
that rectangle before clearing it is held (`ReverseBeforeClear`). This amends
`docs/plans/spatial-portals/02-relocation-and-character-traversal.md` section
3.5, which held every reverse until the capsule had cleared the exit: a
character that turned round on arrival was held on the exit plane for as long
as it walked back.
If the remainder carried through reaches a second aperture, it is not followed
(one hop a tick): the centre stops `ApertureStandOff` in front of that aperture,
so the next sweep crosses it, and `DeferredSecondCrossings` counts it. Any aperture
stops it, whatever its link allows and anywhere inside its rectangle, so a
remainder never ends up behind a plane.

The commit moves the pose and nothing else: `RelocateEntity` runs in the
movement module, which holds no `RuntimeWorld`. A zone change the admission
named is recorded in `LinkCrossings::Transfers`, and `LinkTraversalSystem`
(`MoveCrossed`, the head of its drain, in the tick that crossed) moves the
storage into that zone with `MoveEntitiesToZones`, so the same transfer,
followers and moved records serve a link as a dock (`docs/zone/membership.md`).
The admission has already checked that transfer, so a crossing never relocates
and then fails to move; the system asserts it. A host that steps characters by
hand calls `Drain` (or `MoveCrossed`) after its ticks. A projectile's crossing
names no transfer it acts on: it stays stored where it was launched. Either
crossing that leaves an entity stored in another zone than the one it now
stands in records that zone (`RelocateThroughLink`), so the views of the zone it
stands in draw it (`docs/zone/membership.md`, "Standing in another zone").

| The character | Commit |
|---|---|
| in the persistent partition | relocated in place |
| zone-owned, exit aperture in the zone it is stored in | relocated in place; its storage does not change |
| zone-owned with `CrossesZones`, exit aperture in another zone | relocated, then moved into that zone; an authored one leaves a `moved` record as through a dock |
| zone-owned without `CrossesZones`, exit aperture in another zone | refused, `BoundToZone` |

A crossing never marks what it moves `KeptWithZone`: whether a zone keeps a
run-time entity is its own marker, wherever it walks. The exit zone is
compared with the zone the entity is stored in, not with the link's other end:
a guard stored in one zone and standing in another's area is refused a link
within that other zone.

### Recent exits

`RelocateThroughLink` is the one funnel every link crossing goes through, a
character's and a projectile's alike, and it is where a crossing is recorded for
drawing. When the end the root came out of lets no traveller in (the far end of a
one-way link), `RecordLinkExit` records `{ root, link, end }` in the World's
`RecentLinkExits` resource, made on the first such crossing; any other crossing
forgets what the root had recorded. The record is what lets the renderer draw the
traveller's back half through an end nobody may enter
([`docs/renderer/straddling-meshes.md`](../renderer/straddling-meshes.md#admission)), and
the traveller's own eye look back through it while it is still behind the plane; no other
eye does (`IsOpenTo`, which answers alike for what they fire).

`ResolvedLinksSystem::PreSimulate` prunes the records each frame: a root that died,
a link no longer active, and a root standing farther than `kStraddlingRootReach`
from the end it came out of. Nothing is saved; a load starts with none.

At most `kMaxRecentLinkExits` (256) roots are recorded at once. Past it a crossing
records nothing, so that traveller is drawn whole while it steps out of a one-way
end; `RecentLinkExits::Refused` counts it and a warning is logged once when a run
of frames with refusals starts and once when it ends. A root already recorded is
still replaced at the limit.

A client's pawn is also put through a link, or back, by a correction, which
relocates nothing. `RestoreLinkExit` (`prediction/PawnStateReplay.cpp`) then settles the
record before the unanswered ticks run again: a restored `LinkCrossing` that is
committed names the link and the end, and is recorded as a crossing is. With none
committed, a relocation serial that changed means the record is of a crossing the
authority has not made, and it is forgotten; a crossing that runs again records its
own. Where the serial changed the replay also writes the pawn's `WorldTransform`,
which the prune and the next tick's shots read before anything propagates. A client
records nothing for a mirror, nor for a crossing it first hears of once it has
cleared (`docs/deferred.md`, "Recent exits on clients").

### Who may cross

`AdmitCrossing` (`zone/CrossingAdmission.h`) is the one answer to whether an
entity may cross an edge and where it is stored afterwards, for a link end as
for a dock end, for characters and projectiles alike (`docs/zone/membership.md`,
"Who may cross"). A link end gives it `CrossingEndOf(ResolvedLinkEnd)`: the
link's `Directions` and `Upright`, and the exit zone with its partition and
participation; a waiting end has no exit partition. What differs by entity is
its crossing row, from `ZoneRules`:

| | a character | a projectile |
|---|---|---|
| link not upright | carried; a navigating agent is refused, `NotUpright` | carried |
| `Directions` refuse the side | refused, `Direction` | refused |
| the link carries gravity | falls the turned way past it | the same |
| zone-owned, exit in another zone | moves with `CrossesZones`; refused `BoundToZone` without it | stays stored where it was launched |
| exit zone not in Physics | refused | refused |
| moving into a zone not in Logic | refused, `DestinationNoLogic` | — |

`AdmitCrossing` reads the World's `ZoneRules`, which must be installed
(`RegisterEngineZoneRules`; a missing table asserts). A client takes the
authority's word on where a zone-owned entity is stored: its admission names no
transfer, and the logic of the zone it enters is not judged by the client's own
participation, so a predicted zone-owned pawn is not held where the authority
carries it. What the entity's own data decides (`BoundToZone`,
`TransferRefused`) holds on both.

### Static collision in the opening

Nothing behind an aperture has to make room for a character: an aperture set
flat on a wall, with nothing built behind it, crosses. Each aperture of an
active link whose zones are both in Physics has a local collision set
(`docs/physics/local-collision.md`): the level's static geometry around it with
the rectangle's prism cut away behind the plane, joined to the far side's
geometry in front of the far plane, carried through the mapping.
`LinkTraversalSystem::ReconcileLocalCollision`, at the head of its
`PreSimulate`, gives `LocalCollisionSets::Reconcile` the active links: it holds
the sets of those whose zones are both in Physics and removes every other
link's, by difference each frame while any link resolves or any set is held, so
a link that stopped being active is removed whether or not a transition said so.
A link whose two zones already have their static bodies
(`RigidBodyBinding::HoldsBodiesOf`) is built there and then, so one made during
play is open in its first tick, to what moves in fixed logic as well. Any other,
such as one whose zone has just arrived, is built by the physics phase before
anything sweeps.

The mover pool chooses, before each sweep, which static geometry a character
meets (`CharacterMoverPool`, `CharacterMoveRequest::StaticCollision`): while it
is crossing, the set of the aperture its `LinkCrossing` is at (the entry
aperture while `Overlapping`, the exit while `Committed`, until it clears by
`ClearHysteresis`); otherwise the set of the first aperture, in link order,
its capsule reaches from in front with one tick of travel; otherwise the
level's. An opening in a floor that is closed to the character is passed over
("Openings in a floor"). The choice reads the character's own state, the links
and the sets, so the bulk pass, the shared step and a replay make the same one.
So:

- the wall beside the opening and the rim are solid, and a capsule over the
  rim slides along the edge of the opening;
- the opening is open, so the centre passes the plane;
- the far side's floor, steps and walls stand behind the entry plane, so the
  character stands on them and is stopped by them before it commits.

The exit room check below runs against the exit aperture's set, so what stands
behind the exit plane inside the rectangle does not count. A link whose sets
are not built (requested and not yet built, or refused for their size) is a
solid wall: its crossings are refused, `NoLocalCollision`. The sets hold static
geometry only: moving bodies and characters past the far plane are not met
before the commit (plan Stage 11).

### Refusal

A refused centre is held `ApertureStandOff` in front of the plane, its velocity
into the plane removed, and the refusal counted by reason (`CrossingRefusal`,
`LinkTraversalStats::Refusals`). A persistent pawn's logic runs wherever it
stands, so it needs no Logic past the link. A destination that becomes ready
lets the same push cross.

A character the link admits is still held when its capsule would not have room
where it comes out (`ExitBlocked`): before relocating, the capsule shrunk by
`CapsuleRoom` is overlapped against the physics world at the carried centre
placed `ExitSeparation` in front of the exit (`CharacterHasRoomAt`, through
`PhysicsQueries::OverlapShape`) against the exit aperture's local collision set
and moving bodies, skipping triggers, characters and the character's own body. The shrink keeps the floor it would stand on and a rim it
brushes from counting. Where the link tilts up, the place asked about is the one
the capsule stands up at ("Crossing upright" below), which costs one
overlap more, and another with four sweeps when it must be moved. It is asked of a passed
centre: once a commit, and once a tick while a character pushes against a blocked
exit, and only where the crossing has a mover pool: a host with no physics has
nothing to block it. Once the exit clears, the same push crosses.

### Crossing upright

A link leaves which way is down for who goes through it as it was, unless it says otherwise
("Carrying gravity" below), so the capsule comes out standing
along the up it went in with: the world's, for anyone whose gravity nothing has turned
(`docs/physics/rigid-bodies.md`, "An entity's own gravity"). Room at the exit is asked
for along that up. Walking into a wall whose other end lies in a floor, a character
comes up out of the floor; falling into a floor whose other end is in a wall, it flies out
of the wall at the speed it fell. There is one way through the code for every tilt:

- **Velocity** goes through the mapping's rotation. The speed is
  the same before and after, but for a slow arrival out of a floor (below).
- **The aim** goes by the opening entered (`docs/gameplay/relocation.md`, "Aim"). Through a wall a
  character comes out looking as far up or down as it went in, whatever the other end lies in,
  and its heading turns by the same angle wherever it looked, so a held key keeps
  pushing one way. Falling into a floor, it comes out looking where the opening points: straight down
  becomes straight out of the wall. A slope is between the two.
- **The centre** goes where the mapping takes it. The body turns only about world
  up, by the change in the yaw of its look.
- **Standing up.** The capsule lay along the mapped up for an instant and stands
  along the world's, so its feet or head may meet the rim, a floor just under the
  opening or a ceiling just over it. With no room where its centre lands it is
  moved, swept by the ball about its centre: out along the exit's normal until the
  capsule is clear of the plane, then along up away from whichever of its feet and
  head meets something, then back towards the plane as far as it goes
  (`NearestRoomToStandUp`, `movement/CharacterRoom.h`). The limit is half its
  height in all, since past that the far side has no room for a person. The pose
  is never nearer the exit's plane than where the centre came out, so an exit in a
  floor or a ceiling with a slab close in front of it does not leave the character
  sunk in the opening. The move along up is at most half the capsule's segment and
  the room, less than its height, so the capsule where it ends covers every point
  that move passes. The move out is swept by the ball alone, so a thin shelf at head
  height just in front of the exit can be missed (`docs/deferred.md`). With no
  room within it the crossing is refused, `ExitBlocked`, and counted as any other
  refusal; at an opening in a floor the character is then put on the rim. A link
  that keeps the character's own up stands nothing up and moves nothing.
- **Once.** The link is asked first. For a centre it takes, the place, with what it
  was moved by, is worked out in one place (`ArrivalThrough`,
  `movement/LinkTraversal.cpp`), room included; with no room the crossing is
  refused. A centre the link refuses costs no more than on an upright link.
  The commit puts the character at the place.
- **Drawn**, the centre is continuous: it goes into the plane where it comes out,
  and the move beside the exit is drawn after the plane
  (`docs/gameplay/relocation.md`, "Presenting"). A first-person view goes on as the
  link carried it, eye and roll, and rights itself over 0.3 s
  (`docs/gameplay/camera.md`, "Righting"), and so does the drawn body
  (`docs/gameplay/relocation.md`, "Righting a body"). Shots go along the aim
  from the first tick, from the settled eye: into a floor the crosshair is on it throughout but for
  what the pitch limit took, and the eye is up to 1.4 m away until it arrives. Into a wall that opens
  in a floor the view is a quarter turn from the aim at the plane, so a shot in those 0.3 s goes
  where the view settles, not where it is drawn.

In the air afterwards the usual air control applies. With no key held nothing
slows the flight. A key held against it brakes it as it brakes any jump: a
character that fell in facing away from the floor aperture's up edge comes out
facing the wall, where forward pushes it back.

A navigating agent asks for an upright link (`ZoneCrossingRow::Upright`, set from
`NavAgent` by the engine's zone rules), so it is held at a tilted one, and a
tilted opening in a floor is floor to it.

**Coming up out of a floor.** A walk at 4.5 m/s lifts a character a metre, half that under
twice the gravity and a quarter at half the stick, so a slow one would sink back in before
it got to the edge.
`WorldLink::MinimumExitRise` is how high, in metres, it rises at least. The commit
(`RaiseCharacterToRise`, `movement/LinkTraversal.cpp`) raises the part of its velocity
along up to what reaches that rise (`VelocityRisingAtLeast`, `math/MinimumRise.h`) under its
own gravity scale, the one its last motion was composed with. It is a rise in metres because
one speed lifts characters of different gravity scales differently. What is across up is never
changed, and a character that already rises that far keeps its velocity bit for bit: a fling
is never added to. It applies to characters only, at any end that lies in a floor
(`ApertureFacesUp`), whatever the other end does.

The default is 1 m. The centre comes out at the plane, so the feet are at the rim once it has
risen half the character's height: 0.9 m for the default character. Step height does not help,
since stairs are off at an opening in a floor (below). One tick's gravity takes some off the
top of the arc, up to 5 cm at gravity scale 2, so `RiseToReachRim` asks for 5 cm more: 0.95 m.
Over 50 starting distances, exactly half the height puts half the stick under gravity scale
2.07 on the rim from 20 of them and a third of the stick under scale 1 from none; 0.91 m puts
both on from all 50. `RiseClearsRim` is that comparison, and validation and `world.reachable`
both ask it. The rise gives the character time, not speed across: one that walked straight
in comes straight up, so it reaches the edge by the key it holds. With the key let go it falls
back in, and so may one at a third of the stick. At 0 there is no help.

The centre comes out up to `ExitSeparation`, 2 cm, above the plane. That does not add up: a
fall between two floors peaks within a tick's fall of where it began, pass after pass,
because gravity is applied a tick at a time and takes as much. With no key held it
goes on for ever, at the minimum rise or the height it fell from.

`templates/fps/assets/momentum.sworld` is the map to try it on. From the start, on
the deck of a tower, walk north into the hatch. The drop is 14 m, onto an opening
in the floor of the low room, and comes out of a wall eight metres up a hall. With
no key or with forward held it crosses the gap (red floor) and lands on the far
ledge (green). Stepping into the same opening from the low room's floor falls
short, and so does a running jump from the near ledge (blue). Doorways lead back:
from the gap to the low room, from the low room's north wall and the far ledge to
the deck. The low room's south wall opens in that room's floor: walk into it and step off
onto the edge. `MomentumWorld.*`
(level cook tests) and `FpsMomentum.*` (template tests) check and walk it. Cook
and play it as the portal demo (`docs/renderer/linked-views.md`, "Demo") with
`momentum` for `portal_demo`.

### Carrying gravity

Through a link whose `Gravity` is `carried`, the traveller's gravity frame goes through the mapping with
them. Their whole space turns together: which way is down, the body, the velocity, the look and the wished
heading keep the same numbers in their own axes. Someone who walks in at an upright doorway whose other end lies
at the foot of a wall is standing on that wall, still walking, with the key they hold still meaning onwards. The view does not turn,
ease or jump, since nothing they measure changed: the room did.

Which way is down past a link, and where the character then looks, is one function: `StancePast`
(`movement/StancePastLink.h`). Everything else about a crossing is as above:

| | Preserved | Carried |
|---|---|---|
| Which way is down | as it was | through the mapping: `CarriedGravityFrame` |
| The capsule | stands up along the up it keeps, moved to where it has room | goes through as it stood; nothing moves it |
| Room at the exit | along the up it keeps | along the up it will have |
| Aim, heading | turned ("Aim", `docs/gameplay/relocation.md`) | unchanged, to the bit |
| Velocity | through the mapping | through the mapping |
| Minimum rise | out of a floor | none |
| The drawn view and body | come upright over 0.3 s where the link tilts them | nothing to come upright from |

`RelocationThrough` (`zone/CrossingAdmission.h`) names the link as what did it (`RigidRelocation::GravityCarriedBy`); the
relocation turns the frame, by `SetGravityFrame`, and with it the pose (`docs/gameplay/relocation.md`, "Gravity that goes along"). `query entity.gravity` then says
`link`, and which.

- **How exact.** A stored frame is put on a world axis from up to 0.25 degrees off it, and the body turns exactly as the
  frame does, and the view with the body. So where a link is hung that hair off an axis, the view steps by the hair as
  it goes through: the far room is seen turned by up to 0.25 degrees from how it was seen through the opening. Velocity
  goes through the link's own rotation, so its direction differs by the hair in the walker's axes: 0.09 m/s at 20 m/s.
  Links between faces that lie along the axes have neither. There and back, or round a loop of links whose turns come to
  nothing, is the same gravity to the byte.
- **One gravity at a time.** It changes when the centre passes the plane. Before, the entry's side is down for the
  whole capsule, and after, the exit's; seen through the opening those are the same direction.
- **Blocked.** What stands still past the opening is met by the capsule on its way in, as it would be with no
  link. Only something that moves can be where it comes out, and then it is held, `ExitBlocked`.
- **Upright links** may carry too. Which way is down then stays, and the frame takes the turn about it that the
  look otherwise would.
- **From the other end.** A link both ways is entered from its exit by anyone, whichever way they fall. Someone
  under the world's gravity who steps into an exit lying in a floor drops out of the doorway sideways and falls
  across the room to the wall facing it. Give such a link one direction where that is not wanted; one left both
  ways warns (`partition.link.arrives_tilted`).

A projectile goes the same way: its velocity and which way it falls turn together, so its arc goes on past the opening as it
was before it (`docs/gameplay/projectiles.md`, "Through a world link"). So do particles (`docs/particles/runtime.md`,
"Which way they fall"), which are no entities: `GravityFramePast`, beside `RelocationThrough`, turns the frame they fall by. So
do rigid bodies and vehicles (`docs/physics/rigid-bodies.md`, "A body's own gravity"): a crate that lies across the plane
falls the same way seen from either side, so neither pulls it over. Whoever sits in a vehicle is turned with it, each
as their own seat goes through (`CarryCharacterThroughLink`, `docs/gameplay/seats.md`, "Whose gravity"). A prop in
someone's hands goes through as any body does and is held by its carrier's up (`docs/gameplay/carrying.md`, "Whose
gravity"). An agent is refused one that tilts it, `NotUpright`, as any tilted link, and the cook gives its zone no
navigation link through it.

`templates/fps/assets/carried_doorway.sworld` is the map to try it on. From the start, face north and hold forward. The red
doorway leads onto the blue wall; walk up it, into the yellow opening in the ceiling at its top, and out
of the yellow doorway onto the floor again, in line with the red one, so held forward goes round for ever.
Green things stand on the floor and on the wall, to jump on and to see which way each is up. Both
links go one way. `CarriedDoorwayWorld.*` (level cook tests) and `FpsCarriedDoorway.*` (template tests) check
and walk it. Cook and play it as the portal demo (`docs/renderer/linked-views.md`, "Demo") with
`carried_doorway` for `portal_demo`.

### Openings in a floor

An aperture may lie in a floor or a ceiling. A link from a floor to a ceiling
keeps world up, so characters cross it: one walks to the rim, stands on it, steps
over the opening, falls through and comes out of the ceiling. Nothing about the
aperture is marked; whether it lies in a floor is asked of its frame and the
character's up (`ApertureFacesUp`). What a floor needs past a wall:

- **Support.** The opening holds nothing up. The rim does, until the character's
  centre is over the opening. Past that, what it touches of the floor the opening
  is cut in is no support (`HeldUpByRim`, `physics/CharacterMoverPool.cpp`): a
  contact on the edge reads as ground, and a character that went on standing on it
  would sink in slowly, or hang waist deep for as long as it walked against the
  far side. What stands behind the opening, the far side's floor, supports as
  usual, and so does the rim of an opening too small for the capsule. While the
  choice of static collision is the set of an aperture in a floor
  (`LocalCollisionChoice::FloorOpening`), the mover neither snaps to the ground nor
  climbs stairs, or the far lip would catch a character falling in. A step within
  a capsule's reach of such an opening is therefore not climbed until the
  character has left it.
- **Refused openings.** An end that refuses the character for a reason every
  machine works out alike (`CrossingRefusalEverywhere`: the link runs the other
  way or tilts an agent, or the character is bound to its zone) is solid floor: the
  mover pool passes its set over and the level's uncut floor is met. The pool
  knows no zones, so it asks a predicate it is given
  (`CharacterMoverPool::SetApertureClosedTo`); `LinkTraversalSystem` gives it
  `ApertureClosedTo`. Only an aperture in a floor is asked about, so nothing
  changes at a wall. A character still clearing the end it came out of is not
  refused it: it stands in that opening.
- **Refusals only the authority knows**, such as a far zone that runs no logic,
  do not close the floor. If they did, the authority would stand where a client
  falls in. The character falls in on both machines and is put on the rim. A far
  zone that is not in Physics on a machine leaves that machine with no sets for
  the link, so its floor there is solid, and a machine that has the zone in
  Physics falls in.
- **The rim.** A character kept from crossing at an aperture in a floor (refused,
  its exit blocked, or with its centre behind the plane outside the rectangle it
  fits) has nothing under it, so it is not held at the plane: it is put on the
  rim at once (`NearestRoomOnRim`), standing, with no velocity. Each of the four
  sides is tried, nearest first, clear of the opening and then at its edge; a
  side is taken when the capsule can get there in a straight line from over the
  opening and has floor under it, so it is never put through a railing or over a
  second drop. When no side will do, it is held in front of the plane as at a
  wall, waist deep with nothing under it (`docs/deferred.md`, "A floor opening
  that fills a shaft with no rim to stand on"). `LinkTraversalStats::PutOnRim`
  counts it. The decision chooses the action from the aperture lying in a floor
  and the refusal: in a floor `PutOnRimElseHoldInFront` for a refused centre and
  `PutOnRimElseLeave` for one only behind the plane (left where it is when no
  side has room), and `HoldInFront` at any other aperture; the apply step carries
  it out. This is part of `AdvanceLinkCrossing`, so a
  client predicts it and a replay repeats it.
- **Steering out of an endless fall.** Where a ceiling lets out over the opening
  that feeds it, a capsule falls faster each time round, until it crosses the gap in
  fewer ticks than it needs to steer past the edge; its round foot then slides back
  off the rim on every pass. So the rim catches a character that has fallen through
  an opening in a floor and not stood since (`LinkCrossing::FellThrough`), whose
  foot reaches the plane while it touches a side of the opening it steers for
  (`RoomOnRimSteeredFor`: within sixty degrees, at half a stick or more). It stands
  at that edge with no velocity. Being stood on a rim, this way or because the link
  refused it, ends the fall. It keeps falling when it does
  not steer, or when that side has no room; it is never put on another side. The
  first fall into an opening is never caught, so a jump into one keeps its speed,
  and so does one that rises out of a floor and sinks back in. The fact is sent to
  the owner, so a replay catches it on the same tick.
- **Speed.** A character's `speed_limit` (`docs/gameplay/movement.md`) is what
  the sets' reach is derived from, so a fall at the limit still finds the opening
  (`docs/physics/local-collision.md`, "Limits"). A character whose reach would pass
  `LocalCollisionSets::MaxAskedReach`, 8 m, keeps the default reach and meets the
  floor uncut at that opening.

Coming up out of a floor, a character rises at least `MinimumExitRise` ("Crossing
upright") and falls back in unless it steers off; out of a floor that lets nothing in, it
is put on the rim.

Agents do not path around an opening in a floor (`docs/deferred.md`, "Navigation
around openings in a floor").

`templates/fps/assets/floor_opening.sworld` is the map to try it on. From the
start, walk north to a floor opening with a railing on its west side; it lets out
of the ceiling of a hall. The doorway in the hall's east wall leads back to the
upper room. In front of it, an opening in the hall's floor lets out of the
ceiling over itself, an endless fall at the speed limit that a player steers out
of. South-west of the start is an opening that only lets out, so it is floor.
`FloorOpeningWorld.*` (level cook tests) and `FpsFloorOpening.*` (template tests)
walk it. Cook and play it as the portal demo
(`docs/renderer/linked-views.md`, "Demo") with `floor_opening` for `portal_demo`.

### What the world answers

`LinkTraversalSystem` (`app/LinkTraversalSystem.h`) drains the
`LinkCrossings` record every tick:

- **Focus.** A commit by an entity a streaming focus follows
  (`FocusSourceFollowing`, `app/SessionParticipantProjection.h`: the local control subject on
  the primary source, a peer's entity on its own) calls `WorldPartitionRuntime::RelocateFocus(source, zone, position)` with the
  link's destination zone; the position only restarts the dock sweep there.
  Following the position alone would sweep through every dock between the two
  apertures.
- **Leases.** While a character straddles a link, the system holds a
  participation lease on both zones (Physics, and Logic for a zone-owned
  character), released when the crossing ends or the character is destroyed. A
  focus character holds one too: it costs a slot and covers a configuration whose
  neighbours get no physics. A lease is a pin, and pins may exceed a graph's
  resident-zone cap: a character touching an aperture forces both zones to load
  and stay, cap or not, until it backs out or crosses. That is the limit's
  overload behaviour; the demand inspector shows it as `lease`. Leases name slots
  under the runtime and manifest that issued them
  (`WorldPartitionRuntime::Epoch`), so when the epoch changes the system drops
  its ids without releasing them.
  Leases report `ParticipationLease` as their demand reason, and
  `LeaseState` tells a holder whether its lease is honoured, waiting, on a zone
  that failed to load, or invalid. A level's forced teardown invalidates every
  lease before it detaches the zones (`LoadedLevel::Unload`).
- **Forced teardown.** At the head of every fixed tick, before any character
  steps, a straddler whose aperture no longer resolves, or resolves to another
  frame, and whose `LinkCrossing` still names that link has its crossing ended.
  The wall the opening cut is whole again, so a straddler behind the plane it was
  last judged at, or without room for its capsule among the bodies around it, is moved to
  the nearest pose in front that has room, by the search the rescue below uses;
  with none, it is put `ApertureStandOff` in front of the plane. One that already has
  room is not moved. A straddler whose crossing already ended or moved on is only
  released. No mapping to a destination that no longer resolves
  is applied. A host without the system, and prediction replay, meet a vanished
  link in `AdvanceLinkCrossing` instead: the crossing ends as `Abandoned` where
  the character stands, with no placement.
- **Event.** A commit announces `link.crossed` at both apertures, with the character as
  instigator.
- **Local collision.** The sets follow the active links ("Static collision
  in the opening").
- **Back behind an exit.** A character held for going back behind an exit
  outside the rectangle it fits before clearing it (`ReverseBeforeClear`) is
  logged once per aperture with how far out in front its centre must get first;
  every hold is counted with the other refusals.
- **Blocked exit.** A character held because its capsule would not have room at
  the exit (`ExitBlocked`) is logged once per aperture it pushed into, naming
  the exit.
- **Rescue.** A straddler `Overlapping` its link, not refused, with its centre
  behind the plane it entered (so in the rim band, where it can neither commit
  nor be held) for `LinkTraversalSystem::StrandedTicks` ticks in a row is moved,
  on the authority, to the nearest pose in front with room for its capsule
  (`CharacterHasRoomAt`): straight out along the normal, or pulled inside the
  rectangle it fits, `ExitSeparation`, half its radius, its radius or its radius
  plus `ClearHysteresis` out, with room judged against that aperture's set. Thirty ticks is half a second at 60 Hz, far longer
  than a walk through the rim band takes, so only a character that stopped there
  is moved. It is counted (`Rescues`) and logged once per aperture; with no pose
  in front that has room it is left where it stands, logged, and tried again
  after as many ticks. Only straddlers are looked at, so nothing scans the world
  for stuck characters, and nothing is damaged. A client leaves it to the
  authority's snapshot.

The record, events and zone changes alike, is bounded by the characters swept
between drains; a host that steps characters by hand drains it itself
(`LinkTraversalSystem::Drain`), or empties its events. It makes the zone
changes either way (`MoveCrossed`), since a character that crossed already
stands past the plane. The straddler table and its leases are bounded by the characters
crossing at once: two leases each.

### Cost

With no link resolved and no crossing under way, a sweep costs a few lookups
and Drive records nothing. With links resolved, every tick records one
sweep per character Drive moves, and judges each against every resolved end:
O(characters × resolved ends) cheap plane tests, the capsule and rectangle tests
only where the capsule reaches a plane. A crossing in progress is judged at its
own aperture, plus the other ends until its centre reaches that plane and, for a
centre that passed, admitted or not, once more past the exit. Measured in
`docs/plans/evidence/spatial-portals/link-traversal-cost/`.
Choosing a character's static collision costs nothing with no set built, one
lookup while it is crossing, and otherwise box tests against each built link's
two apertures: O(characters × built links) a tick. The closed-opening question is
asked only for an aperture in a floor the character has reached. The sets themselves cost
their build, once per link activation (`docs/physics/local-collision.md`, "Cost").

### On a client

The crossing runs inside the tick a client replays, so a predicting owner
crosses on the tick it predicts, and each replay that covers that tick crosses
again. `LinkCrossing` is predicted state, sent to the owner only, and replay
resumes from the authority's copy of it. `docs/plans/networking.md` section 7.5
says how a replayed crossing avoids turning the owner's facing again, how
replayed `LinkCrossings` events are marked (`LinkCrossingOrigin::Replayed`) so
`Drain` takes no lease, runs no probe and delivers no `link.crossed` for them,
and how commands sampled on one side run on the other. The transfer is
authority-only, so a client never moves a zone-owned character's partition: the
authority's entity records name its zone (`docs/zone/membership.md`, "Client sync").

`LinkCrossing.Refusal` records why the plane last held the character at the
aperture it is crossing. The authority judges it afresh at every sweep that
reaches the plane. A machine that is not the simulation authority
(`IsSimulationAuthority`) keeps a held refusal at that aperture until the
character leaves it or a snapshot says otherwise, so the authority's refusal
outranks a client whose own participation would have let it through.

### Debug

- `world.links.traversal` (console) prints the counters and every character
  crossing a link, with its phase and why it is held.
- `world.links.traversal.debug.draw` (cvar, off) draws each crossing capsule's
  reach along the plane's normal coloured by phase, and the aperture in red
  while it holds the character back.
- `LinkCrossings::Stats` holds the counters for tools and tests: overlap starts,
  commits, back-outs, clears, abandons, refusals by reason, deferred second
  crossings, forced-teardown resolutions, lease acquisitions, releases and
  losses, rescues and characters put on a floor opening's rim. `LocalCollisionSets::Stats` holds the sets' counters
  (`docs/physics/local-collision.md`, "Limits").

## Bodies

A dynamic body crosses whole, when its centre of mass passes an aperture from in front
(`CrossSweptBodies`, `app/BodyLinkCrossing.h`). Its velocity and spin turn with the link
and so does the body: unlike a character, nothing stands it up. Which way it falls turns too where the link carries
gravity ("Carrying gravity").

Each step, `PhysicsStepSystem` gives the bodies near the apertures being watched their
static collision, steps, and records where each centre of mass went
(`BodiesAtApertures`, `docs/physics/local-collision.md`, "Who meets a set").
`LinkTraversalSystem` says which apertures those are once a frame, and after the step
judges each sweep:

- The first aperture the sweep passed from in front, resolved or waiting, is asked whether
  the link takes the body, by the same admission as a character ("Who may cross").
- One it takes goes through `RelocateThroughLink`, so the zone it stands in, its recent
  exit and its drawn history follow the same rules. It comes out at least a stand-off
  (`ApertureStandOff`) in front of the exit, and stops in front of a second aperture the
  rest of the step reaches: one hop a tick.
- One it does not take is moved back until its centre is in front of the plane and loses
  the velocity that took it there. The level is solid to it at an aperture that refuses it
  for good, so this is for a doorway with nothing in it, and for a far zone that is not
  there yet.

The part of a body that is through an opening is solid to the bodies that move there. A crate stands on one that pokes up
through a floor, a lift lowers a stack through one, and what is thrown at an opening strikes what waits behind it. The
physics step holds the two real bodies apart through the link's mapping, in one contact that both
feel in the same step (`docs/physics/rigid-bodies.md`, "Contacts through a link"). `KeyedAperture::Exit` tells the step where
each watched aperture leads.

It is solid to characters too, who are stopped by it, stand on it and push it, and rays, sweeps and overlaps strike it
where it is drawn. They meet an image of the body there, which the step keeps (`docs/physics/rigid-bodies.md`, "Images
through a link"). What is behind either wall is not there for them: they pass it. Two characters stop each other at an
opening the same way.

Nothing about a body in an opening is saved or sent. One loaded halfway through an
opening finds it again from where it stands.

A body that came out of an end that lets nothing in keeps that opening until it is clear
of it.

A vehicle is such a body. Its wheels stand on what its chassis would meet, so while it is in the
opening the ones past the plane stand on the far side's floor. Whoever sits in it goes through by
themselves, when their own seat passes the plane (`docs/gameplay/seats.md`, "Through a link"). A link
that refuses one of them refuses the vehicle.

A carried prop crosses too. Its driven pose is made with `TargetFollowsThroughLinks`, so
`PhysicsWorld::IsHeld` does not count it, and the carry gives its target in the space the prop is in
(`docs/gameplay/carrying.md`, "Through a link"). Moving a body by `TeleportBody`, as a crossing does,
starts that driven pose's next step with none of the push it had at the old place, which a turned link
would turn against it.

Several bodies of one entity cross as one (`docs/physics/rigid-bodies.md`, "Body groups"). The leader's centre of mass
decides when, each keeps its place from the leader, and the joints between them hold. Those ahead of the leader reach
through before it, and those behind it are still on their way out after, so all of them have the opening from the first
that reaches in until the last is out. When the opening goes, all move out by the same distance. A wall beside the
opening stops whichever of them meets it.

What does not cross yet:

- A body that a joint to something outside its group, a driven pose to a place in the world or a parent holds meets the
  aperture as a wall. So does a car that tows. One that is picked up while it stands in an opening is put in
  front.
- A few contacts between bodies are not made: a body with itself, two that stick out of the far ends of two links, and a
  vehicle's wheels (`docs/deferred.md`, "Contacts a link does not make").

`world.links.traversal` prints how many bodies stand in an opening, crossed, were put in
front and were held, by reason (`BodyCrossingStats`), and how many contacts there are through links.

With no link resolved nothing is looked for. Otherwise each step costs one box query of the
broad phase for each watched aperture, and for each dynamic body it finds the choice a
character's sweep makes. Optimized, with one link and crates in front of its opening:

| Crates | Added to a step, median ms |
|---|---|
| none | 0.0002 |
| 1 | 0.0016 |
| 20 | 0.028 |

That is under 1.5 microseconds a crate, asleep or not, as a body asleep in an opening is
still looked at. `docs/physics/benchmarks/body-crossing.json` is one run;
What the crates touch through the link is on top of that, about 2.5 microseconds a pair
(`docs/physics/rigid-bodies.md`, "Contacts through a link"), and a quarter of one for the image of each
("Images through a link" there).
`SENCHA_BODY_CROSSING_BENCH_OUT` names the file `physics_tests
--gtest_filter=BodyCrossingBench.Generate` writes.

## Queries through a link

`RaycastThroughLinks` and `SweepShapeThroughLinks` (`physics/LinkedPhysicsQueries.h`)
run a query up to the first aperture it enters with `LinkEntry::Travel`, and
when nothing is met before it, run it again from the other aperture with the
length left, the direction and a swept shape's rotation carried through the
mapping. A hit's distance or fraction counts the whole path. `Through` names
the link (its id and its `WorldLink` entity), the side entered, the distance to
the aperture, the mapping, and where and which way the query left the other
aperture; it is set on a miss that passed a link too. A swept shape crosses by
its centre: one whose centre passes inside the rectangle crosses, whatever its
edge clips. One hop, and only active links: a query toward a link still
awaiting its zone meets whatever is behind the aperture. With no link resolved
it is the plain query and a resource lookup.

A query never continues into a zone outside the Physics set, where nothing
would meet it: it meets whatever is behind the aperture instead.

Given the local collision sets (`docs/physics/local-collision.md`), each leg
meets the static geometry a crossing character would, so a wall the aperture is
set flat on is open in the opening and solid at its rim. The rule is one for
every aperture: a shape meets an aperture's set along the part of its path where
it could touch the opening (its centre within its bounding radius and
`CollisionCut` of the rectangle and the plane), and the level's static geometry
everywhere else. Where the query ends does not matter, so a projectile whose
tick stops with its front on the plane and its centre still in front of it does
not strike the wall the aperture is set on
(`LinkedQueryOpening.ASweepEndingShortOfTheApertureDoesNotMeetTheWallItIsSetOn`).

An aperture is open this way to a shape in front of it when `LinkEntry` lets it
in, or when it is moving away from the plane, as one that has just come out of a
one-way end is. It stays solid to a shape whose centre would go in by a second
passage, since a query passes one link. Of two openings a shape could touch at
once it meets the set of the one it passes, else of the first in link order,
whose copy of the other's wall is whole.

A shape may touch far geometry through an opening before its centre reaches the
plane, in a query that ends there. It crosses where it touches: `Through`'s
distance is the hit's, and its exit is the point of the opening nearest the
shape's centre, within the shape's radius of it, so a crossing at a grazing angle
passes over no stretch of the near room unswept. A query passes one link, so far
geometry touched through any other opening past the first, or while moving away
from the plane, is reported where the shape touches it, in the space it is in.

A link whose
sets are not built is not passed: the query is the plain one along the whole
path, which meets whatever is behind the aperture, as the link refuses a
character there (`CrossingRefusal::NoLocalCollision`). A swept shape whose
bounding radius is not under `LocalCollisionSets::QueryShapeReach` meets the
level's static geometry on both legs, as a character too large for the reach
does, and the answer says so: `BeyondReach` is set when the shape's swept
bounds reach, from in front, the plane of an aperture of a link with built sets
that a traveller may enter, which is the test a character's choice of set makes.
A ray has no size, so a ray's `BeyondReach` is never set. Without the sets every
leg meets the level's.

`RaycastFromLinkExit` and `SweepShapeFromLinkExit` are the part past the passage
alone, for something that has already crossed: from where it now stands it meets
the exit aperture's set while it could touch that opening, the sets of the other
links' apertures by the same rule, and the level's elsewhere, and passes no
further link. A hit on geometry the exit's set carried is reported in the space
of the aperture that was entered, with no `Through`. With no link in the way, any
length, including zero or less, is the plain query.

A hit is reported in the space of what it struck, with the entity that owns it
(`docs/physics/local-collision.md`, "Hits on a set"). `Through` is set when that
lies past the passage: what the far leg meets of the far side, and geometry the
entry's set carried through the mapping, which a swept shape's front can reach
through the opening before its centre reaches the plane. Such a hit's point and
normal are carried into the far space, and its distance, still counted along the
path, is `Through->Distance`.
Geometry the exit's set carried stands before the passage: met by the far leg,
it is reported in the near space without `Through`.

It is opt-in per call site. Every caller takes the sets from
`CharacterMoverPool::LocalCollision`, the one route characters use:
`ProjectileSystem::Services::LocalCollision` and `PhysicsQueryOperations`, both
given them by the engine, and so are `InteractUseOperations` and the platformer's camera. `physics.trace` uses it and answers `link`, the
`WorldLink` entity it came through, and `up`, which way is up past it. `physics.clear_path` does not: it asks
whether a line reaches its end, which a line through a link never does, so a
line into an aperture meets whatever stands behind it and is not clear. A projectile's
sweep uses it and relocates the projectile through the link
(`docs/gameplay/projectiles.md`, "Through a world link"). Sensor sweeps, the
character mover and `physics.overlap` do not: a character crosses by its own
traversal, and an overlap reaches through no opening from where it is.

### Which side a shot starts on

A character goes through a link when their middle does. What they hold or see with may be a metre ahead of it or behind, and
so past an opening they are not. `zone/OwnedRay.h` is the one answer to where such a point really is:

- `HeldPointFromOwner` follows the straight line from the owner's middle to the point through the openings on the way. It
  gives the point past them, and which openings those are (`HeldPoint::Past`).
- `RayStartFromOwner` is that for a ray: the direction is turned by each opening too.
- `RaycastFromOwner` is `RaycastThroughLinks` from there. Its `Ray.Through` is the last opening between the owner and the hit, in
  each of three cases. A ray that started past an opening and met no more says that one, at distance zero. One that went
  through another says the other. One that came back through the last says the one before it, or none when that leaves it on
  the owner's side.
- `PlaceFromOwnerAt` is `HeldPointFromOwner` for something the owner puts into the world: its rotation is turned by each
  opening too, and it says which zone the thing belongs to. `inventory.drop` and `scene.spawn` go by it.
- All of these say which way something falls there that the owner lets go of (`GravityFrame`): as the owner does, changed by
  the rule of every link on the way.
- `RaycastFromOwner` answers the straight stretches the ray ran along too (`OwnedRayStretch`): from its start, and from the
  opening it went through if it did. Each says which link it is past and which way something falls there, and `Last` is
  the one it ended on. A caller that wants more of the way than the hit reads those and works out none of it.

What decides it:

- **From the middle, not the eye.** A body is through when its middle is, so that is the point whose side is known. The eye
  and the muzzle are each past an opening or short of it on their own.
- **Whose middle.** Something that hangs from a mover, such as a gun on a vehicle, is on the side that mover's middle is, as
  a relocation moves them together. A thing nothing moves is where it was placed.
- **Which openings.** Those a query with `LinkEntry::Travel` passes: `Directions` let one in, the far zone is in Physics,
  and the local collision sets are built. An end that lets nobody in is open as well to whoever has just come out of it
  (`IsOpenTo`), for as long as `RecentLinkExits` keeps that. So a gun still in such an exit fires back into the zone its owner
  has left, where they may not go again. One that is out of it already strikes the wall there, as anybody's does.
- **Once.** What goes in is in the owner's space, so it is asked once, where the world is met. `AimOf` and `aim.origin` stay
  in the owner's space for that reason. A caller that hands its origin to `ProjectileSystem::Launch` or `physics.trace` does
  not ask, since those do. An authored argument that is asked for says so (`SENCHA_HELD_POINT`,
  `docs/gameplay/authored-api.md`), and an ability that gives one `aim.start`, which has been asked, is refused.
- **Cost.** The gravity frame of the owner's root. With no active link, one resource looked up besides. Otherwise the owner's place, a distance, and a test of each active
  end for every opening passed and one more.

| Limit | Value | Past it |
|---|---|---|
| How near its owner a point is taken for something they hold | `kHeldOriginReach`, 2.5 m | It stays where it was given, on the owner's side in plain space. Not counted: somebody chose it, as for a shot that comes down from above a target, and an opening that the line to it happens to cross is none of its business. A thing held out farther than this loses its shots at an opening as every gun did before |
| Openings between an owner and what they hold | `kMostOpeningsToAHeldPoint`, 4 | It is taken through the first four, and stands behind the plane of the fifth. Not counted |

The reach is longer than an arm and what it holds, and no longer than it has to be. It has the value of
`kStraddlingRootReach`, which is how far off a mesh is drawn through an opening, and does not follow it.

| Asks | For |
|---|---|
| `ProjectileSystem::Launch`, and so `projectile.launch` | where a shot starts, which way it falls and the zone it is in |
| `physics.trace`, `physics.overlap` | the origin, when it has an `ignore`: that is taken for whose it is. A trace answers which way is `up` at its point as well, struck or not, and zero with no living `ignore` |
| `FindUseCandidate`, and so `interact.use` | the activator's ray |
| `CarryReachOf`, and a hold through a link | the carrier's eye |
| `ContactLineSystem` | which opening a line has to begin at (`docs/gameplay/contact-lines.md`) |
| the ability port `aim.start` | where the flash and the sound of a shot belong, and which way what a cue shows there falls (`docs/gameplay/abilitykit.md`, "Ability definitions") |

These do not:

- **`physics.clear_path`** asks whether a straight line in one space reaches its end. With its start taken into another
  zone the two ends would not be in one space.
- **An enemy's aim** (`TargetAim`) turns a look, which is an angle in its owner's space. The launch or the trace that
  follows takes it through.
- **`decals.leave`** starts from the drawn view, which `PresentCameraView` has taken through already. Asked again, it would
  go through twice.
- **Sight** reaches through no link (`docs/deferred.md`, "Sight through a link").

**A point a trace struck** is where it stands, so it must not be asked for again. `physics.overlap` there with `ignore` the
owner takes it for a point they hold. That changes nothing where the point is farther than 2.5 m from them, or where no
opening lies on the straight line to it. Where two openings stand back to back in a thin wall both can hold, and the sphere
lands as far past the opening again: it finds nothing, or something else. The query cannot tell, so leave `ignore` out past a
link, which the trace's `link` says, and leave the owner out of the answer.

**On the owner's own machine.** A client answers from its own links, local collision sets and `RecentLinkExits`, which its
predicted crossings and its corrections write, so what it guesses for a trace or a cue comes out as the authority's does,
going in and coming out. It cannot where it does not run what the authority does (`docs/deferred.md`, "Where a client
guesses that a shot starts"). A hold is the authority's alone.

## Cameras

The platformer's orbit camera runs its boom from the pivot back to the camera
on a spring arm (`docs/spatial/spring-arm.md`) with `LinkEntry::Sight`, and turns its yaw by
the body's relocations (`docs/gameplay/camera.md`). Given the local collision sets, a
wall the aperture is set flat on does not stop it, and the wall around the opening does. The boom
continuation presumes linked views (plan Stage 4): until a view is drawn through an
aperture, a camera continued through one shows the near side's recess wall,
and the body is out of sight until it is a boom's length past the exit. Camera tilt treats a change
of its subject's drawn `RelocationSerial` as a jump. At a tilted link the boom keeps the
picture the link carried it to and eases upright, and a first-person camera, parented to
its body, does the same (`docs/gameplay/camera.md`, "Righting").

## Navigation

A link with both apertures in one zone gives that zone a navigation link each
way it is upright and lets a traveller through, and an agent that holds
`navigation.traversal.world_link` walks into the aperture and is carried on by
its crossing (`docs/navigation/runtime.md`, "Through a world link"). A link
between zones gives none until the cross-zone planner exists.

## Perception

The player and characters hear through a link, both ways whatever its directions
([`docs/audio/acoustic-query.md`](../audio/acoustic-query.md), "Through a world link").
Characters do not see through one: an observer in front of an
aperture is unaware of a target seen through it (`docs/deferred.md`, "Sight through a link"). A relocation empties the relocated entity's
observation memory.

## Seen through

Looking into an aperture shows the space in front of the other one: the renderer
draws a *linked view* from the main camera carried through the link's mapping,
clipped at the far aperture's plane, and shows it on the near aperture
([`docs/renderer/linked-views.md`](../renderer/linked-views.md)). An end shows a
view when its link carries a traveller in through it and the far zone is in the
visible set (its zone participates visibly); otherwise, and for the resident end of a link waiting on its other
zone, it shows a flat surface. An aperture seen through a link shows its own
view in turn, to `render.linked_views.max_depth` levels (4). At most
`render.linked_views.max` views a frame (4), every level together, spent on
the apertures covering most of the screen; the rest show the flat surface and
are counted. Particle detail treats an instance any such view may see as seen.

Live point and spot lights shine through an active link whose `CarriesLiveLight` is
set, the ways it lets a traveller go, whether or not the aperture itself is in sight
([`docs/renderer/linked-lights.md`](../renderer/linked-lights.md)). They are not yet
blocked by what stands in their path. The field is off by default, because each light
that reaches an opted-in opening costs frame time in every view that sees its far side;
a world with no such link pays nothing for it beyond a flag test.

## Reachability

`world.reachable` and `world.bypasses` (Kyusu level operations) walk a spatial
link the way they walk a dock. A walker reaches the mouth of the aperture it
enters, from in front of it only, then lands one step in front of the other
aperture. An end that lies in a floor is landed at only when the link's minimum rise
clears its rim for the navigation profile's height (`RiseClearsRim`), and one that carries gravity has no rise. The walk works
within a zone and between two. The result lists links crossed under `links`.
Demand-only links, links `JudgeAuthoredLinks` finds an error in, and links that carry gravity and
tilt world up, which stand a walker on a wall no navigation covers, are listed under
`unconsidered`.
