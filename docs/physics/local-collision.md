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

Both cuts are at the aperture's own plane, so the near floor and the far one meet
there. The wall face the aperture is set on lies along the plane, within
`ApertureTolerance::CollisionCut` (1 cm) of it: such a face is cut to the opening on
the near side and left out of the far.

Something sliding from one floor to the other must not find an edge between them.
Two things make that so:

- The triangles that end on the plane are given the same corners along it
  (`ShareCornersOnPlane`, `engine/src/physics/SeamCorners.h`), since the backend
  takes an edge for the middle of one surface only where two triangles share both
  its corners. An edge where the surface turns, as a wall's top under a floor, keeps
  none but its own: a corner along it pushes a character climbing over it aside.
- Where a surface runs into the opening along one of its sides, as a floor does that
  is level with the sill, the wall is cut back a further 3 cm on that side. Its edge
  would otherwise lie right under the floor, and the backend holds a body back from
  an edge up to 2 cm ahead of it.

A set's triangles are offsets from its aperture's origin, and its body stands there,
so the cuts are as exact far from the world's origin as at it. What remains there is
how the level's own bodies were stored (`docs/zone/links.md`, "Far from the world's
origin"), and the tolerances of the cuts come from that.

`test/physics/LinkFloorSeamTests.cpp` slides a box over the seam of each kind of
floor, at every tilt and 4 km out, and expects of it what one unbroken floor does.

Every triangle keeps its source (`TriangleSource`): the entity of the static
body it was read from, and whether it was carried through the mapping. Each
piece the cuts make of a triangle keeps the triangle's source.

The two sets of a link agree only where something can reach from in front of a
plane or through the opening: there each holds the static geometry the other
holds, under the mapping. Behind its own plane each keeps its own aperture's wall
and rim, which the other set does not hold (the far set has the far room's wall
only where that room stands in front of its plane). A character hugging the rim
therefore meets the rim of the aperture it is at before it commits and the rim of
the one it left after, and the commit places it in front of the exit plane, so
the relocation changes no contact it has with anything it can touch there
(`TheCommitOfACapsuleOnTheRimKeepsItsSupportAndPosition`).

The reach is the aperture's rectangle grown by a margin on every side, and the
same margin in front of the plane and behind it (`LocalCollisionReach`):
`LocalCollisionSets::ReachMargin`, or more when something has asked that link for
it ("Limits"). Triangles are read from every static body inside it
(`PhysicsWorld::CollectStaticTriangles`, primitive shapes and level meshes
alike, sensors skipped) and clipped to it.

| Piece | Where |
|---|---|
| The cuts: triangles in, triangles out | `ClipTriangles`, `ClipTrianglesClearOf`, `CutTrianglesAtAperture` (`math/geometry/3d/TriangleClip.h`), on the one convex polygon clipper behind `ClipConvexPolygon` |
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
  grown each way by what the update reads that way (`CharacterProbeOf`,
  `physics/CharacterReach.h`): its step height up, its floor-snap distance down,
  the stair test sideways (`CharacterMover::StairForwardTest`), and everywhere its
  skin and contact scan (`CharacterMover::ContactScanDistance`). An aperture in a
  floor that is closed to the character is passed over, so it meets the level's
  uncut floor there (`docs/zone/links.md`, "Openings in a floor").
- **Queries.** `PhysicsQueryFilter::StaticCollision`, used by the exit room
  check (`CharacterHasRoomAt`) and the rescue's room checks.
- **Linked queries.** `RaycastThroughLinks` and `SweepShapeThroughLinks`, given
  the sets, meet an aperture's set wherever along the path the shape could touch
  its opening, whether or not its centre passes the plane there, and the level's
  everywhere else (`docs/zone/links.md`, "Queries through a link"). That stretch is
  `SegmentWithinApertureReach`, the segment form of `BoxWithinApertureReach`, with
  the shape's bounding radius and `CollisionCut` as its margin.
  A query heading into an end that lets nothing in meets the level's there; a
  character's choice does not ask which way the link runs.
