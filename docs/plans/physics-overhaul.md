# Physics Overhaul

Status: proposed execution plan, revision 1 (2026-12-15). Read at `c70bc1f76`.
Nothing here is built. Each stage lands as its own branch and pull request.

This plan fills out Sencha's physics system so that levels, gameplay, portals and
networking stop working around it. It covers five stages:

1. Determinism switch and the core physics API.
2. Collision channels.
3. Level collision: collision view, clip brushes, surface materials.
4. Body replication and character-versus-body rules.
5. Collision for imported props.

Words used here: a **stage** is one of the five above. A **channel** is a named kind
of thing that collides (World, Prop, Character, Shot, Sight). A **filter** is the pair
of channel sets a body or query carries. The **facade** is the backend-free API in
`engine/include/physics/`. The **firewall** is the rule that Jolt appears only inside
`engine/src/physics/` and `engine/src/assets/cook/CollisionShapeCook.cpp`.

## 1. Decisions already made

| Decision | Reason |
|---|---|
| Stay on Jolt 5.5.0. Do not adopt Box3D. | Box3D's only release is v0.1.0 (2026-06-30), which its author calls alpha. Its FAQ says it has no rollback determinism and it documents no snapshot API. It supports 64-bit desktop only. Jolt already has contact listeners, constraints, collision groups, state save and restore, and a cross-platform determinism switch, none of which Sencha uses yet. Revisit when Box3D reaches 1.0. |
| Keep the firewall strict. | It is what makes a backend swap possible later. Jolt is in 15 files today. |
| Channels are 32-bit masks in a Jolt group filter, not packed into object layers. | `ObjectLayerPairFilterMask` splits the object layer in half: 8 group bits and 8 mask bits at the default 16-bit width, 16 and 16 at 32-bit (`Jolt/Physics/Collision/ObjectLayerPairFilterMask.h:21`). That also tangles channels with the static and moving broadphase split. |
| Channel names are defined by the game, with engine defaults. | Different games need different kinds of blocker. The engine ships World, Prop, Character, Shot, Sight. |
| Whole-world rollback stays a non-goal. Rewinding a subset of bodies is also rejected. | `docs/plans/networking.md` already rejects whole-world rollback. Jolt steps the whole world, so rewinding a few bodies against an un-rewound world breaks contact caches, sleeping and portal twins. |
| Clients do not simulate replicated bodies. | Lag makes a client's simulation diverge whatever the determinism. Clients drive replicated bodies from interpolated server state. |
| No snapshot and restore of the physics world in the facade. | No consumer needs it. Add it when one does (kill cam, fuzzing). |
| The cook does no automatic simplification of collision. | Designers end up fighting geometry they did not author. Simplification is a per-brush choice. |

## 2. Rules for whoever implements a stage

These apply to every stage. They restate repository rules where physics work is most
likely to break them.

- **Firewall.** No `#include <Jolt/...>` and no `JPH::` outside the two allowed
  places. ctest `physics_isolation` enforces it. If an addition cannot be expressed
  without leaking a Jolt type, stop and report.
- **The facade is not a mirror of Jolt.** Add a function when a named consumer needs
  it. Give it backend-free types (`Vec3d`, `Quatf`, `EntityId`, `PhysicsBodyId`).
- **Search before writing a helper.** Grep `engine/` and `editor/` by verb first. One
  mechanism per job.
- **Existing content must behave the same** unless the stage says otherwise. Each
  stage lists its behaviour changes; anything else is a bug.
- **Determinism.** Never iterate an unordered container to produce physics input or
  output. Sort by entity or body id. Never call a platform maths function
  (`std::sin`, `std::pow`) on a value that feeds the step; see Stage 1a.
- **Tests.** Every facade addition gets a test in `test/physics/` that fails without
  it. Run new tests alone as well as in their suite. Run `physics_tests`,
  `level_cook_tests`, `editor_tests` and `brush_tests` as relevant, and ctest
  `isolation|layering|kyusu_batch`, serially. No GPU goldens and no full runtime suite
  unless the owner asks.
- **Versions.** A change to a replicated or saved component, the module ABI, the
  network protocol, the scene format or a cook step's output bumps the matching
  version, as the repository's existing rules require. Loss Function must be updated
  in step.
- **Docs.** Update `docs/physics/*.md` when behaviour changes. Remove a
  `docs/deferred.md` entry when a stage resolves it.
