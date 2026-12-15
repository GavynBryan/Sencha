# Crossing Entities and Rigid Bodies

Status: proposed execution specification, revision 2 (2026-11-27). Owns Stages 6C and
7 to 11. Amended 2026-12-08: section 7 adds the local collision set, and Stages 7, 10
and 11 are rewritten on it.

Four things share one logical entity and have four owners: the gameplay entity and its
components, its storage partition, its physics representation, and its render
representation. None stands in for another.

## 1. What physics is today

Read at `fbe262a3`. Revision 1 assumed most of the right-hand column.

| Area | On `main` |
|---|---|
| Ownership | `PhysicsStepSystem` owns `PhysicsWorld`, `RigidBodyBinding`, `CharacterMoverPool` and `CollisionShapeCache` by value. One per simulation. |
| Keys | `PhysicsBodyLink { PhysicsBodyId }` on the entity; the entity packed into the body's user data. |
| Facade | Linear and angular velocity get and set, `TeleportBody`, `SetBodyTransform`, `WakeBody`, `IsBodyActive`, gravity scale. |
| Not in the facade | Any impulse, mass or inverse mass, inertia, centre of mass, motion quality, explicit sleep. |
| Contacts | No contact listener, contact modification, per-contact filter or solved-impulse readout anywhere. |
| Filtering | Five fixed object layers. No per-pair or per-body filter. |
| Constraints | One driven-pose drive that overwrites the follower's velocity each step. Locked mode only. No bilateral joint. |
| Stepping | `CollisionSteps` fixed at 1, default discrete motion. |
| Characters | Jolt `CharacterVirtual`, upright capsule, update called with empty body and shape filters. Rigid bodies pass through characters (`docs/deferred.md`). |
| Zones | A zone leaving Physics participation removes its bodies and captures their state; re-entry recreates them. A move between two active zones keeps the body. |
| ECS mirror | After creation, `RigidBody` velocities and a dynamic body's `LocalTransform` are pulled from the backend, not pushed. Code that moves a body calls `PhysicsWorld`. |
| Isolation | ctest `physics_isolation` fails on Jolt outside `engine/src/physics/`. |

None of the missing facade pieces is recorded in `docs/deferred.md`. Stage 9 is their
first consumer.

## 2. Stage 7: uncoupled body transfer (v0.2)

Decision D15. A dynamic body crosses whole.

### 2.1 Rule

A body's swept centre of mass passing through an aperture from the front commits a
relocation: `RelocateEntity` with the mapping, which for a body means
`PhysicsWorld::TeleportBody` followed by setting linear and angular velocity, both
rotated.

Amended: while a body's shape overlaps an aperture's prism it collides with that
aperture's local collision set in place of the level's static geometry (section 7.6).
Before the centre crosses it uses the entry aperture's set, after it the exit
aperture's. The two agree in front of each plane and through the opening, where a body
can reach from in front; behind its own plane each keeps its own aperture's wall and
rim. A relocation at commit places the body in front of the exit plane, so it changes
no contact the body has with anything it can touch there.

### 2.2 Detection

After the physics step, for awake dynamic bodies only:

1. bodies whose bounds overlap an active aperture's slab, found by an overlap query per
   active aperture in a Physics-participating zone, not by a scan of all bodies;
2. previous and current centre of mass against the aperture rectangle reduced by the
   body's bounding radius.

Stage 7 adds the centre-of-mass getter to the facade, since the body origin is not the
centre of mass. That is the only facade addition this stage needs.

The previous position is kept in a small table owned by this stage's binding, keyed by
entity, holding only bodies currently near an aperture.

### 2.3 Limits, stated

- Amended: a body needs no free depth behind the entry plane; the opening is cut in
  the local collision set and the far side's static geometry is in it.
- A body partway through does not collide with moving bodies or characters on the far
  side until it commits, and they do not collide with it. Something moving just beyond
  the far aperture can be overlapped for a tick. Coupling (Stage 11) removes this.