- **Bodies.** `PhysicsWorld::SetBodyStaticCollision`, kept until changed
  (`docs/physics/rigid-bodies.md`, "Static collision"). `BodiesAtApertures`
  (`physics/BodiesAtApertures.h`), a member of `PhysicsStepSystem`, chooses for every
  dynamic body near an aperture before each step: the one it stands in, or else the one it
  will be furthest into, or nearest to, when the step ends. So a body between two
  openings, as in a corner, goes through the one it moves into, and is in one at a time.
  It chooses after `BuildPending`, since a rebuild removes the old set.
  The box it gives is the body's bounds over the step, grown by half a metre
  (`BodiesAtApertures::Ahead`), so that a body something strikes in the step finds the
  opening there. One whose opening goes away, with its link or by closing to it, is moved
  straight out until all of it is in front of the plane.
  A vehicle's box takes in its wheels as far down as they hang (`PhysicsWorld::GetLocalReach`).
  A body held by a joint, a driven pose or a parent is given the level's, so
  an aperture is solid to it. A driven pose whose target follows its body through links
  (`DrivenPoseConstraintDesc::TargetFollowsThroughLinks`, as a carry's does) does not count.
  A group of bodies (`docs/physics/rigid-bodies.md`, "Body groups") chooses once: the leader's centre says which
  side it is on, its box takes in every body, and all of them meet the one set. One that is round the edge of the wall
  behind the plane counts as through, so it is moved with the rest when the opening goes.

What names a set reaches behind the aperture's plane only through the opening, so the
part of it there is on the far side of the link and not in the room behind the wall.
The set's body carries its plane (`BodyDesc::Opening`), and a contact behind it between
such a body and another that names a different source is refused
(`BodyContactListener::OnContactValidate`). Two bodies in one opening still meet. What
moves on the far side meets that part through the link (`docs/physics/rigid-bodies.md`,
"Contacts through a link"). A character whose centre is behind the plane passes through the body altogether.
Rays and sweeps in the room behind still strike it there (`docs/deferred.md`).

## Hits on a set

A hit on a set reads as a hit on the geometry it copies. The mesh numbers its
triangles (`CollisionShapeCache::BuildMesh`) and the set's body carries one
source per triangle (`BodyDesc::TriangleSources`); the backend resolves the
source wherever a hit becomes an `EntityId` (`engine/src/physics/HitSource.h`):
ray and sweep results, overlaps, and a character's support surface. A filter's
`IgnoreEntities` is asked per triangle, so a query passes over an ignored
entity's triangles in a set as it would over its body. The set's body itself
carries no entity.

A hit on a carried triangle has `Carried` set: its point and normal are where
the set holds it, behind its aperture, not where the geometry stands. The linked
queries carry such a hit back through the mapping before they report it, so no
linked result is carried. A character's support on carried floor names the
floor's entity; its contact point stays where the character touches the copy.

## Lifetime

`LinkTraversalSystem` requests both sets when a link is active with both zones
in Physics and removes them when it is not; a link already held whose frames
moved is built again. Building reads the static bodies standing then, so it
happens in one of two places. Before the frame's first tick, `LinkTraversalSystem`
builds a link between two partitions whose static bodies already stand
(`RigidBodyBinding::HoldsBodiesOf`). Everything else that is pending
`PhysicsStepSystem` builds at the head of its physics phase, after its static
bodies are synced and before anything sweeps.

- `LocalCollisionSets` takes `PhysicsWorld::TakeStaticChanges` at each build: the
  world box of every solid static body made or removed since the last one, whether
  by a zone entering or leaving Physics, detaching, or an entity spawned or
  destroyed with a collider. A link whose reach (either aperture's) meets a box is
  built again; every other link is left alone, so a residency change in a zone
  nowhere near an aperture costs nothing, and a third zone's wall within reach of
  an aperture of a link between two other zones is seen. A set already built stays
  in use until its replacement is made, and the world keeps at most
  `PhysicsWorld::MaxStaticChangeBoxes` boxes between builds; past that the last box
  grows to cover the change, which can only rebuild more.
  The world tracks static changes only while at least one link's sets are held:
  a set reads the level standing when it is built, so nothing earlier is needed,
  and a game with no active link records nothing.
- `Reconcile` holds the sets of exactly the active links whose zones are both in
  Physics, each frame while any link resolves or any set is held: it requests
  those and removes every other link's, whatever transitions the frame saw. Work is proportional to the links held and given.
- Removing a set under a character that uses it returns the character to the
  level's static geometry that tick.
- A link whose build was refused (over the triangle cap, or the world out of
  bodies) is built again only when its frames move or static collision changes
  inside its reach; it does not retry on its own.
- A link whose sets are not built is a solid wall and refuses crossings
  (`CrossingRefusal::NoLocalCollision`), and a linked query does not pass it.
- Teardown removes every set before the physics world: `LocalCollisionSets` is
  declared after the world it builds in and releases its bodies and shapes when
  destroyed.

## Limits

| Limit | Value | Why | Past it | Reported |
|---|---|---|---|---|
| Triangles in one set | `LocalCollisionSets::MaxTriangles`, 4096 | The template maps' sets hold up to 378; a detailed level mesh within the reach is a few thousand. At the cap a link's build costs about 5 ms optimized ("Cost"), so a link never takes much more than a quarter of a frame | Neither of the link's sets is built: the link is a solid wall and refuses its crossings by name | `LocalCollisionStats::OverTriangleCap` at every build; logged as an error once per link |
| Reach | `LocalCollisionSets::ReachMargin`, 3.203 m past the rectangle and either side of the plane, for each link | What the default character reads while it touches the opening, with one 60 Hz tick at the default speed limit (`CharacterApertureReach`): 1.8 m of capsule, 2 x 0.05 m of `ClearHysteresis`, 0.47 m of probe (0.35 m step, 0.02 m skin, 0.1 m contact scan) and 50 m/s / 60 = 0.83 m of travel. The whole capsule counts because in a floor opening it stands along the normal | Something whose probe box, grown by its travel, does not fit the reach meets the level's static geometry at that aperture, so the aperture is solid to it. When it is larger than the default, it asks its link for what it needs (next row) and passes from the next build on. When it is only faster than its own limit, as a tick at a low rate is, its next slower tick passes | `LocalCollisionStats::BeyondReach`, counted by `CharacterMoverPool` for each choice (`LocalCollisionSets::Choose` itself changes nothing); `PhysicsStepSystem` logs a warning when it starts and when it ends |
| Reach asked for | `LocalCollisionSets::AskReach(link, metres)`: the most any mover has asked of that link, up to `LocalCollisionSets::MaxAskedReach`, 8 m, kept until the link's sets are removed. No other link pays for it | A mover larger than the default character states its reach as a value. `CharacterMoverPool` asks for a capsule that did not fit, from its own shape and speed limit. 8 m holds a 6 m capsule with its probe and one tick at the default speed limit (7.4 m), the largest the tests ask for, and bounds the gather to a box 16 m across beyond the rectangle: a profile with a very large `speed_limit` would otherwise ask for tens of metres and gather everything in that box | Over `MaxAskedReach`, the ask is refused without a gather and the link stays at `ReachMargin`. Over `MaxTriangles`, the ask is given up and the link is built at `ReachMargin`, so it still opens for everything that fits the default; the large mover meets a solid aperture. A given-up ask is not gathered again, whatever is asked of the link after it, until the link's frames move or static collision changes within the asked reach | `LocalCollisionStats::ReachPastMaximum`, once for each link for an ask over `MaxAskedReach`; `ReachGivenUp`, at every build that holds a given-up ask; `AskedGathers` counts the gathers made at an asked reach. Logged as a warning once per link for each of the two refusals |
| Shapes a linked query sweeps | `LocalCollisionSets::QueryShapeReach`, 1.597 m of bounding radius: half of `ReachMargin` less `CollisionCut` | A shape that could touch the opening has its centre within its radius and `CollisionCut` of it, so its far side is within twice its radius and `CollisionCut`: under the cap that is inside the reach, and the set holds all it can touch. A projectile's sphere is centimetres | It meets the level's static geometry on both legs, so a flush wall's aperture is solid to it, as to a character beyond the reach | `BeyondReach` on `LinkedSweepHit`, set when its swept bounds reach the plane of an aperture of a link with built sets, from in front (the test `Choose` makes). It is never set on `LinkedRaycastHit`: a ray has no size, so `physics.trace` cannot be beyond reach. `ProjectileSystem` counts it (`BeyondReach()`) and logs a warning once when a run of ticks with any starts and once when it ends |
| Sets alive | at most two bodies per active link with both zones in Physics (a side with nothing solid has none). No link cap exists (`docs/zone/links.md`); the bound is `PhysicsWorldConfig::MaxBodies`, 10240 by default, which gameplay bodies share. A link's rebuild gives back its old bodies before it makes its new, so it never holds more than its two | When the world has no body left, that link's build fails: both its sets are dropped, it is a solid wall and refuses crossings by name, and nothing else is built less. Gameplay bodies are refused at the same cap as any other body, and counted with it (`PhysicsCapacityFailures::BodiesRefused`); the sets take no reserve and are never evicted for them | `LocalCollisionStats::Alive`, `BuildFailures`; logged as an error once per link, naming `MaxBodies` |

`TheTriangleCapAtItsBoundary`, `TheReachAtItsBoundary`,
`AReachAskedForBelongsToItsLinkAndOnlyGrows`,
`AReachThatHoldsTooManyTrianglesIsGivenUpForTheDefault`,
`TheAskedReachAtItsMaximum`, `AReachGivenUpIsNotGatheredAgainUntilItsGeometryChanges`,
`ARefusedBodyRefusesTheLinkByNameAndCountsIt` and
`ARebuildAtAFullPoolIsNotRefusedForItsOwnOldSets`
(`test/physics/LocalCollisionSetsTests.cpp`), `AtTheSpeedLimitTheOpeningIsStillWithinReach` and
`PastTheSpeedLimitTheUncutFloorStopsItAndIsCounted`
(`test/physics/FloorOpeningTests.cpp`) and `TheQueryShapeReachAtItsBoundary`,
`ASweepBeyondTheQueryShapeReachIsReportedOnlyAtAnAperture`
(`test/physics/LinkedQueriesAtLocalCollisionTests.cpp`) and
`ASphereBeyondTheQueryReachIsCountedAndLoggedOncePerRun`
(`test/runtime/ProjectileLinkTests.cpp`) hold each at its boundary.

An aperture set into its wall by more than `CollisionCut` leaves the wall's face
standing across the opening, which a set cannot cut. `ApertureEmbeddedInSurface`
finds a surface across the aperture's centre between `CollisionCut` and
`ApertureTolerance::EmbeddedDepth` in front of its plane, at every build: the
link is built as it is, `LocalCollisionStats::EmbeddedApertures` counts it, and a
warning names the link and side once. The cook's link validation
(`ValidateAuthoredLinks`) holds no static geometry, so it cannot judge this.

A body larger than the reach asks for what it needs as a character does, in whole metres
so that one coming nearer does not have the sets built at every step, and the sets are
built again before that same step.

A floor that ends short of its aperture's plane leaves a gap as wide as it is short: a set
joins what reaches the plane, and fills in nothing.

`LocalCollisionStats` is printed by the `world.links.traversal` console command,
with the link traversal counters.

## Cost

Nothing is paid per tick for the sets themselves, and nothing at all with no
active link.

**Memory.** A set's triangles are numbered in the mesh (4 bytes each) and each has
a `TriangleSource` in the world's table (12 bytes each), until the body is
removed. Measured for a set at the cap, 4096 triangles, with Jolt's
`Shape::GetStats` through `CollisionShapeCache::SizeBytes` in
`LocalCollisionBench` (`mesh_at_cap.*`; measured in a Debug build):

| | Bytes |
|---|---|
| Mesh without the numbering (the cooked kind) | 147,640 |
| Mesh with it | 164,024 (16,384 more, 11%) |
| Source table, 4096 x 12 | 49,152 |
| Numbering and table | 65,536 (64 KiB) a set, 128 KiB a link at the cap |

At the portal demo's 378 triangles the two cost 5.9 KB a set.

**Queries.** A linked query runs one query for each part of its path that meets
different static geometry: one when it comes to no opening, up to four when it
passes a link, and two more for each other opening its shape could touch. Finding
those parts is a scan of the active links for each, besides the one that finds the
passage; with no active link it is the plain query. A plain
`PhysicsQueries::Raycast` casts with the backend's single-hit cast, as it did
before triangle sources existed, unless its filter ignores entities and the world
holds a body with triangle sources; only then does the collector that passes over
ignored triangles run, since only then can an ignored entity name a triangle of a
body the body filter lets through. Both paths exist, and
`RayPathTest.ARayAnswersTheSameWhicheverCastTakesIt`
(`test/physics/PhysicsRayPathTests.cpp`) casts the same rays by each (a back face,
a ray starting inside a box, a convex body, a mesh) and compares the answers, so
the per-frame rays of perception and prediction need no measurement to say they
are unchanged.

**Builds.** Each build is one triangle query per aperture, the cuts, and two mesh
builds, once per link activation and once per residency change. The choice a
character makes each tick is in `docs/zone/links.md`, "Cost".

The build runs synchronously on the owner thread. What each set holds does not
depend on the machine:

| World | Links | Triangles in each link's larger set |
|---|---|---|
| `templates/fps/assets/portal_demo.sworld`, 51 brush boxes | 2 | 356 and 378 (350 and 362 at the 2.5 m reach) |
| `templates/fps/assets/floor_opening.sworld`, 12 brush boxes | 4 | 196, 164, 200 and 234 |

The time is the median of twelve forced rebuilds in `BuildPending`, with the
`profile` preset (optimized). The first column was taken on a quiet machine at the
2.5 m reach; the second, at the present reach, on one with a load average of 20 on
16 threads, as the lowest and the highest of fifteen runs. The set at the cap holds
the same count in both, so it says how much of the difference is the load:

| Case | 2.5 m reach, quiet | 3.203 m reach, loaded |
|---|---|---|
| Portal demo, both links | 0.60 to 0.61 ms | 0.88 to 1.43 ms |
| Floor opening world, all four links | | 1.14 to 1.84 ms |
| One link at the cap (`TheTriangleCapAtItsBoundary`), 4096 triangles | 4.6 to 4.7 ms | 7.9 to 11.3 ms |

The loaded figures are upper bounds and not a comparison. Take both again on a quiet
machine before deciding anything by them.

To reproduce them (the `Bench` suites skip unless their variable is set, and
a `ctest -E Bench` run leaves them out):

```sh
cmake --build build-profile --target physics_tests level_cook_tests
SENCHA_PORTAL_DEMO_BENCH_OUT=/tmp/portal_demo.json \
    build-profile/test/level_cook_tests --gtest_filter=PortalDemoWorldBench.Generate
SENCHA_FLOOR_OPENING_BENCH_OUT=/tmp/floor_opening.json \
    build-profile/test/level_cook_tests --gtest_filter=FloorOpeningWorldBench.Generate
SENCHA_LOCAL_COLLISION_BENCH_OUT=/tmp/local_collision.json \
    build-profile/test/physics_tests --gtest_filter=LocalCollisionBench.Generate
```

Each writes the JSON and a CSV beside it; a run whose build dropped a link fails.

Even loaded, a template map's links build in under an eighth of a 16.7 ms frame, so it stays
synchronous rather than moving to `AsyncTaskQueue`. Links activating in the
same frame add up; a level whose links measure past a frame moves the cut and
mesh data to `AsyncTaskQueue` as plain values and creates the body at
`FramePhase::DrainAsyncTasks`, with the link refusing crossings until then
(plan section 7.5).