- **Measure before and after** with the benchmarks in `docs/physics/benchmarks/` when
  a stage touches the step or filtering.

## 3. What exists today

Verified by reading the code at `c70bc1f76`.

| Area | Today | Where |
|---|---|---|
| Size | 59 files, about 5,900 lines; tests 28 files, about 7,000 lines | `engine/include/physics`, `engine/src/physics`, `test/physics` |
| Backend | Jolt 5.5.0 by FetchContent, single-threaded job system, 16 MB temp allocator | `engine/CMakeLists.txt:953-980`, `PhysicsWorldImpl.h` |
| Determinism | `CROSS_PLATFORM_DETERMINISTIC OFF`. AVX2 and FMADD left at Jolt's defaults. Promised for one binary on one machine only | `engine/CMakeLists.txt:971`, `docs/plans/networking.md:60-69` |
| Tick | 60 Hz fixed. Logic, then body step (one collision step), then character movers, link traversal, sensor overlaps | `EngineFramePhases.cpp:864-913`, `PhysicsStepSystem.cpp:36-49`, `PhysicsRegistration.cpp` |
| Layers | Static, Moving, Character, Trigger, LocalCollision, CharacterBody, with a hard-coded pair table | `engine/src/physics/PhysicsLayers.h` |
| Body layer | Derived from motion and `IsTrigger`. Not authorable | `RigidBodyBinding.cpp:18-24`, `components/Collider.h` |
| Queries | Can include or skip triggers and characters, ignore listed entities, and name one local collision set | `PhysicsQueries.h:50-57`, `PhysicsQueries.cpp:74-104` |
| Characters | `CharacterVirtual`. Meets static, moving and trigger bodies. Bodies pass through characters; characters pass through each other | `CharacterMover.cpp:63-138`, `docs/deferred.md:513-527` |
| Facade | Add and remove body, transforms, velocities, gravity scale, wake, static triangle collection, driven-pose lock | `PhysicsWorld.h:89-165` |
| Not in the facade | Impulses, mass and inertia, centre of mass, friction and restitution, motion quality, contact events, per-pair exclusion, joints | |
| Static collision | One triangle mesh per cook cell, joined into one compound body per zone. All triangles carry material 0 | `ZoneCollisionLoader.cpp`, `CollisionShapeCache.cpp`, `CollisionShapeCook.cpp:37` |
| Props | Imported meshes get a hand-fitted box, sphere or capsule only | `docs/editor/level-design.md:244`, `StaticCollisionGeometry.h:20` |
| Network | Only the local pawn's character is predicted and replayed. `RigidBody` is saved but not replicated; `LocalTransform` replicates and interpolates. `SyncFromPhysics` overwrites `LocalTransform` for awake dynamic bodies | `prediction/PawnStateReplay.h`, `TransformComponents.h:30-31`, `RigidBody.h` |
| Portals | Links and apertures work for characters, rays and projectiles. Each active aperture has a local collision set on a layer nothing meets unless a mover or query names it. Bodies do not use it yet | `docs/physics/local-collision.md`, `LocalCollisionSets.h`, `StaticCollisionFilter.h` |

Stale lines found while reading, to fix in Stage 1: `docs/plans/networking.md:222-223`
says no determinism test exists for physics (three do); `docs/plans/engine-roadmap.md:87`
says "PhysicsScene per registry"; `docs/cards/physics.md` quotes an old size.

## 4. How this meets the portal plan

`docs/plans/spatial-portals/04-crossing-entities-and-rigid-bodies.md` section 4 lists
the physics additions that portal Stage 9 needs. Stage 1 of this plan builds that
list once, for every consumer. The list in that section is Stage 1's acceptance list.

| Portal need | Built in |
|---|---|
| Impulses, mass and inertia, motion quality, contact hook, per-pair exclusion, a body sharing a shape without an entity | Stage 1c to 1e |
| Solved impulse readout | Not available per contact from Jolt 5.5.0. Stage 1d gives an estimate, and a dynamic body's whole solved impulse follows from its change in velocity (`docs/physics/rigid-bodies.md`, "The impulse is an estimate") |
| A per-body choice of static collision for rigid bodies (portal Stage 7) | Stage 1f |
| A bilateral transform constraint between two bodies | Stage 1e supplies an ordinary fixed constraint. A constraint across a rotated aperture is not a stock joint and stays with portal Stage 10 |
| "Migration between active zones never recreates a body" | Unchanged. Every stage must keep `PhysicsPartitionMigrationTests` passing |
| "Identical input gives identical ordered traces" | Stage 1a and the ordering rule in section 2 |