- A body larger than the local collision set's reach (section 7.3) does not use it and
  meets the wall as a solid.
- Rigid bodies do not collide with characters at all today; that is unchanged.
- There is no continuous collision. A body that passes the plane within one tick is
  caught by the swept centre test, which is why detection is swept.

These are the reasons coupling exists as v1.0. The tier is honest about them.

### 2.4 Projectiles

Projectiles are not rigid bodies. `ProjectileSystem` flies them with its own sweep, and
they cross in v0.1 through that sweep (`06`, section 5), not by this rule.

### 2.5 Zone ownership

A zone-owned body that commits into another zone changes zone through the membership
transfer after the relocation, as a character does (`02`, section 3.8); dynamic bodies
cross by default under the membership rule (`zone-membership-execution.md` §3.3, §3.4). Its
saved record is the spec's record for moved entities (§3.6 there), so unload, reload,
save and load all find it where it went. The `departed` list that landmark carry used
was removed with it and is not revived. This step waits on zone membership Stages 3
and 5; this suite builds no record of its own.

Active to active keeps the body. Active to a zone not in Physics is refused: the
aperture is not traversable for a body whose destination cannot simulate it.

### 2.6 Tests

Sphere, box, capsule and compound through links at 0, 90 and 180 degrees and floor to
wall; velocity and angular velocity after; a crate at rest halfway through a flush-wall
aperture, supported by both floors; a body over the rim stopped by the edge of the
opening; a body larger than the set's reach stays out; body
handle unchanged across the partition move; destination not in Physics refuses; save
and load with a migrated body; 10,000 ticks of repeated traversal with bounded energy
against a no-link control.

## 3. Stage 8: clipped render representations (v0.1)

Moved into v0.1 by the owner on 2026-12-11: characters and projectiles already straddle
apertures in v0.1, and drawing them uncut there reads as broken. Its first consumers
are the character crossing and the projectile system; bodies join when Stage 7 lands.

### 3.1 Rule

A renderable whose bounds cross an active aperture plane inside the rectangle draws
twice:

1. at its own transform, clipped to the side it is on;
2. at the carried transform, clipped to the far side.

The ordinary extractor must not also emit it unclipped.

Which meshes straddle comes from one source: an immutable table built once a frame,
before any view extracts, and read by every view's mesh extraction and by the
shadow caster gather (`StraddlingMeshTable`,
[`docs/renderer/straddling-meshes.md`](../../renderer/straddling-meshes.md)).

Amended 2026-12-13, as built. This section first had the table filled from crossing
records each kind of entity published (the character crossing, the projectile
system, later the body binding). It is built instead by one geometric pass: roots
carrying transform history within `kApertureMoverReach` of an end, grouped with
their children through the propagation order, each mesh's placed bounds tested
against the aperture. The reasons:

- A crossing record lasts one tick and names no link (`WorldTransformHistory`'s
  crossing state is cleared by the next capture), while a mesh straddles for as
  long as it reaches through, before and after its origin crosses.
- Per-kind records meant one publisher per kind and a branch per kind in the
  consumer; the geometric test names no kind, and a body joins by carrying history.
- A character's capsule and its mesh differ; drawing follows the mesh.

