# Local collision at apertures

Something in an aperture's opening must meet the static geometry on both sides
of the link at once: the wall it is set in, and the far side's floor, which the
mapping puts behind the plane. The level's static bodies hold only the first,
and may hold a wall right where the second belongs. A local collision set is
the static geometry for that place, built for each aperture of an active link
(plan `docs/plans/spatial-portals/04-crossing-entities-and-rigid-bodies.md`,
section 7).

## What a set holds

For the aperture at `near` of a link, one static triangle mesh:

- the level's static triangles within reach of `near`, with everything behind
  its plane inside its rectangle's prism cut away;
- the static triangles within reach of the far aperture that lie in front of
  the far plane, carried through the far-to-near mapping, so they stand behind
  `near`'s plane.

Both cuts use a plane `ApertureTolerance::CollisionCut` (1 cm) in front of the
aperture's own, so a wall face the aperture is set on is cut out of the near
geometry and left out of the far. Where something overlapping the opening can
reach, the two sets of a link hold the same geometry under the mapping, so the
relocation at commit changes no static contact.

The reach is the aperture's rectangle grown by `LocalCollisionSets::ReachMargin`
on every side, and the same margin in front of the plane and behind it
(`LocalCollisionReach`). Triangles are read from every static body inside it
(`PhysicsWorld::CollectStaticTriangles`, primitive shapes and level meshes
alike, sensors skipped) and clipped to it.

| Piece | Where |
|---|---|
| The cuts: triangles in, triangles out | `ClipTriangles`, `CutTrianglesBehindAperture` (`math/geometry/3d/TriangleClip.h`), on the one convex polygon clipper behind `ClipConvexPolygon` |
| Static triangles inside a box | `PhysicsWorld::CollectStaticTriangles` |
| A mesh shape from triangles | `CollisionShapeCache::BuildMesh`, the same shape kind and sanitising the cook uses (`BuildTriangleMeshShape`); `Release` frees it |
| Build, find by link and side, remove | `LocalCollisionSets` (`physics/LocalCollisionSets.h`), owned by `PhysicsStepSystem` beside `RigidBodyBinding` |
| When to build and remove | `LinkTraversalSystem::ReconcileLocalCollision` (`docs/zone/links.md`, "Static collision in the opening") |

A set is a static body in `CollisionLayer::LocalCollision`, a layer nothing
collides with: moving bodies, characters and queries pass through it unless
they name it. It is not a component, not saved and not cooked.

## Who meets a set

A move or query names its static geometry with a `StaticCollisionSource`: the
level's static bodies (the default), or one set in their place. Naming a set
removes the level's static bodies and every other set from what it meets;
moving bodies, characters and triggers are met as before.

- **Characters.** `CharacterMoveRequest::StaticCollision`. `CharacterMover`
  passes it to the backend as an object layer filter and a body filter on the
  one update that sweeps, steps up and sticks to the floor, so all three meet
  the same geometry. `CharacterMoverPool` chooses it before each sweep: the set
  of the aperture a crossing holds the character at, or else of the first
  aperture, in link order, that its probe box, grown by one tick of travel,
  reaches from in front; otherwise the level's. The probe box is the capsule
  grown by its step height, floor-snap distance, skin and the mover's contact
  scan (`CharacterMover::ContactScanDistance`): everything the update reads.
- **Queries.** `PhysicsQueryFilter::StaticCollision`, used by the exit room
  check (`CharacterHasRoomAt`) and the rescue's room checks.
- **Linked queries.** Not yet: `RaycastThroughLinks` meets a flush wall at the
  plane (`docs/deferred.md`, "Queries through a link at a flush wall").
- **Bodies.** None yet (plan Stage 7). A body that overlaps an aperture's prism
  will name a set the same way, through a per-body choice in the facade.

## Lifetime

`LinkTraversalSystem` requests both sets when a link is active with both zones
in Physics and removes them when it is not; a link already held whose frames
moved is built again. `PhysicsStepSystem` builds what is pending at the head of
its physics phase, after its static bodies are synced and before anything
sweeps. Building reads the static bodies standing then.

- A zone entering or leaving Physics, or detaching, marks every set stale, and
  each is rebuilt at the next build. A set already built stays in use until its
  replacement is made.
- Static bodies made or removed at run time without a residency change (an
  entity spawned with a collider within reach) are not seen until the next
  rebuild (`docs/deferred.md`, "Static bodies made near an aperture during
  play").
- Removing a set under a character that uses it returns the character to the
  level's static geometry that tick.
- A link whose sets are not built is a solid wall and refuses crossings
  (`CrossingRefusal::NoLocalCollision`).
- Teardown removes every set before the physics world: `LocalCollisionSets` is
  declared after the world it builds in and releases its bodies and shapes when
  destroyed.

## Limits

| Limit | Value | Why | Past it | Reported |
|---|---|---|---|---|
| Triangles in one set | `LocalCollisionSets::MaxTriangles`, 4096 | The portal demo's sets hold 350 and 362; a detailed level mesh within the reach is a few thousand. At the cap a link's build costs about 5 ms optimized ("Cost"), so a link never takes much more than a quarter of a frame | Neither of the link's sets is built: the link is a solid wall and refuses its crossings by name | `LocalCollisionStats::OverTriangleCap` at every build; logged as an error once per link |
| Reach | `LocalCollisionSets::ReachMargin`, 2.5 m past the rectangle and either side of the plane | Every template's character is the default 0.3 m by 1.8 m capsule. Its probes reach 0.72 m past the capsule, so a capsule touching the rectangle's edge, with `ClearHysteresis`, probes 1.42 m past it, leaving 1.08 m of one tick's travel (65 m/s at 60 Hz); the fastest authored speed is a 6.9 m/s jump | Something whose probe box, grown by its travel, does not fit the reach meets the level's static geometry at that aperture, so the aperture is solid to it | `LocalCollisionStats::BeyondReach` per choice; `PhysicsStepSystem` logs a warning when it starts and when it ends |
| Sets alive | two per active link with both zones in Physics | bounded by the link cap | — | `LocalCollisionStats::Alive` |

`TheTriangleCapAtItsBoundary` and `TheReachAtItsBoundary`
(`test/physics/LocalCollisionSetsTests.cpp`) hold each at its boundary.

## Cost

Nothing is paid per tick for the sets themselves, and nothing at all with no
active link. Each build is one triangle query per aperture, the cuts, and two
mesh builds, once per link activation and once per residency change. The
choice a character makes each tick is in `docs/zone/links.md`, "Cost".

The build runs synchronously on the owner thread. Measured with the `profile`
preset (optimized), timing `BuildPending` over twelve rebuilds:

| Case | Triangles in the larger set | Build |
|---|---|---|
| Portal demo, both links (`templates/fps/assets/portal_demo.sworld`, 51 brush boxes) | 350 and 362 | 0.62 to 0.76 ms for both |
| One link at the cap (`TheTriangleCapAtItsBoundary`) | 4096 | 4.7 to 5.1 ms |

The demo's build is under a twentieth of a 16.7 ms frame, so it stays
synchronous rather than moving to `AsyncTaskQueue`. Links activating in the
same frame add up; a level whose links measure past a frame moves the cut and
mesh data to `AsyncTaskQueue` as plain values and creates the body at
`FramePhase::DrainAsyncTasks`, with the link refusing crossings until then
(plan section 7.5).