The owner decided on 2026-12-15 that this plan owns portal Stage 9. The portal
documents are amended from the portal side; this plan does not edit them. The
conditions the portal work set for Stages 3c and 4 are written into those sections.

Two portal interactions need care and are called out again in their stages:

- **Channels at an aperture (Stage 3).** Once static collision is split by filter, a
  local collision set must keep each triangle's filter, so a clip next to an aperture
  still blocks only what it blocked.
- **Tick order (Stage 4).** Characters move after the body step today. Once bodies and
  characters push each other and portal twins sync, that order has to be decided on
  purpose.

## 5. Stage 1: determinism switch and core API

Goal: every later stage, and the portal work, has the physics functions it needs, and
the step gives the same result on every platform we ship.

Build as six pull requests in this order. Each stands alone.

### 1a. Cross-platform determinism

**Done** (pull request #275). Linux Debug and Release and the Windows CI job all give
the committed trace hash. No 600-body
benchmark existed; the cost was measured with `scripts/bench_sensors.sh` and is
recorded in `docs/physics/rigid-bodies.md`, "Determinism". The stale lines in
section 3 are fixed.

- In `engine/CMakeLists.txt`, set `CROSS_PLATFORM_DETERMINISTIC ON`. Read
  `Build/CMakeLists.txt` in the Jolt source to see which instruction-set options that
  switch changes, then set every `USE_*` option explicitly so no machine picks its own
  default. Record the chosen set in a comment of at most three lines and in
  `docs/physics/rigid-bodies.md`.
- Audit the code that feeds the step for platform maths and unordered iteration:
  `RigidBodyBinding.cpp`, `PhysicsStepSystem.cpp`, `CharacterMover.cpp`,
  `CharacterMoverPool.cpp`, `LocalCollisionSets.cpp`, `PhysicsRelocation.cpp`.
- Add `PhysicsWorld.TraceHashIsStable` in `test/physics/`: a scripted scene (stacked
  boxes, a rolling sphere on a triangle mesh, a sleeping body woken by a hit), run for
  600 ticks, hashing every body's position, rotation and velocities each tick. Commit
  the expected hash. The same hash must come out on Linux and Windows.
- Measure the step cost before and after with the existing 600-body benchmark. Jolt's
  documentation puts the switch at about 8%; record the measured number.

The claim after this stage: **the body step gives bit-identical results for identical
inputs on every supported platform.** It is not a claim that the whole game is
deterministic across platforms; game code has its own floating-point maths.

CI runs the hash check on Linux and Windows for every Sencha pull request. Loss
Function's CI still fails at configure (FreeType), so check that repository locally.

### 1b. Kinematic bodies report their velocity

**Done** on `claude/physics-kinematic-velocity`. The bug was real: a character on
a moving kinematic platform stood still while it slid away. Kinematic bodies now
move with `MoveKinematic`; teleports, placements and snaps set the pose with no
velocity (`docs/physics/rigid-bodies.md`, "Kinematic bodies").

The bug as first described: kinematic bodies are moved with a position set
(`RigidBodyBinding.cpp:282-285`), which gives the body no velocity, while a character
standing on one reads the ground velocity from Jolt (`CharacterMover.cpp:152`).

- First write a test: a character stands on a kinematic platform that moves at a
  constant speed; the character must be carried at that speed.
- If it fails, move kinematic bodies with Jolt's `BodyInterface::MoveKinematic`
  (target pose and the tick's dt) inside the sync. Teleports keep using the position
  set.
- If it passes, record why in the pull request and close this item.

### 1c. Mass, impulses, material, motion quality

**Done** on `claude/physics-mass-impulses`: impulses, mass properties, motion quality
and surfaces are in the facade and authorable, at Jolt's defaults, so existing content
and the trace hash are unchanged (`docs/physics/rigid-bodies.md`, "Impulses and mass").

Add to `PhysicsWorld`, each with a test:

| Function | Notes |
|---|---|
| `ApplyImpulse(body, impulse)`, `ApplyImpulseAt(body, impulse, worldPoint)`, `ApplyAngularImpulse(body, impulse)` | Wake the body. No-op on static and kinematic bodies |
| `GetMassProperties(body)` returning mass, inverse mass, centre of mass in world space, inverse inertia in world space | Backend-free struct |
| `SetMotionQuality(body, Discrete or Swept)` and a field on `BodyDesc` | Swept maps to Jolt's `LinearCast` |
| Friction and restitution on `BodyDesc`, with setters | Defaults must equal Jolt's current defaults so nothing changes |

Authoring: add `friction`, `restitution` to `Collider` and `motion_quality` to
`RigidBody` as ordinary reflected fields with tooltips. Do not add a component.

### 1d. Contact events and the contact hook

**Done** on `claude/physics-contacts`: `PhysicsWorld::ContactEvents` reports one event per
touching pair and `SetContactPredicate` rejects contacts one by one, but the impulse is an
estimate, not the solved value (`docs/physics/rigid-bodies.md`, "Contact events").

One Jolt `ContactListener`, owned by `PhysicsWorldImpl`. Two facade features on it:

- **Contact events.** After `Step`, `PhysicsWorld` exposes the tick's contacts as a
  span of backend-free records: both entities, world point, normal, whether the
  contact began, persisted or ended, and an estimate of the normal impulse. Jolt
  5.5.0 calls its listener before the solver runs and has no public call that returns
  the solved impulse afterwards. Bodies opt in with a flag on `BodyDesc`; unflagged
  pairs produce no records. Sort the records by (first entity, second entity, point,
  body ids) before exposing them, so the order never depends on Jolt's internal
  order.
- **Contact hook.** A caller-supplied predicate that accepts or rejects a contact
  before it is solved, given both entities, the point and the normal. It runs inside
  the step, so it must be pure and must not touch the world. Document that on the
  type. Map it to `OnContactValidate`. Check in the Jolt source what position data
  `OnContactValidate` receives (`inBaseOffset` plus the `CollideShapeResult`); portal
  document `02` section 3.5 records a limit here and the hook must not promise more
  than Jolt gives. Jolt keeps the answer while two bodies stay within 1 mm and 2
  degrees of each other, so a predicate whose answer changes acts only once they move
  or wake.

Shape both so that surface identity on hits (`docs/deferred.md:2211`) and
character-versus-body contacts (`docs/deferred.md:513`) add a consumer later without
reopening the design.

Sensors keep their query-based path (`SensorShapeQuery.cpp`). Do not move them onto
the listener in this stage.

### 1e. Per-pair exclusion, shape-sharing bodies, fixed constraint

**Done** on `claude/physics-pair-exclusion`: exclusions and the fixed constraint are in
the facade, and a body left without an entity reads as having none. Exclusion is a Jolt
`GroupFilter` and not the validate step first planned, whose kept answer would leave a pair
at rest as it was (`docs/physics/rigid-bodies.md`, "Pairs that pass through each other").

- `ExcludePair(bodyA, bodyB)` and `IncludePair`. Each body in an excluded pair carries a
  group filter listing its partners (`BodyPairFilter`), which Jolt asks of every candidate
  pair before it reads kept contacts. Removing either body removes its pairs. The group's
  two ids stay free for Stage 2's channels, whose rule belongs in the same filter class.
- `AddBody` already takes a `CollisionShapeHandle`. Confirm that two bodies can share
  one cached shape and that a body can be created with no entity in its user data;
  add tests. Fix `HitSource` if it assumes every body has an entity.
- `AddFixedConstraint(bodyA, bodyB, bInA)` returning a
  `PhysicsConstraintId`, on Jolt's `FixedConstraint`. It shares
  `RemoveConstraint` and `IsConstraintValid` with the driven-pose lock. Leave the
  driven-pose lock as it is.

### 1f. Per-body static collision source

**Done** on `claude/physics-static-sources`, and not in the validate step first planned: Jolt
keeps that answer while two bodies rest, so a change would not reach a body at rest, and
every body near an aperture would pay for a narrow test against its set. A body at a set has
its own object layer, and `BodyPairFilter` says which set it meets
(`docs/physics/rigid-bodies.md`, "Static collision").

Before it, only character movers and queries could name a local collision set
(`StaticCollisionSource`, `PhysicsTypes.h`).

- Add `SetBodyStaticCollision(body, StaticCollisionSource)`; default is the level's
  static geometry.
- A body with the default source meets no local set; a body naming a set meets neither
  ordinary static bodies nor any other set. Removing the set leaves its bodies meeting
  nothing static until they are given another.
- Bodies, movers and queries share one rule for which set is met, `MeetsLocalSet` in
  `StaticCollisionFilter.h`.

Stage 1 is done when every row of portal document `04` section 4 has a function and a
test, save the solved impulse readout Jolt does not offer (1d), the trace hash is
committed, and existing suites pass unchanged.

## 6. Stage 2: collision channels

Goal: what collides with what is data, on bodies and on queries.

### Model

```cpp
// engine/include/physics/PhysicsTypes.h
struct CollisionFilter
{
    uint32_t Is = 0;     // channels this body or query is on
    uint32_t Meets = 0;  // channels it responds to
};
```

Two things meet when each is on a channel the other responds to:

```
meets(a, b) = (a.Is & b.Meets) != 0 && (b.Is & a.Meets) != 0
```

This one rule covers clips. A clip that stops characters and props but not shots is
on World and meets Character and Prop. A shot query is on Shot and meets World, so
the first half passes, but the clip does not meet Shot, so the pair is rejected.

### Channels and profiles

- Bits 0 to 7 belong to the engine: World, Prop, Character, Shot, Sight, and three
  reserved. Bits 8 to 31 are the game's.
- A game names its channels in its project settings. Find how the project file
  already declares other named lists and follow that; do not add a second format.
- A **profile** is a named filter (for example "Prop", "Debris", "Player Clip"). The
  engine ships profiles that reproduce today's behaviour; the game adds its own next
  to its channels.
- `Collider` gains one reflected field, `profile`. Empty means "derive it as today":
  Static motion gives the World profile, Dynamic and Kinematic give Prop.
  `IsTrigger` stays a separate boolean; a sensor still needs a filter to say what it
  senses.
- `PhysicsQueryFilter` gains a `CollisionFilter`. Its defaults reproduce today's
  queries. `IncludeTriggers` and `IncludeCharacters` stay and are applied as well.
- `CharacterController` gains a `profile` the same way, defaulting to Character.

### Backend

- Object layers shrink to what the broadphase needs: Static, Moving,
  MovingAtLocalCollision, Trigger, LocalCollision, CharacterBody, and the Character query
  layer. Their pair table
  stays as the coarse first test.
- Each body carries a Jolt `CollisionGroup` whose `GroupID` holds `Is` and whose
  `SubGroupID` holds `Meets` (both are `uint32`, `CollisionGroup.h:24-25`). The rule
  above goes in `BodyPairFilter` (Stage 1e): a body excluded from others keeps its own,
  and every other body shares one that excludes nothing.
- Confirm in the Jolt source where the simulation consults the collision group for a
  body pair, and that it does so before the narrow test. If it does not, stop and
  report.
- Queries and `CharacterVirtual` do not consult collision groups. Apply the same rule
  in `QueryBodyFilter` (`PhysicsQueries.cpp`) and in the mover's body filter
  (`StaticCollisionBodyFilter`, `CharacterMover.cpp:128-138`) by reading the body's
  group under lock. Put the rule in one inline function and call it from all three
  places.
- The static source from Stage 1f stays separate from channels. A body has a filter
  and a static source; neither stands in for the other.

### Tests and done condition

- A table test that walks every pair of today's layers and asserts the default
  profiles give the same answer as the old pair table. Write it against the old table
  before deleting the table.
- A custom channel defined by a test game blocks only what it says.
- A ray on Shot passes a body that does not meet Shot and hits the one behind it.
- A character with a profile that does not meet a body's channel walks through it.
- Existing suites pass with no content changes. `CollisionLayer` in the public API is
  removed, or kept only as named default profiles; nothing outside physics may switch
  on it afterwards.

Behaviour change: none for existing content.

## 7. Stage 3: level collision

Goal: a designer can see collision, smooth a busy wall with a clip, and get the right
footstep on any surface.

### 3a. Collision view in Kyusu (build this first)

- A viewport mode that draws the collision the cook would produce, coloured by
  filter, over or in place of the render geometry.
- Source: the collision stream the cook already builds
  (`CookBrushStreams` in `editor/level_editor/src/document/BrushCookInput.{h,cpp}`), produced from the
  live document. Do not read cooked files and do not rebuild the triangle logic.
- Search `editor/level_editor/src/workspace/` for the existing overlay drawing
  (`PartitionOutline` is one) and extend that mechanism.
- The same mechanism should carry the cleanup-group colour view that was left unbuilt
  in pull request #272. Design the mode switch so that view is one more entry.
- An on-demand snag highlight: ledges shallower than the character's step height
  that stick out of a wall at body height, and gaps narrower than the capsule. It is a
  highlight in this view, not a cook warning; real levels are full of intended sills.

### 3b. Clip brushes

- `BrushCookSettings` (`editor/level_editor/src/document/BrushComponents.h`, key
  `brush_cook`, chunk `BCOK`) gains `Blocks`: the profile the brush's collision is
  baked with. Default is the World profile, which meets everything. It is editor-only
  like the rest of the component.
- A clip brush is a brush with Visible in game off and a `Blocks` profile that leaves
  out Shot and Sight. Ship that as a one-click preset in the inspector. There is no
  clip brush type.
- Collision choices keep today's meaning: As drawn, Box, Hull, None.
- Cook: group each cell's collision triangles by filter and bake one blob per cell
  per distinct filter. The cell record in the `.smap` carries the filter. Bump the
  Collision and Navigation cook step versions in `CookGraph.cpp`.
- Load: `LoadZoneCollision` joins a zone's cells per filter, giving one static body
  per zone per distinct filter. Most levels will have two or three.
- Navigation reads only cells whose filter meets Character
  (`StaticCollisionGeometry.h` is the shared source; change it there).
- A new cook diagnostic when a brush's `Blocks` names a profile the project does not
  define.

### 3c. Channels at an aperture

The local collision set for an aperture is built from static triangles gathered by
`PhysicsWorld::CollectStaticTriangles` (`PhysicsWorld.cpp:535`). After 3b those
triangles come from bodies with different filters.

- `SourcedTriangles` must carry each triangle's filter.
- Build one local set body per distinct filter at an aperture, and let a
  `StaticCollisionSource` name the aperture's group of sets, not one body.
- Extend `MeetsStaticCollision` to accept any set in the named group; do not write a
  second rule. A body's pair filter (Stage 1f) must accept every set in the named group
  and still reject the sets of every other aperture.
- The limits in `docs/physics/local-collision.md` (Limits) are per aperture today and
  stay per aperture: they cap the total across all of an aperture's sets. An aperture
  over its limit keeps its World-channel set and drops the others first. Log that
  once, then by count.
- Tests, agreed with the portal work:
  - A clip that stops only characters, placed against an aperture, stops a character
    and lets a ray through, on both sides.
  - A body or character already standing in the aperture when its sets are rebuilt
    keeps colliding, with no gap of one tick.

### 3d. Surface materials

- Resolves `docs/deferred.md:2211`. Read that entry first.
- A game names its surface types (concrete, metal, flesh) the same way it names
  channels. A material asset states its surface type.
- The cook writes each collision triangle's surface type as its Jolt material index,
  replacing the constant 0 in `CollisionShapeCook.cpp:37` and
  `CollisionShapeCache.cpp:50`. Check Jolt's limit on materials per mesh shape before
  designing the mapping; a cell that exceeds it needs a cook diagnostic, not silent
  loss.
- Ray and sweep hits report the surface type. A clip face has no material, so a
  footstep query that lands on a clip repeats the query on Shot's filter to find the
  drawn surface beneath it. Provide that as one facade function.

Behaviour changes in this stage: levels re-cook collision and navigation once.
Nothing else changes until a designer sets `Blocks`.

## 8. Stage 4: replication and character-versus-body rules

Goal: props look right for every player, and characters and props affect each other
by stated rules.

Begin this stage by writing its decisions into this section and getting the owner's
agreement, because it changes the tick order.

### Replication

- `RigidBody` gains a field saying who simulates it: **Authority** (the server
  simulates, clients follow) or **Local** (each machine simulates its own; for debris
  and other cosmetic bodies that do not affect play).
- For Authority bodies the server replicates pose (already through `LocalTransform`),
  linear and angular velocity, and the sleep flag.
- On a client, an Authority body is not simulated. It is created as a kinematic body
  and moved to the interpolated pose with the kinematic move from Stage 1b, so a
  character standing on it or pushed by it gets the right surface velocity.
- `SyncFromPhysics` must not write `LocalTransform` for such a body. That closes the
  unaddressed conflict between a client's own simulation and arriving transforms.
- Bump the network protocol version.

### Characters and bodies

- Start one-way: a character pushes a prop by applying an impulse at the contact,
  scaled by a push strength on `CharacterController`. Props block characters as they
  do today.
- Props striking characters (a thrown crate knocking a player) is reported through
  the Stage 1d contact events as a gameplay event. The mover does not get shoved by
  the solver. Two-way solver coupling with `CharacterVirtual` produces jitter and
  exploits; do not build it without a concrete gameplay rule that needs it.
- Characters block characters through Jolt's `CharacterVsCharacterCollision`,
  resolving `docs/deferred.md:513-527`. Remote characters are interpolated, so the
  local predicted character treats them as moving obstacles.
- During prediction replay, bodies stay at their present state. Document it as a
  known limit in `docs/plans/networking.md`.

### Tick order

Today: logic, body step, character movers, link traversal, sensors. With pushes and
portal twins, a character's push lands one tick late and a twin syncs one tick late.

- Write down the candidate orders and what each delays by a tick.
- The order must stay a single serial pass. No iterating to convergence.
- Whatever order is chosen must keep these, agreed with the portal work:
  1. Link traversal runs after every system that moves a body or character in the
     tick, so a crossing is decided against the final pose of the tick that caused
     it. Today's order meets this.
  2. Portal Stage 10's twin or proxy resync runs after traversal and before the next
     body step, so a twin is never a whole step behind its body.
  3. When a body changes its static collision source (Stage 1f) because it entered
     or left an aperture, the change takes effect before the body step that needs it.
- Add a test per rule: platform carry, a push, and a crossing in the same tick. The
  last means a character pushes a prop that crosses a link in that same tick:
  traversal sees the pushed pose, and serial and parallel workers give the same
  trace.

### Cross-platform check

Extend the Stage 1a trace hash to a scene with a character pushing a prop through an
aperture, and run it on every platform.

## 9. Stage 5: collision for imported props

Goal: an imported model collides as its shape, without hand-fitting a box.

- Makes the forecast collision shape asset real (`docs/assets/pipeline.md:833-852`).
  Read that section first.
- The importer reads authored collision from the model by a naming rule on its nodes.
  Decide the rule with the owner before building; do not copy another engine's rule
  by default.
- Static props: authored triangles join the zone's static collision through the
  shared source in `StaticCollisionGeometry.h`, so navigation and the collision view
  get them for free.
- Moving props: one or more convex pieces as runtime convex hull shapes in a
  compound. This adds runtime convex hulls to `CollisionShapeCache`; the cook's
  `CookConvexHullTriangles` already wraps Jolt's hull builder and is the place to
  share from.
- Mass, centre of mass and inertia come from the shape unless `RigidBody.Mass` is set.
- With no authored collision, a mesh keeps today's behaviour: none until a primitive
  `Collider` is added. No automatic hulls.

## 10. Not in this plan

- Adopting or forking Box3D.
- Rollback or re-simulation of rigid bodies, whole or partial.
- A snapshot and restore function for the physics world.
- Running Jolt on more than one thread. It is possible later and Jolt is
  deterministic across thread counts, but it is its own measured piece of work.
- Ragdolls, vehicles, soft bodies, cloth.
- Grates as a brush type. After Stage 3 a grate is a brush whose `Blocks` profile
  leaves out Shot and Sight, visible in game.
- The constraint between a body and its twin across a rotated aperture (portal
  Stage 10).

## 11. Stop and report when

1. A facade addition cannot be written without a Jolt type in a public header.
2. The trace hash differs between two platforms and the cause is not found in a day.
3. The cross-platform switch costs more than 15% on the 600-body benchmark.
4. Jolt does not consult collision groups before the narrow test (Stage 2).
5. A stage would change how existing content behaves beyond what its section lists.
6. A change here would force a change in the portal plan's merged code.

## 12. Sources

- Box3D repository, FAQ and releases: `github.com/erincatto/box3d`, read 2026-12-14.
- Jolt 5.5.0 source as fetched into `build/_deps/joltphysics-src`.
- Design review with Gemini, 2026-12-14: stage order, channels in a group filter,
  and the rejection of partial re-simulation came out of that review.