What the records gave that geometry cannot see, which one-way end a root came out
of, is kept at the one crossing funnel, `RelocateThroughLink`, as `RecentLinkExits`
([`docs/zone/links.md`](../../zone/links.md#recent-exits)). Extraction tests only
roots near an opening against only the ends of active links, never every renderable
against every aperture.

### 3.2 Where each half draws

The near half draws in the main view. The far half is in the far aperture's space, so
it appears in the linked view of that side, and in the main view of anyone standing
there. Each half is lit by the lights, lightmap and probes of the space it is in (D11);
movable objects have no lightmap allocation and sample probes. As built, the near half
keeps the baked lighting of the zone storing it and the far half has none.

### 3.3 Identity

`RenderEntityKey` is `{ Scope, EntityId }` and the runtime leaves `Scope` at 0. The
carried half uses the same `EntityId` with `Scope` set from the `LinkId` and side.
Shadow slots and deterministic sort ties use that key. It is stable for the session,
which is all the caches need.

### 3.4 The clip plane

This needs a per-draw plane, which the oblique near plane in `03` cannot give.

- Enable `shaderClipDistance` through `VulkanBootstrapPolicy`. Features have no hook to
  request a device feature today (`Renderer.h` says so), so the policy is where it goes.
  If the device lacks it, the clipped variant discards fragments behind the plane
  instead, so no device draws a straddling half on the wrong side. The discard costs
  early depth rejection for straddling draws only. Which path is in use is logged once.
- A dedicated pipeline variant writes one clip distance. The ordinary opaque variant
  stays free of it, so content with no crossing pays nothing.
- The vertex position is shared and marked `invariant` so the outline mask's depth
  matches the forward pass. The clipped variant keeps that sharing.
- Push constants are 112 bytes (the source asserts it; `features-and-passes.md`,
  `shaders.md` and `extending.md` said 80 and were corrected with Stage 8). The plane
  goes in the instance data: the world matrix is affine, so its bottom row carries
  the plane at no cost in size or layout, and an unclipped draw is unchanged.
- The clipped pipelines are made on first use, so a game without links never builds
  them. Under the discard path a clipped item with a material shader falls back to
  the built-in shading, since the discard varying could collide with the material
  shader's own inputs.
- The same clip applies to forward colour, shadow depth and the outline mask.

### 3.5 Skinned meshes

The pose is evaluated once and written to one posed buffer in model space. Both halves
draw that buffer with different world matrices and clip planes. Animation never
advances twice.

Skinned meshes cast no shadows today. That is unchanged and not this suite's to fix.

A skinned mesh is tested with its rest-pose bounds; the posed bounds are computed on
the GPU (`docs/deferred.md`, "Posed bounds for straddling skinned meshes").

### 3.6 Characters

A character's mesh straddles while its placed bounds reach through the aperture and
its root stands within the reach, whether or not its capsule has crossed.

Amended 2026-12-14. This section first had a first-person player see their own far half
in the linked view. As seen from the eye walking in, that half is a slab of body along
the bottom of the opening, so a camera's exclusion now names one image of the body: the
aperture walked into hides the far half and still shows the body standing in sight of
its far end, and an exit in sight of the main view shows the far half coming out of it
([`docs/renderer/straddling-meshes.md`](../../renderer/straddling-meshes.md#what-a-camera-excludes)).

### 3.7 Tests

Opaque, blended, double-sided, unlit, normal-mapped and skinned meshes straddling; no
unclipped duplicate; each half lit by its own side; shadow from each half; golden images
at head-on and oblique; the zero-crossing frame uses no clipped variant; the discard
path forced on matches the clip-distance path.

## 4. Stage 9: physics facade prerequisites (v1.0)

Amended 2026-12-15: built by `docs/plans/physics-overhaul.md` Stage 1 (1c to 1e), on
branch `claude/physics-overhaul-plan` until it merges. The table below is that stage's
acceptance list. Its last row is met there by an ordinary fixed constraint; the
constraint across a rotated aperture is not a stock joint and stays with Stage 10.

Added to `PhysicsWorld` as backend-free functions, each with a test, each consumed by
Stage 10 or by ordinary rigid-body behaviour. Not a mirror of the backend.

| Addition | Needed by |
|---|---|
| Impulse at centre, at a world point, and angular impulse | impulse relay (candidate A) |
| Mass, inverse mass, inverse inertia in world space | effective-mass correction (candidate B), relay scaling |
| Motion quality per body | fast bodies near an aperture |
| A contact hook: per-contact accept or reject by a caller-supplied predicate over backend-free contact data (both entities, point, normal) | a body and its stand-in on the far side; character-versus-body contacts |
| Solved contact impulse readout for flagged bodies | impulse relay (candidate A) |
| A per-pair exclusion between two bodies | a body and its own proxy |
| A second body sharing an existing shape from `CollisionShapeCache`, not bound to an entity | the proxy |
| A bilateral transform constraint between two bodies | candidate B only |

The contact hook is the one general mechanism here. It is shaped for known consumers
beyond portals: `docs/deferred.md` records character-versus-body contacts and surface
identity on hits as waiting on contact information. Shape the hook so those add a
consumer and do not reopen it.

Jolt types stay inside `engine/src/physics/`. If any addition cannot be expressed
without leaking them, stop (`00`, stop condition 8).

## 5. Stage 10: coupling investigation

Do not choose from intuition. Build both in a physics-only harness against the same
world, measure, keep one, delete the other.

Amended: static geometry on both sides is settled by the local collision set (section
7): a straddling body is simulated once, against that set, and far-side support
already torques it. What the candidates decide is narrower: how moving bodies and
characters on the far side feel a straddling body and push it back. Read "far side"
below as "moving things on the far side", and judge rubric items 5 and 7 for them.

### 5.1 Candidate A: one body and a collision proxy

- one body owns mass, inertia, sleep and the ECS pose;
- a proxy with the same shape sits at the carried pose;
- the proxy's contacts are limited to the far side;
- solved impulses on the proxy are carried back and applied to the body;
- the body's pose resynchronises the proxy each step;
- when the centre of mass crosses, body and proxy swap sides.

Risks: impulses arrive a step late; correction injects energy; friction and resting
stacks relay poorly.

### 5.2 Candidate B: two bodies and a transform constraint

- both are dynamic;
- a bilateral constraint enforces the mapping between them;
- contacts on either propagate through the solver;
- effective mass and inertia are corrected so the pair is one body;
- one publishes the ECS pose.

Risks: doubled mass or inertia; overconstraint and oscillation; unstable sleep; drift at
high angular velocity.

### 5.3 Rubric, written before results

Against equivalent no-link controls:

1. bounded position and angular coupling error;
2. bounded linear and angular momentum error;
3. no doubled gravity and no doubled resistance to an impulse;
4. stable static and dynamic friction;
5. stable rest on one side, the other, and both;
6. predictable rim jams;
7. a contact on the far side torques the whole body;
8. stable sleep and wake;
9. no body recreation on partition move;
10. lower CPU cost and fewer allocations;
11. smaller backend-specific surface.

If neither clears it, stop.

## 6. Stage 11: coupled bodies

Prerequisite: the link ids and record move below the zone layer first
(`docs/deferred.md`, "Link records below the zone layer"), so the owner in 6.1 reads no
zone header.

### 6.1 Owner

A new retained owner inside `PhysicsStepSystem`, beside `RigidBodyBinding`, holding one
crossing record per straddling body: the entity, the `LinkId` and side, the proxy
handle, which side has authority, and hysteresis. It is not a component and is not
saved. After a load, a body resting in an aperture re-enters coupling by overlap, which
is how every body enters it.

It replaces Stage 7's centre-of-mass rule for bodies it couples. Stage 7's rule remains
for bodies that are not couplable (section 6.6).

### 6.2 Activation

A body enters coupling when its actual shape intersects the aperture prism. Broadphase
uses bounds; the decision uses a shape query. Not the origin, not the centre of mass,
not a sensor.

### 6.3 Contact domains

Amended. Static geometry is not split by contact: the body collides with the
aperture's local collision set (section 7), where the opening is cut and the far
side's static geometry is present. Domains apply to moving things only.

- The body itself meets moving bodies and characters on its own side.
- Its far representation stands at the carried pose on the far side and meets moving
  bodies and characters there. It never meets static geometry, which the set already
  supplies to the body.
- A body never contacts its own far representation.

### 6.4 Authority and storage are separate

Authority is which representation publishes the pose. It changes when the swept centre
of mass crosses, and the proxy stays alive through a clear band so contacts do not
vanish that tick.

Storage partition changes at the next point outside a query after the authority change,
through `RuntimeWorld::MoveEntitiesToZones` (`docs/zone/membership.md`). Both zones are pinned in Physics by lease from activation to
clear (`02`, section 3.7). The partition label never decides which contacts are valid.

### 6.5 The long pole

The acceptance object is a long rectangular pole:

1. across solid wall beside the aperture, it is blocked;
2. a tip entering the aperture activates the far representation before the centre
   crosses;
3. far-side support can torque the whole pole;
4. the near part still collides with the near rim, the far part with far geometry;
5. it can pivot and jam diagonally, slide through under gravity, and be pulled back;
6. the centre crossing changes authority with no visible or physical snap;
7. linear and angular velocity are continuous under the link's rotation;
8. no contact is solved twice.

Judged from numeric traces, not screenshots.

### 6.6 Not couplable

Classified before v1.0 closes, each with a tested outcome:

- a body driven by a driven-pose constraint (a carried object): it follows its driver
  through with the constraint's existing `Teleported` flag, uncoupled;
- a jointed assembly: none exists in the engine today, so nothing to do until one does;
- a sleeping body resting in an aperture: stays coupled and asleep.

### 6.7 Sleep, clear, teardown

A coupled body stays awake while overlap is changing, either side has contacts, or
authority or a partition move is pending. On clear the proxy is destroyed, leases are
released and the binding confirms the partition.

On entity destroy, collider removal, link invalidation or zone teardown: remove the
proxy and any constraint first, release leases, and leave the body on its authority
side. A zone torn down under a straddling body resolves the same way a character does
(`02`, section 3.9).

### 6.8 Limits

Recorded in `docs/physics/`:

| Limit | Past it |
|---|---|
| Coupled bodies at once | further bodies use the Stage 7 rule; counted |
| Proxy bodies | same cap |

### 6.9 Counters

Candidates, shape overlaps, coupled bodies, proxies, contacts accepted and rejected per
side, authority changes, partition moves, maximum coupling error, bodies refused by the
cap.

### 6.10 Tests

- Facade conformance for every Stage 9 addition.
- The harness: sphere, box, capsule, convex, compound, pole, plate; links at 0, 90, 180
  degrees and floor to wall; free flight, contact on one side, the other, both;
  friction; rim jam; stacks; sleep and wake; back and forth; link invalidated; entity
  destroyed; 10,000 ticks.
- Identical input gives identical ordered traces on the serial path. Zone load order
  does not change results.
- The `asan` preset over create, overlap, proxy, authority change, partition move,
  clear, teardown and shutdown.
- `physics_isolation` passes.

## 7. Local collision at an aperture (Stage 6C)

Decision D6. One mechanism serves characters (Stage 6C), bodies (Stage 7), coupled
bodies (Stage 11) and links made during play (Stage 15). Each adds a consumer; none
reopens it.

### 7.1 What it is

For each aperture of an active link, one static collision body holding:

- the static geometry within reach of the aperture (section 7.3), with every part
  that lies behind the plane inside the rectangle's prism cut away;
- the far aperture's static geometry within the same reach that lies in front of the
  far plane, carried through the mapping, so it sits behind this plane.

It is in an object layer nothing collides with by default. A mover or body uses it
only by naming it (section 7.6).

The two apertures of a link each have one. In front of each plane and through the
opening, where something overlapping the aperture can reach from in front, the two hold
the same geometry under the mapping; behind its plane each keeps its own aperture's
wall and rim, which the other does not hold. A commit places the mover in front of the
exit plane, so it changes no contact the mover has with anything it can touch there.

### 7.2 Pieces and owners

| Piece | Owner | Notes |
|---|---|---|
| Cutting triangles by an aperture's prism and half-space | `math/geometry/3d`, beside `ClipConvexPolygon` in `Aabb3d.h` | Pure, table-tested. Triangles in, triangles out. Reuse the existing polygon clip; do not write a second. |
| Reading the static triangles inside a box | `PhysicsWorld`, backend-free: a box in, positions out | Every static body's shape, level meshes and primitive props alike. Jolt stays inside `engine/src/physics/`. |
| A static mesh body made at run time from triangles | `PhysicsWorld` | The cooked path loads a baked blob; this is the same shape kind built from triangles. One body-creation path. |
| The sets: build, look up by `LinkId` and side, remove | A retained owner inside `PhysicsStepSystem`, beside `RigidBodyBinding` | Not a component, not saved, not cooked. Plain values across the physics boundary. |
| When to build and remove | The system that already reads `ResolvedLinks::Transitions()` for traversal | Built when a link becomes active and both zones are in Physics; removed when it stops being active or either zone leaves Physics. |

### 7.3 Reach and limits

The reach is the aperture's bounds grown by a named margin: the largest shape that may
use the set plus one tick of its travel. Something larger does not use the set
(section 2.3). Start from the character profiles and measure before fixing it.

| Limit | Past it | Reported |
|---|---|---|
| Triangles in one set | The set is not built; the link refuses crossings by name and is a solid wall | Logged once per link, counted |
| Sets alive at once | At most two bodies per active link with both zones in Physics, taken from `PhysicsWorldConfig::MaxBodies`, which gameplay bodies share; no link cap exists | When the world has no body left, that link's build fails, both its sets are dropped, the link is a solid wall and refuses crossings by name, and the failure is counted (`BuildFailures`) and logged once per link |

Both go in `docs/physics/` with a boundary test each.

### 7.4 Lifetime

- A link becoming active builds both sets. Until they exist the link refuses
  crossings with a named refusal and both walls are solid.
- A set is rebuilt when a solid static body is made or removed inside its reach: a zone
  entering or leaving Physics, or a collider made or destroyed during play. A link
  nowhere near the change is left alone.
- Removing a set while something uses it: the user returns to the level's static
  geometry that tick, as when a link is invalidated under a straddler (`02`, section
  3.9).
- Teardown removes every set before the physics world.

### 7.5 Cost

The build runs once per link activation: one triangle query per side, one cut, one
mesh build. Measure it for the portal demo and for a link placed during play. If it
exceeds the frame budget, the cut and the mesh data move to `AsyncTaskQueue` as plain
values and the body is created at `FramePhase::DrainAsyncTasks`; the link refuses
crossings until then. Nothing is paid per tick, and nothing at all with no active
link.

The cook may later run the same builder ahead of time for authored links if level
loads measure slow. That is a cache of this path, never a second one.

### 7.6 Consumers

- **Characters (Stage 6C).** The move request names a set; the mover's body filter
  swaps the level's static geometry for it (`02`, section 3.5).
- **Bodies (Stage 7).** A body overlapping the prism collides with the set in place of
  the level's static geometry. This needs a per-body choice of static collision in
  the facade; shape it as that, not as a portal rule. `docs/plans/physics-overhaul.md`
  Stage 1f builds it.
- **Coupled bodies (Stage 11).** Unchanged for static geometry; coupling adds the far
  representation for moving things (section 6.3).
- **Links made during play (Stage 15).** A link made at run time becomes active like
  any other and its sets are built by the same transition.

### 7.7 Tests

- The cut, table-driven: triangles wholly in front, wholly in the prism, across the
  plane, across a rectangle edge, across a corner; no triangle lost or doubled; area
  conserved outside the prism.
- A set for a flush wall: the wall beside the opening is solid, the opening is open,
  the far floor is where the mapping puts it.
- Sets appear when a link becomes active and go when it stops; none exists for an
  inactive link; a link without sets refuses by name.
- The triangle cap at its boundary.
- Character traversal tests are in `02`; body tests are in section 2.6.
- `physics_isolation` passes.
