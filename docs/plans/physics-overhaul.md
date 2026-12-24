# Physics Overhaul

Status: execution plan, revision 2 (2026-12-17). Stage 1 is built and merged. Revision 2
adds joints and vehicles (Stages 6 to 8) and corrects Stage 2, read at `edb8b4c48`; the
rest was read at `c70bc1f76`. Each stage lands as its own branch and pull request.

This plan fills out Sencha's physics system so that levels, gameplay, portals and
networking stop working around it. It covers eight stages:

1. Determinism switch and the core physics API.
2. Collision channels.
3. Level collision: collision view, clip brushes, surface materials.
4. Body replication and character-versus-body rules.
5. Collision for imported props.
6. Joints: doors, chains, pulleys, and carrying.
7. Vehicles on one machine.
8. Driving over a network.

Order of work: the cleanliness checks (section 2), then 2, 6 (6a to 6d), 7, 6e, 6f, 6g, 4, 8. Stages 2, 6 and 7, with the portal plan's own work, give the
single-player physics playground. Loss Function's multiplayer modes need 4 and 8. Stages 3
and 5 fit anywhere after 2.

Words used here: a **stage** is one of the eight above. A **channel** is a named kind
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
| Whole-world rollback stays a non-goal. Rewinding a subset of bodies is also rejected. | `docs/plans/networking.md` already rejects whole-world rollback. Jolt steps the whole world, so rewinding a few bodies against an un-rewound world breaks contact caches, sleeping and portal twins. This is about the main world. Stage 8 rewinds a separate small one, reset whole each time, which touches none of those. |
| Clients do not simulate replicated bodies. | Lag makes a client's simulation diverge whatever the determinism. Clients drive replicated bodies from interpolated server state. One exception, decided by the owner on 2026-12-17: a client predicts the vehicle it is driving, in a separate small physics world (Stage 8). Stage 4 does the same for what a player on foot pushes, agreed on 2026-12-23. |
| No snapshot and restore of the physics world in the facade. | No consumer needs it. Add it when one does (kill cam, fuzzing). Stage 7 adds save and restore for one vehicle's state, which is not that. |
| Vehicles are required, and are designed for multiplayer from the start. | The playground is single player, but Loss Function's multiplayer modes will have vehicles. Owner, 2026-12-17. |
| Code that assumes one physics world or a walking pawn is rewritten first, not worked around. | Owner, 2026-12-17. Stage 8 lists the four places (8b to 8e). |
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

### Cleanliness checks

Built first, as one pull request before Stage 2, so every later stage is held to them.
They are scripts in `scripts/` run by ctest or by the reviewer, as the layering checks
are. Numbers below were measured on `edb8b4c48`. What was built, how to run each check
and the proof results are in [`docs/code-checks.md`](../code-checks.md); where it
differs from this section, it says so below.

| Check | Catches | On a hit |
|---|---|---|
| Layering and confinement | Code reaching across a boundary | Fails |
| Special cases | Generic code that knows a specific thing | Fails for named types, lists the rest |
| Complexity | Functions doing too much | Fails only if the change made it worse |
| Function catalogue | A mechanism written twice | Lists candidates for a reviewer to judge |

None of them proves a design is clean. The first two guard decisions already made, so
they carry the most weight; the last two say where to look.

**Layering and confinement.** Extend `check_engine_layering.sh`; do not write a second
script. Rules to add, each in the pull request that creates the thing it guards:

- `physics/` includes nothing from `prediction/` or `net/`, which holds today. `net/`
  includes nothing from `prediction/`, which holds, and nothing new from `physics/`: its
  one include today is `CharacterController.h`, in `NetZoneStreaming.cpp`.
- `PhysicsWorld` is constructed only by `PhysicsStepSystem`, the predictor and tests.
  Built: the editor's animation and particle previews each construct a standalone
  world too, so the rule names them; the predictor joins the list when it exists.
- The predictor is named only in `prediction/` and at its one call site in `app/`.
- A configuration without the predictor builds and passes its tests.

**Special cases.** In this engine a special case is rarely inheritance: `dynamic_cast`
appears once in `engine/`. It is generic code asking about one component. So:

- `Vehicle`, `VehicleControls` and `VehicleState` may be named only in an allowed list of
  directories, as the firewall does for Jolt. `RigidBodyBinding` or `PawnStateReplay`
  naming `Vehicle` fails.
- List, for the reviewer: new `dynamic_cast`s, a new `bool` parameter that picks between
  two behaviours, the same enum switched on in more than one place, and an override that
  does nothing. Built as `report_special_cases.py`; the named-type rule goes in
  `check_engine_layering.sh` with the vehicle types.

**Complexity.** Cyclomatic complexity from `lizard`, which `docs/cards/` and Codacy
already use.

- A new function stays at 15 or under. A function already over 15 may not rise.
  Built over `editor/` as well, against a committed baseline keyed by file and name.
  Without lizard installed the ctest reports skipped; CI installs a pinned copy.
- There is no limit on the tree as a whole: 347 of 10,524 engine functions are over 15
  now. `physics/` has 7 and `prediction/` 2, one of them `ReplayPawnState` at 19, which 8b
  splits.
- A count can be lowered by cutting a function into pieces only it calls. That is not an
  improvement, and the reviewer should say so.
- clang-tidy's cognitive complexity weighs nesting and reads closer to how hard code is to
  follow. Report it for changed files; do not fail on it.

**Function catalogue.** One script lists every function in `engine/` and `editor/` with
its file, normalised signature (parameter types sorted, names, references and `const`
dropped), return type, body shape (names replaced by a placeholder) and the functions it
calls. It then groups them three ways, because each finds what the others miss:

| Grouped by | Finds | Trial result |
|---|---|---|
| Body shape | Copies with the names changed | 221 groups across files |
| Signature and return type | The same question answered by different code | 214 groups of 2 or more parameters |
| Calls, weighted toward rare ones | The same procedure with different types | 255 pairs over half alike |

A throwaway trial on `ctags` output and plain text took under ten seconds for 14,815
functions, with no build. It found real duplicates:

- `FindEither`, identical in five config files, with its `ReadBoolEither` beside it.
- `FindZoneHeader` written again in `DockRoute.cpp`, `PartitionOutline.cpp` and, with one
  extra condition, `ZoneGraph.cpp`. The bodies differ, so only the signature finds it.

It also lists things that are meant to match, such as every tool's `OnHover`. And the
`ZoneGraph.cpp` one rejects zones with no bounds, so merging it blindly would change what
it does. It therefore never fails a build. Use it three ways:

1. **Before writing a function**, ask it for functions with that signature. This is the
   rule "search before writing a helper" made quick, and prevents more than a later scan.
2. **On a change**, list only groups that contain a function the change added or edited.
3. **At review**, the reviewer gets that short list with both bodies and answers for each:
   same mechanism, or why not. An accepted pair is recorded with its reason so it is not
   raised again.

Prove it before trusting it: run it on the commit before each duplicate the owner's
2026-12-11 audit found (`Overlap` against `Aabb3d::Intersects` among them) and record how
many it lists. If it misses most, improve it or drop it. Parsing with Clang, which
`tools/component-codegen` already links, is the next step only if plain text is what
made it miss.

Built and proved: the duplicates written that day were fixed before they were
committed, so they were rebuilt from the session's own file writes, and the older
copies the audit removed were run at the commits that added them. It lists five of
the nine audit items and all seven older copies; the misses are inline code, a lambda
and a mechanism written in a different form, which Clang would not change. Body shape
also matches a near shape in change mode, which is what found `MintedIndex`. A
non-static member counts its class as a parameter, which is what matches `Overlap` to
`Aabb3d::Intersects`.

It cannot see two mechanisms that share no signature, shape or calls. That stays a
reviewer's question.

Comparing outputs by running candidates on the same inputs is worth it only for small
functions of plain values, as a test written before merging two of them. Functions that
read the world have no output to compare without building a world for each.

The duplicates already on `main` are not this plan's work. Fix one only when a stage
touches it.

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
| A bilateral transform constraint between two bodies | Stage 1e supplies an ordinary fixed constraint. A constraint across a rotated aperture is not a stock joint: portal Stage 10, now 6f |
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

**Done** on `claude/physics-channels`; how it works is in `docs/physics/collision-channels.md`.
Where the code and this section differ:

- The object layers already were the list under "Backend", so the pair table stays as it was
  and nothing was deleted. `PhysicsLayers.h` holds it as a constant and asserts at compile time
  that the defaults of any two layers it pairs meet; the table test pins the same rule against
  a written copy of the table. The converse is not true and is not claimed: a character and
  its own body are both on Character, and only the layers keep them apart.
- `CollisionLayer` stays in `BodyDesc` as the kind of body, static, moving or sensor, which the
  broadphase needs and a filter cannot say. Nothing outside physics switches on it.
- A sensor applies the rule in a fourth place, its own overlap test, beside the three below.
- The engine's defaults meet every game channel, so a channel a game adds is blocked by
  ordinary bodies until a profile says otherwise.
- The portal plan's exit-room test still asks as a default character, whatever its profile
  (`docs/deferred.md`).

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
- A game names its channels and profiles in a typed `.sdata` file, as it already does
  its tags (`gameplay.tag_declarations`) and input actions. Not in the `.senchaproj`
  file: only the editor reads that, so a running game could not.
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
- Kyusu shows `profile` as a list of the loaded profiles, and the cook refuses a name
  that is not one of them.
- Loss Function's weapon traces move to Shot and its perception rays to Sight in the same
  step. Every default profile meets both, so nothing changes in play.

### Backend

- Object layers shrink to what the broadphase needs: Static, Moving,
  MovingAtLocalCollision, Trigger, LocalCollision, CharacterBody, and the Character query
  layer. Their pair table
  stays as the coarse first test.
- Each body carries a Jolt `CollisionGroup` whose `GroupID` holds `Is` and whose
  `SubGroupID` holds `Meets` (both are `uint32`, `CollisionGroup.h:24-25`). The rule
  above goes in `BodyPairFilter` (Stage 1e). Every body has its masks written to its
  group. As today, a body has a filter only while it has something to say, which now
  includes masks that differ from the engine's default for its kind. Two bodies without a
  filter skip the rule, which is sound only because the table test below proves the
  defaults meet wherever the layers pair.
- Jolt consults the group in `Body::sFindCollidingPairsCanCollide`, before the narrow
  test. Confirmed 2026-12-17.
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

## 8. Stage 4: bodies and characters in multiplayer

Status: the owner agreed to all four recommendations under "What the owner decides" on 2026-12-23. 4a (#386) and 4b (#410)
merged on 2026-12-24. Of 4c, following is built, and the field that gives debris to each machine is next.

Goal: every player sees the same crates in the same places, a player's own push answers at once, and what characters and
bodies do to each other follows from their mass.

### What happened before this stage

| Case | Today |
|---|---|
| A level's crate in a session | Each machine simulates its own copy, and nothing compares them. `RigidBody` is not replicated and a level cannot mark a crate as shared. Were its pose sent, `RigidBodyBinding::SyncFromPhysics` would overwrite it |
| The server carries a crate | On a client it stays where it lay, still solid (`docs/gameplay/carrying.md`, "Multiplayer") |
| A thrown crate hits a character | The character is ploughed along at the crate's speed, whatever either weighs |
| Two characters meet | They walk through each other |

### What was measured

A throwaway simulation outside the engine's networking: one `PhysicsWorld` as the server, one as the player's machine,
real `CharacterMover`s, one crate 0.8 m wide, a player who walks into it at 4 m/s for two seconds. Round trip 100 ms, and the
engine's own delays: a snapshot every 2 ticks, 2 ticks of interpolation, 1 tick of command slack. No jitter, no loss, no
acceleration. 4d repeats it over a real session.

**Pushing a crate.** *Followed* plays the crate back from the server. *Predicted* resets a small world of the player and
the crate to each snapshot and runs the unanswered ticks again. The small world is kept between snapshots.

| Crate | Followed: the crate starts | Followed: worst jerk of the player's view | Predicted: starts | Predicted: worst jerk |
|---|---|---|---|---|
| 5 kg | 183 ms late | 12.9 cm, 54 jerks over 1 cm | at once | under 0.01 cm |
| 20 kg | 183 ms late | 12.9 cm, 54 | at once | 0.4 cm |
| 60 kg | 183 ms late | 6.7 cm, 52 | at once | under 0.01 cm |
| 300 kg, which does not move | | none | | none |
| 20 kg, with someone pushing back | not measured | | | 3.6 cm, 20 jerks |

So following alone is right for what a player watches and wrong for what they push. Their machine stops them at where the
crate was, the server lets them on, and each snapshot pulls them forward.

**A crate thrown at 10 m/s** at a 70 kg character that stands still. *By mass* is the rule of 4a, tried on one machine
with a knock that wears off at 8 m/s each second.

| Crate | Today | By mass |
|---|---|---|
| 5 kg | moved 2.7 m | moved 0.2 m, and the crate stops |
| 60 kg | moved 8 m | moved 1.8 m |

About two thirds of the 0.2 m is not the blow. The crate can be up to 17 cm inside the character when the character first
looks, and the character alone is moved out of it. 4a shares that by mass as well.

With that rule in place 179 tests of characters, carrying, lifts, crouching, vehicles and seats still passed.

### What the owner decides

| Question | Recommended | The alternative |
|---|---|---|
| Does a player's own push answer at once? | Yes. The prediction world planned for driving (Stage 8) is built here, for a player on foot first | Follow only, with the jerks above; or as some of Valve's multiplayer modes do, where touching a prop does not hold the player up or move it as normal play does. That is smooth, and gives up pushing as a puzzle tool |
| Do blows go by mass? | Yes, in single player too | Keep the plough |
| Do characters block each other? | Yes. Neither can shove the other. A game lets a team through with a collision profile | Walk through each other, as today |
| Is a dynamic body shared unless the level says otherwise? | Yes. An author marks debris as each machine's own | Mark each shared crate, and find out in a session which one was forgotten |

The first answer changes a decision in section 1. There a client predicts only the vehicle it drives. Here it predicts
what its player drives or touches.

### Who simulates a body

`RigidBody` gains one authored field, `simulated_by`:

- **Server**, the default. The server simulates it. Everyone else follows.
- **Each machine**. For debris that decides nothing. It meets the level and its own kind. It never stops a character or
  moves a shared body, on the server either, or machines would disagree about something that counts.

A machine follows a body when the body is the server's and the machine is not (`SimulationAuthority`). That follows from
the field and the role, so it needs no component and no list. A game of one player simulates everything, as now.

- The host marks shared dynamic bodies `NetReplicated` as they appear. The mark exists; nothing sets it for a level's bodies.
- On a client a followed body is kinematic from its first tick and is moved to its interpolated pose, as a platform is.
  Whoever stands on it feels its real speed. Unlike a platform it shoves nobody. The host settles a blow by mass, and a
  client that ploughed its player along at the crate's speed would be corrected each time.
- `SyncFromPhysics` writes back only bodies this machine simulates.
- Pose is the only thing sent to follow a body. Its speed comes from its movement, and a body at rest sends nothing. The
  first version of this plan sent velocity and sleep to everyone. 4f sends them for the few bodies a player can touch.
- What moves a body runs on the server alone: buoyancy, joints, carrying, driving. A client makes no joint between bodies it
  follows.
- A followed body in a portal still needs its local collision set and its image on the far side.
  `PhysicsWorld::CollectLooseBodies`, which finds bodies near an opening, finds followed ones too.
- Being placed and being moved are different (8e). A crossing or a correction places a body and gives it no speed. Travel
  moves it. `RelocationSerial` already says when a pose is a crossing.
- A level's crate is one entity on each machine: the server's record carries its authored id, and the client binds it to the copy
  its own level made (`docs/plans/networking.md`, section 6.1).

**Bandwidth.** Position and rotation are 28 bytes, so a moving crate costs roughly 1 KB a second for each player at 30
snapshots a second. The budget is about 140 KB a second for each player, so on the order of a hundred bodies can move at once
before some wait a snapshot. Sleeping ones cost nothing. Measured in 4c: 590 bytes a second for each that moves and turns.

### Characters and bodies

**A blow goes by mass.** When a body moves into a character:

1. The two exchange momentum as two objects of their masses do, without bounce. The body slows, and the character gains the
   rest as a knock.
2. A character that cannot give way counts as immovable in that direction: down when it stands, and into a wall behind it. So a
   crate that lands on a head stops there.
3. Where they already overlap, the two move apart by mass too. A 5 kg crate is moved out of a player, not the reverse.
4. Until they part, the body may still move the character, now at the speed they share. Without this a heavy crate ends
   up inside the character, as the trial showed.
5. The knock is part of `KinematicState::Velocity`, which is already predicted and replayed, so locomotion wears it off as
   it does any speed. The existing one-tick channel for knocks (`MotionImpulse`) is cleared each tick and not sent, so a
   blow between two snapshots would be lost on replay. The mover adds it to the velocity it reports instead.
6. What the character walks into is a push, as today, within its strength.
7. What is under its feet carries it, as today.

Each pair of a character and a body exchanges once a tick, however many faces touch.

`CharacterController` gains `mass` (70 kg) and `push_strength` (100 N), the values the mover uses now and nobody can author.

It is settled just before the character moves. The backend fixes the speed and the overlap of what a character touches
before it calls a contact listener, so there a blow would come a tick late. The push on a body that sticks out of a portal
(`LinkImageContacts`, #363) already reaches the body through the link. Both use that one path, so a blow through a portal
is the same blow.

A game that wants damage reads the blow as an event: who, by what, and the impulse. The engine decides no damage.

**Characters block each other.** They slide along each other and one can stand on another. They do not push. Each meets
the body another carries for queries, so channels, excluded pairs and openings decide here as they do for bodies. The
first version of this plan named the backend's `CharacterVsCharacterCollision`, which looks through every character and
knows none of those. Whoever stands on a character does not hold it down, or two on a lift would jam. This settles the
deferred entry "Dilated characters meeting characters".

Building it showed that a client drove every other player's mover itself, over the pose it was sent, so they stayed where
they first appeared. The pool now moves only what `IsSimulatedHere` (`world/SimulationTimeline.h`), the one question 4c
asks for bodies too.

On a client the other characters are followed. What its own player meets of them is in "A player's own push".

### Tick order

Keep today's order: logic, bodies, characters, link traversal, sensors.

| Order | A lift under a character | A character's push | A blow on a character |
|---|---|---|---|
| **Bodies, then characters (today)** | Same tick | The next tick | Same tick |
| Characters, then bodies | A tick late, so they sink or hop | Same tick | The next tick |
| Half the bodies' step on each side | Same tick | Half a tick | Two solves a tick, and contacts are reported twice |

A push that lands a tick late is 17 ms, with no player able to see it. A lift that lags is what everyone sees. The three
rules agreed with the portal work hold:

1. Traversal runs after everything that moves, so a crossing is judged on the final pose.
2. There are no twins to bring up to date. Contacts through a link act on the real bodies, and images move at the end of the
   step and again on a crossing.
3. A body's static collision is chosen just before the step that needs it.

### A player's own push

The prediction world of section 12 is built here. A player and a crate are a smaller first user than a car, and prove
the same parts.

**When.** While something that can move is close enough for the player to touch within the replay: a free crate or another
character, on this side or through a link. Otherwise the player is replayed in the main world as today, where the two
would give the same answer. With `net.prediction 0`, or the predictor removed, crates are followed.

**What is in it**

- The level's static bodies and local collision sets, sharing their shapes.
- Platforms and lifts, moved as in the main world.
- The player's character.
- A dynamic stand-in for each free crate in reach, and for each one those can knock into. It is made from the crate's
  components as the server's own is, not copied from the followed body.
- A crate that something else holds (a joint, water, another player's hands) is moved as the server says, not
  simulated. The server sends a velocity only for a free body, so the client can tell.
- Other characters start where the server last had them and keep the speed of their last two poses.

**Each snapshot.** Everything in it is set to what the server said and the unanswered ticks run again, in the tick order above.
Between snapshots it goes on by one tick at a time. A crate whose state did not fit the snapshot keeps what the
prediction had.

**What is drawn.** Whatever the player has set moving is drawn, and stands in the main world, where the prediction has it. All of
a stack, not only the crate that was touched, or one would be drawn inside the next.

**Letting go.** Playback is about 200 ms behind the prediction, so a crate handed back while it moves would jump back 70 cm at
walking pace. So it stays predicted until playback agrees with it to a centimetre, which it does once the crate rests.

**Smoothing.** Corrections are smoothed on the drawn pose only, for the view and for crates. This is 8g, moved here.

This sends velocity, spin and whether it sleeps, at full precision, for the free bodies near a player.

### Order of work

Each is its own pull request, or two. The owner can play 4a and 4b alone, with no session.

| Step | What | Seen in |
|---|---|---|
| 4a | Blows by mass | Both |
| 4b | Characters block each other | Both |
| 4c-1 | Following: one simulator for each body, the split of placing and moving (8e), portals, carried crates | Multiplayer |
| 4c-2 | The field, and debris that each machine simulates for itself | Both |
| 4d | The gate, with no engine wiring. The session's jerks as measured above, and a prediction world reset from only what would be sent | Test |
| 4e | The rewrites 8b and 8d, and the smoothing 8g | Smoother corrections |
| 4f | The prediction world for a player on foot | Multiplayer |
| 4g | The same for the crate a player carries, and for a crate going through a portal | Multiplayer |

8c, which is about drivers, and the car itself stay in Stage 8.

**4d can stop the stage.** It runs at 100 ms round trip, 20 ms of jitter and 2% loss, with one crate, a stack of three, a crate on
a slope and twenty at once. Stop and report if one player's push jerks the view by over 5 cm, or if replaying eight ticks with
twenty stand-ins costs over 1 ms on the baseline machine. 4a to 4c stand without it.

4g begins with its own short design. Taking and throwing have to answer at once too, and today only the server may do either.

### Tests and done condition

- On two machines, every shared crate of a scene is where the server had it on each tick that was sent, to half a
  millimetre, and at rest it is equal. Between two that were sent playback draws a straight line, so one that bounces there
  is up to 4 cm off for a tick (measured, snapshots every second tick). A crate that each machine owns stops no character on either.
- Blows: 5 kg and 60 kg at 10 m/s, from the front, the side and above, with a wall behind, between two crates, and
  through a link at 0, 90 and 180 degrees. Momentum is kept within 5%, the character is never inside the crate once
  the tick ends, and the knock is along the blow.
- A character on a crate on a lift rises with both. One that pushes a crate moves it as far as before 4a.
- Two characters who walk into each other stop. One stands on another's head. A profile that lets a team through does.
- A platform ride, a push and a crossing in one tick, each against its row of the tick order. The trace is the same for
  serial and parallel workers and on every platform, with a character that pushes a crate through an aperture.
- 4f, over the session of 4d: a push starts within one tick, no jerk of the drawn view is over 1 cm with one player, nor
  over 5 cm with two at one crate. A crate let go while it slides never moves backwards.
- Alone, a game's crates and characters are the same as before but for 4a and 4b.

### Known limits

- Two players at one crate are both corrected a little. Neither machine knows the other's next step.
- Until 4g, a crate the player carries, and one they push into a portal, is drawn about 200 ms behind them.
- A body faster than about 40 m/s can pass a character between two ticks, because a character looks for what
  touches it once a tick.
- A body followed on a client makes no contact events there. A sound for a crate that lands comes from the server, as other
  cosmetic events do.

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

## 10. Stage 6: joints

Goal: a designer can build a door, a lever, a pendulum, a chain or a pulley in Kyusu,
and it saves, streams and replicates like anything else.

Needs Stage 1e. Does not need Stages 2 to 5.

### 6a. Joints in the facade

The facade has the fixed joint and the driven pose lock. Add, each with a test:

| Joint | Jolt class | First use |
|---|---|---|
| Ball | `PointConstraint` | Chains, wrecking balls |
| Hinge, with angle limits and a motor | `HingeConstraint` | Doors, levers, see-saws |
| Distance, with a minimum and maximum | `DistanceConstraint` | Ropes, the anchor tie in 6c |
| Slider, with limits and a motor | `SliderConstraint` | Lifts, pistons |
| Swing and twist, with limits | `SwingTwistConstraint` | Chain links that must not spin |
| Pulley | `PulleyConstraint` | Counterweights |

- One description type per joint, backend-free, beside `DrivenPoseConstraintDesc` in
  `PhysicsConstraintTypes.h`. All return `PhysicsConstraintId` and share
  `RemoveConstraint` and `IsConstraintValid`.
- The rules in `docs/physics/rigid-bodies.md`, "Joints", hold for every joint: which
  bodies, waking, order, and what removing a body does.
- **Breaking.** A joint may carry a force limit and a torque limit. After the step the
  facade reads the load from Jolt's `GetTotalLambda*` functions, removes a joint over its
  limit and reports it once, in joint order. This is the way Jolt's own header suggests
  (`Constraint.h`, the note on disabling a constraint over a limit).

**Done** on `claude/physics-joints`. Where the code and this plan differ:

- An end with no body is the world, for every joint and the fixed one too, which 6b's empty
  end needs.
- `AddFixedConstraint` takes a description as the others do, and can break.
- A swing limit is one angle, a round cone; the backend's two would serve no listed use.
- The pulley is Sencha's own (`PulleyJoint`), on Jolt's solver part. Jolt 5.5.0's
  `PulleyConstraint` is wrong unless both bodies are dynamic: it weighs a kinematic end as if
  the solver moved it, and reads an unset lever arm for a static one or the world.
- A pulley is also given its rope's length. Taking it from the poses would shorten a slack
  rope each time the joint is made again.

### 6b. The joint component and its authoring

- A new component is needed: nothing that exists records that two entities' bodies are
  joined. It is opt-in, on an entity of its own or on one of the two bodies.
- It names both bodies by `PersistableRef`, authored with the entity-reference property
  Kyusu already has (`EntityReferenceProperty.h`). One end may be empty, which means the
  world.
- The component is the saved state and the backend joint is derived from it, as a body is
  derived from `RigidBody`. The joint exists while both bodies do: it is made again when a
  zone comes back, which the facade alone does not do.
- What does not derive from the two poses is saved with it: whether it broke, and a
  motor's target.
- Kyusu draws the anchor and axis and gives them handles through the existing
  `PropertyHandles` rules. Search there before adding a gizmo.
- Validation: both ends the same body, two static ends, or an end with no body.

**Done** on `claude/physics-joints`. Where the code and this plan differ:

- The joint is always on an entity of its own, whose place and turn are the joint's, so the
  ordinary move and rotate tools are its handles. `PropertyHandles` gives the limits of a hinge
  and a slider theirs.
- More is saved than the break and the motor: where the joint was placed, and that pose in each
  end's space. A door that comes back half open has no other way to know where shut is.
- Pair exclusions carry who asked for them (`PairExclusion`), so a joint never undoes a game's.
- A joint whose ends a portal parts breaks. The plan only said that a joint does not cross one.

### 6c. Chains and ropes

- A chain is bodies and joints, nothing else. Provide one authoring tool that places the
  links, the joints between them, and the distance joint from the anchor to the last link
  that stops a long chain from stretching.
- A rope is a chain drawn as one line. Use the engine's line rendering; search `line/`
  first.
- Find the longest chain that holds a heavy body without visible stretch or jitter at one
  collision step, and write the number in `docs/physics/rigid-bodies.md`.

**Done** on `claude/physics-joints`. Where the code and this plan differ:

- The tie runs to whatever hangs on the far end, when something does, not to the last link. It is
  the weight that stretches a chain.
- A rope is not drawn with the engine's line rendering. `ContactLineSpan` in `line/` stretches one
  mesh along one straight line, so it cannot bend. A rope is a chain of capsules whose round ends
  overlap. A smooth one is in `docs/deferred.md`.
- The tool needed two fixes outside it. What is placed now lands on bodies as well as brushes, and
  copying entities makes a copy that names another copied entity name that one's copy.

### 6d. Carrying

A player picks up a body and carries it on the driven pose lock, which follows a target
on springs and still collides.

- The engine supplies the hold: follower, target and break distance. The game decides
  what can be picked up and which input does it. `world/held/Held.h` is an existing
  relation; read it before adding one.
- Carrying is the server's, under the replication rules of Stage 4. Whether it needs
  prediction is decided when it can be felt over a connection, not now.

**Done** on `claude/physics-joints`; how it works is in `docs/gameplay/carrying.md` and
`docs/physics/rigid-bodies.md`, "Driven poses". Where the code and this plan differ:

- The engine supplies the verbs too, with a limit on mass and reach. A game says in data what
  answers a key with them. `Held` is an inventory's record with a slot, so the carry has a component
  of its own, `BodyCarry`.
- A locked driven pose is not made of fixed axes. The backend's position correction closes only part
  of an error a step and drags a follower through a floor, so its axes are velocity motors with a
  bounded strength.
- Characters move after the step, so the hold is aimed where the carrier will be when the step ends,
  not where it has gone.
- A character mover now passes through what its own body is excluded from. Before, an exclusion
  meant nothing to it.

### 6e. The spring arm

Approved by the owner on 2026-12-21. The arm, the orbit camera and `interact.use` are written; how they work is in
`docs/spatial/spring-arm.md`. Carrying comes to it with 6f.

Goal: one answer to "this far that way, where does it end?", for everything that holds something at arm's length.
Today carrying works that out with no regard for walls or links, the platformer's orbit camera passes links and goes
through walls, and `interact.use` stops at a wall but does not pass a link.

The arm finds a place. It has no weight and moves nothing.

| In | Out |
|---|---|
| Origin, direction and length | Where the end is and how it is turned, in the space it lies in |
| What is swept: a sphere or a body's shape | The length it has now |
| A collision filter, and what to ignore | The link it passed, with its mapping (`LinkPassage`) |
| Which apertures it enters (`LinkEntry`) | |
| The seconds since the last answer | |

It does not say what stopped it, and holds no bare point: nothing asks for either yet.

- It shortens at once when something is in the way and lengthens again smoothly. Only the length is smoothed. A place
  smoothed in space would cut across the world when the arm starts or stops passing a link.
- It passes one link, as every other query does. More waits for content that needs it.
- Where there is no room for the end past the exit, it stops before the aperture and does not flicker between the two.
- It is built on the linked sweep (`physics/LinkedPhysicsQueries.h`). Do not write a second walk through links.
- Whoever uses it brings the clock: a camera asks each frame from the drawn pose, carrying each tick on the server.

What moves onto it, each with its own tests:

- **The platformer's orbit camera.** It goes where the end is, and no longer through walls. Field of view, orbit limits
  and righting stay the camera's.
- **Carrying**, for the way through a link and nothing else, so with 6f. Its arm stops at nothing. A carrier pushes
  what a crate leans on and loses its grip on one held back by a wall because the crate is pulled into what is in its
  way; an arm that stopped short there would take away both. Contacts and the force limits go on doing that work. Mass,
  force limits, swing and break distance stay as they are: the existing carry tests hold unedited.
- **`interact.use`** needs no arm, only the linked ray, and then reaches a button or a prop through a link.
  `carry.take` measures its reach the same way with 6f; until then it refuses a prop past a link as out of reach.
  With 6f carrying took neither the arm nor the ray: the way comes from where the body is, the shorter of the
  straight way and one through a link (`CarryReachOf`), and from what crosses after that. An arm is a place a ray
  reaches, and a carried body is where the spring got it, which may be round what the ray would stop at.

A camera behind a car is the next user. Build it when a game asks for one.

### 6f. Across a portal

A joint whose two bodies are on opposite sides of an aperture: portal Stage 10, owned here since 2026-12-19. One
constraint between the two real bodies, computed through the link's mapping, with no stand-in bodies and no split mass.
Until it is built a chain does not pass through an opening. Say so in the tooltip and in validation.

Carrying is its first user, before ropes and tow bars, since it is one body and easy to try by hand.

**Carrying is done**; how it works is in `docs/gameplay/carrying.md`, "Through a link". It needed no constraint
across the link: its driven pose is one-way and its target is set before every step, so the carry gives the target in
the space the prop is in, through the one link the hold keeps between them (`LinkPath`, shared with seats), and a
driven pose made so (`TargetFollowsThroughLinks`) no longer holds its follower to its side of an opening. What it was
asked for, kept for the joints that come next:

- A prop is taken through a link, held on its far side, and put down there.
- The hold keeps the way from the prop to its carrier through the links between them. The carrier's crossing and the
  prop's each change it, and in by one end and out by the other cancel, as for one who sits in a vehicle
  (`LinkPath`, `physics/LinkPath.h`: share it, do not copy it).
- Break distance is measured through the link, never straight across the world.
- A carrier who walks through keeps hold, whichever of the two crosses first. Today the carry ends as `parted`.
- A link that goes while the hold passes it ends the carry, and the prop stays where it is.

Test each at 0, 30, 90 and 180 degrees between the two apertures, with the heaviest prop, and with a wall close behind
the exit.

### 6g. Contacts through a link

Replaces portal Stages 10 and 11: neither of their candidates is built. The owner put it after 6f on 2026-12-21, and
Gemini Neon reviewed this design on 2026-12-22.

Goal: what sticks out of an opening is solid to what moves there. Static geometry on both sides is already solved by
the local collision set, so this is about moving things only.

**Both halves are done**; how they work is in `docs/physics/rigid-bodies.md`, "Contacts through a link" and "Images
through a link". What the building of the bodies found:

- The backend's own contacts (Jolt 5.5.0) rub at each point, not at the middle of them. Two rows at the middle, built as
  written below, leave out what resists two that turn flat on each other (`docs/deferred.md`, "A crate that spins
  flat on another through a link").
- A point still apart is given no bounce, as written below, and keeps how fast it closed until it touches. Without that a
  full bounce lost over a third of the energy.
- The backend lets no velocity be read while it sets constraints up, so the rows are worked out before the update.

What the building of the images found:

- The backend tells a listener once a move of each part a character touches, and may itself push a body more than once in
  a move. So a push through a link moved a 10 kg crate up to 8% less or more than one in a room in half a second.
- The image holds no velocity. The listener answers with the body's, so it is never a step old.
- A carry has to be told that what its carrier looks at sticks out of a link (`RaycastHit::SticksOutOf`), or it measures
  its reach straight across the world. Hit regions and effects do not ask yet (`docs/deferred.md`, "What a hit on the
  far half of a body does to it").

**Bodies.** A contact through a link is one constraint between the two real bodies, computed through the link's
mapping, as a joint through a link is to be. There is no proxy, no second body and no split mass. A proxy hands its
impulses on a step late, which puts energy into a stack.

- `LinkContact` is a `JPH::TwoBodyConstraint`, as `PulleyJoint` is, so both bodies are in one island and sleep, wake and
  solve together. It has up to four points, kept in each body's own space: a normal row for each, whose axis is `-n1` for
  the first body and `n2`, the mapped axis, for the second.
- Friction is two rows at each point, held together within the friction times that point's normal impulse, as the
  backend's own contacts do it. (This first asked for two rows at the middle of the points. That does not slow a crate
  that spins flat on another, and the backend does not do it.)
- A point still apart may close by its gap within the step, and is given no bounce and no warm start. A point that touches
  bounces as an ordinary contact does. Depth is taken out by the position solve, less the backend's own slop, from where
  the bodies are then.
- Impulses are matched to the last step's by the point's place on the first body.
- `LinkContactFinder` makes them before each step, and `DetectLinkContacts` finds their points, from what
  `BodiesAtApertures` already swept: every body whose swept bounds reach behind its opening, also one that is still in
  front of it. It looks both ways: what the body will meet, and what will meet the body.
- The backend's `CollideShape` with faces, `ManifoldBetweenTwoFaces` and `PruneContactPoints` find the points. One point is
  not enough for one crate to stand on another. Only where that finds nothing and the two close by more than the
  speculative distance in the step is one of them cast at the other, which gives one point.
- Which pairs:

| Pair | Contacts through the link |
|---|---|
| One in an opening, the other in none | Where the other is in front of the far end |
| Both in the same end | None: they already meet behind it as they do in front |
| One in each end of one link | Once, from side A to side B, on both sides of the plane |
| One in an opening of one link, the other of another | Each through its own link, against the other's part in front |

- A contact whose two points lie on two sides of the far plane has to pass the opening. Otherwise two crates that rest
  against the wall beside an opening, one at each end, would push each other through it.
- Channels, pair exclusions, the contact predicate and contact events hold as for any contact. The backend's impulse
  estimate takes both bodies to be in one space, so an event through a link reports what the solver applied.
- On the step after a body that touches others crosses, the solver runs more iterations, since each contact changes from one
  kind to the other and starts from nothing.
- With nothing in an opening it costs nothing.

Not covered, and written in `docs/deferred.md` when built: a body that meets itself through a link, two bodies that meet
where the far ends of two different links look at each other, and a vehicle's wheels on a body that sticks out.

**Characters and queries**, once bodies are done. An image of the body stands at the mapped pose, kinematic, in a layer that
only characters and queries meet. The solver never sees it and it has no mass, so it is not a stand-in in the sense above.

- There is one for each body that reaches behind its opening, made when it does and gone when it no longer does. It has the
  body's own shape, not a copy, and a character feels it move at the body's mapped velocity, so it rides it.
- A character meets a body or an image by where its own centre is: a body when its centre is not behind that body's
  opening, an image when it is in front of the far end. So one that stands behind the near wall is not stopped by a half
  that is not there, and nobody meets both halves of one crate at once from one side.
- A character pushes what it walks into, up to its strength. A push on an image goes to the real body, turned back through
  the link, at the place it was made.
- Standing on an image is standing on the body: support names the real entity and its surface.
- A ray, a sweep or an overlap strikes the part of a body in front of its opening's plane and the part of an image in front
  of the far one, and goes on through the rest to what is behind. A hit on an image names the real entity.
- Vehicle wheels and sensors do not meet images.
- With nothing behind an opening there is no image and no cost.

Tests for these, at 0, 90 and 180 degrees:

- A character on the far side walks into a half that sticks out: stopped within 2 cm of its skin, and a 10 kg crate moves
  more than 5 cm in half a second along the push, turned back through the link, within 2 degrees.
- One stands on a crate that sticks up out of a floor opening and is held; on one that moves at 1 m/s it slips under 2 cm in a
  second.
- One that stands behind the near wall, where the far half would be, is not stopped.
- The body crosses while a character stands against it or on it: neither jumps by more than 1 cm.
- A ray in front of the far end strikes the half within 1e-3 m of where it is drawn, and names the crate. One behind the near
  wall goes through to the wall behind.

Tests, each at 0, 90 and 180 degrees between the two ends, 60 steps a second:

- Two boxes of 1 and 2 kg that collide through a link, head on and 0.3 m off centre: linear momentum taken into one space
  is kept within 1e-4 kg m/s, angular within 1e-4 kg m2/s, and with full bounce, energy within 2%.
- A 10 kg crate on another that stands in a floor opening: under 2.5 cm of settling and 3 cm of overlap in 3 s, both asleep
  within 2 s, and a nudge to either wakes both. The same with 50 kg on 10 kg.
- Three crates on a lift that goes down through a floor link at 0.5 m/s: under 1 cm of jump and 3 degrees of tilt on any
  step.
- A crate thrown at 20 m/s from 5 cm in front of an opening at one 10 cm past the other end, and one thrown at a crate that
  sticks out: neither passes, and they overlap by under 5 cm.
- One that passes 5 cm clear at 20 m/s is not turned.
- Two in the same end make no contact through the link. One in each end make one, and it matches the same meeting with no
  link within 1e-3.
- Two that rest against the wall beside each end feel nothing.
- An excluded pair and channels that do not meet make none. Events begin, persist and end once.

### Done condition

A test level with a door, a lever, a pendulum, a pulley and a chain: each survives a
save and load, a zone leaving and returning, and gives the same trace twice.

**Checked** by `JointedDevice` (`test/physics/JointedDeviceTests.cpp`), headless. Loss Function's
`levels/physics_playground` has all five to play with.

## 11. Stage 7: vehicles on one machine

Goal: a car that drives well in the single-player playground, built as the server will
run it.

Needs Stage 2 (wheels need channels). Does not need joints, though the playground wants
both.

### 7a. Vehicles in the facade

- Jolt's `VehicleConstraint`, with the wheeled controller first and the tracked
  controller second. Motorcycles wait: see "Deferred" below.
- **One vehicle step.** One function applies a tick's controls to a vehicle. The server,
  single player and the prediction world (Stage 8) all call it. A second version would be
  the two-codebase disagreement `PawnStateReplay.h` warns about.
- **Wheels obey the body's rules.** Jolt's wheel casts use their own filters
  (`VehicleCollisionTester.h`), not the simulation's. They must apply the chassis's
  channels, its excluded pairs and its static source (Stage 1f), through the rules that
  exist. Otherwise a car at an aperture stands on the wall its body has left.
- **Gravity and up** come from the world's gravity (`world/WorldGravity.h`) and the body's
  gravity scale, never from a constant.
- Run the wheel collision test every step
  (`mNumStepsBetweenCollisionTestActive = 1`). Jolt otherwise staggers it by body id,
  which would differ between two worlds.
- `SaveVehicleState` and `RestoreVehicleState`, on a backend-free type that holds what
  section 12 lists. Saves are the first consumer; prediction is the second.

**Done** on `claude/physics-vehicles`; how it works is in `docs/physics/vehicles.md`. Where the code
and this plan differ:

- The saved state holds one number section 12 did not list: how long the last step's impulses took.
  The wheeled controller scales an impulse by it, so it is the unit those impulses are in.
- The backend starts a world's first step from no impulses at all, so a restored vehicle lost its own.
  The facade now gives it the first step's length beforehand, and a new world does as well as any.
- A wheel's contact does not wait for the contact predicate and reports no event.
- The backend takes upright from the world's gravity and not from a body's scale. A chassis with a
  scale below zero lends it its own gravity while the step works that out.
- A standing vehicle sleeps, and section 12 wants sleep off while one is driven: two worlds agree to the
  last bit only while it is awake in both. Nothing can ask for that yet, so Stage 8 has to add it.
- The eight-wheel limit that section 12 asks for is `kMaxVehicleWheels`, and the state is 244 bytes.

### 7b. Components

| Component | Holds | Why nothing existing does |
|---|---|---|
| `Vehicle` | Authored wheels, engine, gears, steering | `RigidBody` and `Collider` describe a body, not what drives it |
| `VehicleControls` | This tick's steering, throttle, brake, handbrake | `MovementIntent` is a walking character's |
| `VehicleState` | The state the backend would otherwise hide | Networking plan section 3.2: simulation state lives in components |

All are opt-in and on vehicles only.

**Done** on `claude/physics-vehicles` (`docs/physics/vehicles.md`, "Authoring one"). Where the code and this
plan differ:

- `Vehicle` names a data asset, `physics.vehicle`, and holds no wheels itself. Handling is tuned once and
  shared by many cars, and a list of wheels has no fixed size.
- A fourth component, `VehicleWheelVisual`, on a child entity says which wheel it draws. Nothing else could
  say it: an attachment follows a bone, and the wheels have no bodies to follow.
- `BodyDesc` and `RigidBody` gained a centre-of-mass offset, for every body.
- For Stage 8: `VehicleState` nests arrays, which the replication layout does not flatten. It is sent as a
  stream of its own, or the layout learns to.

### 7c. Getting in and driving

- Sitting is a link from the pawn's body to a seat, as `BodyCarry` links a carrier to what it
  carries. The body stays the control subject (`ParticipantControl`), so its health, weapons,
  look, camera and use key go on as they were, and a driver and a passenger are alike but for
  the wheel. Nobody who sits down comes to own the vehicle.
- This was first planned the other way round, with the vehicle as the control subject. That
  took the input off the body, so its use key could not get it out; it made a driver and a
  passenger two mechanisms; it made every reader of the control subject that means the body
  wrong; and a load, which makes the body the subject, would have put nobody at the wheel.
  The control subject is for what is steered while the body is left elsewhere: a turret, a drone.
- The link is the only record of who sits where. Nothing on the vehicle or the seat names an
  occupant, so nothing can disagree with it when a body is destroyed or a peer leaves.
- A seated pawn has a seated locomotion mode: no walking, no capsule against its own
  vehicle, and its position follows the seat. Every occupant uses it.
- Leaving needs a place that has room for the capsule, and a rule for when there is none.
- One system gives the vehicle the input of whoever is in its driving seat. It reads the
  tick's action values, the ones `PawnCommandTick` already records, by one function the server
  and the client share. With nobody there the handbrake is on.
- The camera and the handling numbers belong to the game. Tune them with the owner.

**Done** on `claude/physics-vehicles`; how it works is in `docs/gameplay/seats.md`. Where the code and this
plan differ:

- There is nothing to exclude between an occupant and the vehicle. A character's body is what rays and
  sensors find, and collides with nothing. Only its mover has to stop, which `CharacterMoverSuspended` does.
- Only a character that some input steers drives by it. An AI in the driving seat writes `VehicleControls`.
- The handbrake goes on when a driver stops driving. A vehicle nobody has driven yet keeps the
  `VehicleControls` its level gave it.
- With no room anywhere beside or on top of the vehicle, `seat.leave` refuses and they stay in.
- For Stage 8: `SeatOccupancy` and the seated mode are the server's and not replicated.

### 7d. Vehicles and portals

Owned by the portal plan; listed here because the playground needs it.

- A vehicle needs portal Stage 7, which carries rigid bodies across.
- A local collision set reaches 3.2 m past an aperture, enough for the default character. A
  larger body meets a solid wall unless it asks its link for more, which is a call with a
  length in metres (`LocalCollisionSets::AskReach`): the largest of the vehicle's extents
  plus one tick of travel. Only that link's sets grow. Ask when the vehicle comes near the
  link, since the larger set is there from the next build on. Measure what it does to set
  size, against the 4,096-triangle limit, and to build time.
- Straddling meshes and recent link exits have a number of their own
  (`kStraddlingRootReach`, 2.5 m, `docs/deferred.md`, "Meshes reaching past the mover
  reach"), which a vehicle's mesh also outgrows.
- A car partway through is missing far-side movers until portal Stage 11.
- Loss Function holds its player back at a zone that is not loaded by placing the pawn (`PawnStreaming`), which
  takes a seated one out of the car and lets the car go on. What has to be held back is the car, with everyone in it.

**Done** on `claude/link-vehicle-crossing`; how it works is in `docs/zone/links.md` ("Bodies") and
`docs/gameplay/seats.md` ("Through a link"). Where the code and this plan differ:

- A vehicle is an ordinary body at an aperture and crosses at its centre of mass. Whoever sits in it crosses when
  their own seat passes the plane, so nobody is ever left behind an aperture they have not gone through.
- A link that would refuse anyone in the vehicle is a wall to it. Nobody is put out of their seat by driving.
- A vehicle that tows something meets the wall until joints reach through a link.
- Holding a car back at a zone that is not loaded is still to do in Loss Function. No level needs it yet.

### Deferred

- **Motorcycles.** Jolt 5.5.0's `MotorcycleController::SaveState` leaves out
  `mLeanSpringIntegratedDeltaAngle`. It matters only when the lean spring's integration
  coefficient is not zero. Trigger: a game that wants one.
- **Swinging on a rope as a player** is a locomotion mode, and belongs to movement.

### Done condition

In the playground: drive, jump, roll over, recover, push props, tow a chain, save and
load mid-drive, and cross a portal once 7d has landed. The determinism trace gains a
vehicle scene. The cost of one vehicle is recorded.

## 12. Stage 8: driving over a network

Goal: the driver feels their vehicle respond at once, the server still decides, and the
code that does it can be deleted without touching anything else.

Needs Stages 4 and 7. Nothing here is measured yet. Stage 4 builds 8b, 8d, 8e, 8g and the core
of 8f for a player on foot, and this stage adds the vehicle to them.

### The design

The server simulates every vehicle in its one world. Every client plays vehicles back
from the server as Stage 4 says. The exception is the vehicle that client is driving.

For that one vehicle the client keeps a **prediction world**: a second, small instance of
`PhysicsWorld`, the same class, with a small configuration. On each snapshot it is reset
to what the server said and the commands the server has not answered are replayed. This is
the rule the pawn already follows (`docs/plans/networking.md`, section 7.4).

It is a separate world because Jolt steps a whole world at once. Replaying eight ticks in
the main world would also run everything else there eight ticks ahead.

```
snapshot -> reset the prediction world -> replay unanswered commands -> pose and velocity
                                                                              |
           the vehicle's body in the main world, moved as any followed body  <-
```

Between snapshots the prediction world steps once per tick with that tick's controls.

| Machine | Where the vehicle is simulated |
|---|---|
| Single player, and a host's own vehicle | Main world |
| Server | Main world |
| The driver's client | Prediction world; the result moves the body in the main world |
| Every other client | Nowhere; it follows the server |

Why not the alternatives:

| Alternative | Why not |
|---|---|
| Server only, the driver waits | Steering lags by a round trip plus the interpolation delay |
| Simulate locally and blend toward the server | The pawn was built that way and drifted apart without limit (networking plan, section 7.4) |
| The driver's client decides | Client authority is a stated non-goal |
| Our own query-based vehicle | Loses flips and rams, or rewrites a solver. It is the fallback if 8a fails |
| Re-run the main world, as Unity's netcode does with its predicted world | Re-steps the whole level on each correction, reports contacts again, and every followed body would have to become simulated and then change back. Measured beside the chosen design in 8a |

### Boundaries

These are the acceptance test for the code's shape.

1. `physics/` knows vehicles and knows nothing of prediction. `net/` knows bytes and
   commands, and nothing of either world. `prediction/` owns the prediction world, and no
   other module can reach it.
2. The predictor reads the main world and never writes to it. It returns one pose and
   velocity.
3. The prediction world exists only while this client drives a vehicle.
4. With the predictor removed, the engine builds and vehicles follow the server.
   `net.prediction 0` takes the same path.

Section 2's layering and special-case checks enforce the first, third and fourth.

### 8a. The test that can stop this stage

A headless test, before any engine wiring. Two `PhysicsWorld` instances share the same
collision shapes: one plays the server, one is the prediction world. A scripted car
drives for 600 ticks. Every second tick, restore the second world from only the state
that would be sent, then replay eight ticks.

Run it on open ground, over a jump, scraping a wall, pushing a crate, ramming a second
vehicle, and across an aperture once portal Stage 7 allows it. Run the main-world
alternative on the same scenes.

| Result | Meaning |
|---|---|
| On open ground, error under 5 cm and not growing | Continue |
| On open ground, error over 5 cm or growing | Stop. The method does not work here |
| Eight replayed steps over 1 ms on the baseline machine | Stop and report before building more |
| Larger errors while scraping or ramming | Expected. Record them; they size the smoothing |

The thresholds are judgements by the reviewers, not measurements. Also record the size
of the state sent.

### 8b to 8e. Rewrites that come first

Four existing mechanisms assume one physics world or a walking pawn. Each is changed in
its own pull request before the predictor exists, with no change in what the game does.
Working around any of them instead is a reason to stop.

**8b. One replay, two kinds of step.** `ReplayPawnState` restores the authority's state,
drops answered commands, detects a lost command, snaps, replays and records the result,
and steps a character in the middle. Split the character step from the rest, so a vehicle
supplies a step and shares everything else. The header argues for a second loop because
it counts four shared lines; the rules for a lost command and for a snap are shared as
well, and they are the ones that must not differ. Test:
`PawnStateReplay.ReachesExactlyWhereTheLiveTicksReached` passes untouched.

A seated pawn (7c) is why commands and prediction come apart here. Its commands are recorded
for the body, which is what reads them; what is predicted is the vehicle it drives, or nothing
for a passenger, and the body goes where its seat does. So:

- Commands are captured from the control subject, not from what is predicted, and changing what
  is predicted keeps the ones not yet answered.
- A seated pawn is not snapped. A mode that cannot be replayed is snapped today, and that
  discards every unanswered command, which for someone seated is their steering and their shots.

**8c. Owner, driver and control subject are different questions.** `NetDrivenBy` already
exists for someone driving what they do not own. On the server it is worked out from who sits
in the driving seat, outside `net/`, which knows of no seats. Several rules ask only `NetOwner`:

| Rule | Should ask |
|---|---|
| Which peer is sent a component's private fields (`ReplicationChangeStore`, `ReplicationSnapshot`) | Owner or driver |
| The desync probe's view of the same (`NetDesyncProbe`) | The same rule, shared |
| Whose aim a command turns (`PeerCommandRuntime`) | Control subject: the body, seated or not |
| Turns kept for commands that missed a relocation (`RelocationTurns`) | Control subject, or driver |
| Where a peer's streaming focus follows (`NetZoneStreaming`) | Owner: a seated pawn moves with its seat |
| Who an anchored entity is relevant to | Owner |

Put the answer in one function per question. When the driver changes, the new driver is
sent the private state whole and the old one stops receiving it. Do not make a driver a
temporary owner: the two separate on purpose when a driver disconnects.

A client is told only what it drives (`NetDrivenBy`) and takes that for its body too. With the
vehicle driven and the body in control those are two entities, so the replicated participant
says which are its body and its control subject. Working it out from `NetOwner` does not do: a
peer may own more than its body.

**8d. Static changes with more than one reader.** `PhysicsWorld::TakeStaticChanges`
empties the list, so it can have one reader, and `LocalCollisionSets` turns the tracking
on and off as if it were alone. Replace it with a numbered log each reader follows with
its own place in it. An entry says which body was made or removed as well as where. A
reader that has fallen too far behind is told to start again from everything.

**8e. One way to move a followed body.** Stage 4 moves a followed body from interpolated
server state. Give that mechanism a source: server playback or local prediction. Moving,
waking, and not writing back stay one implementation.

A correction is a placement and ordinary travel is motion. If a correction were handed
over as motion, a 5 cm fix in one tick would read as 3 m/s to anyone standing on the car.
So the body takes the predicted velocity, and the correction moves it without adding any.

### 8f. The prediction world

**What it holds**

- The driven vehicle.
- Every solid static body in the main world, and the local collision sets, copied from
  the main world's bodies through the log in 8d. Copies point at the same shapes; nothing
  is cooked or built twice. Copying built sets, not building them again, means a set that
  failed to build is missing in both worlds.
- Stand-ins for nearby vehicles and dynamic props, made **dynamic**. A kinematic one has
  infinite mass, so every crate would stop the car and every ram would be wrong.
- No characters. Being run over is the server's rule, from Stage 4.

**Rules**

- Stand-ins start from the latest server state, not the interpolated pose that is drawn,
  so they and the vehicle start at the same tick. They are discarded after the replay.
- A vehicle stand-in is a vehicle, with its last known controls held. A plain box would
  slide like a crate. This needs `VehicleControls` sent to everyone, which wheel visuals
  want anyway.
- Static copies and an aperture's sets change in the same tick as the main world's.
- Copying a body between worlds happens inside the facade, so no Jolt type leaves it. The
  predictor keeps the table from main-world bodies to copies.
- The 16 MB temporary allocator in `PhysicsWorldImpl` becomes a configuration value.
- Replay is limited to 24 ticks. Past that, take the server's state and say so in the
  counters.

**What the driver is sent**, at full precision

| State | Where Jolt keeps it |
|---|---|
| Position, rotation, velocities | `Body`, `MotionProperties` |
| Engine speed | `VehicleEngine` |
| Gear, clutch and shift timers | `VehicleTransmission` |
| Each wheel's spin and angle, or each track's speed | `Wheel`, `VehicleTrack` |
| Last step's solver impulses for each wheel, how long they took, and the pitch and roll part with its axis | `VehicleConstraint::SaveState` |

Steering angle is recomputed from the controls. Sleep is off while driven. The memory of
what the chassis was touching cannot be sent, because it is keyed by body id; that is the
expected cause of error while scraping, and 8a measures it.

Predicted state may not be a list, so the wheel count needs a fixed limit. Choose it from
the vehicles the game wants and the size measured in 8a.

### 8g. Presentation

Smooth the drawn vehicle over a few frames after a correction. The simulated pose is not
smoothed. This builds the error smoothing the networking plan deferred, whose trigger was
a visible pop. The occupants and the camera follow the drawn vehicle.

### Known limits

- Two players who ram each other are both corrected. Neither machine can know the other's
  steering until it arrives.
- A vehicle joined to something, such as a towed chain, is predicted without it and is
  corrected when the joint pulls. Measure it before deciding whether the joined body
  joins the prediction world.
- Passengers see the vehicle as everyone else does, behind the driver's view of it.

### Done condition

With the network simulator at 100 ms round trip, 20 ms of jitter and 2% loss: driving on
open ground shows no visible correction, a driver who does not own the vehicle drives it
the same way, changing drivers and disconnecting leave it consistent, and rule 4 under
"Boundaries" is tested by building without the predictor.

## 13. Not in this plan

- Adopting or forking Box3D.
- Rollback or re-simulation of the main physics world, whole or partial.
- A snapshot and restore function for the physics world.
- Running Jolt on more than one thread. It is possible later and Jolt is
  deterministic across thread counts, but it is its own measured piece of work.
- Ragdolls, motorcycles, soft bodies, cloth.
- Grates as a brush type. After Stage 3 a grate is a brush whose `Blocks` profile
  leaves out Shot and Sight, visible in game.
- The constraint between a body and its twin across a rotated aperture (portal
  Stage 10).

## 14. Stop and report when

1. A facade addition cannot be written without a Jolt type in a public header.
2. The trace hash differs between two platforms and the cause is not found in a day.
3. The cross-platform switch costs more than 15% on the 600-body benchmark.
4. Jolt does not consult collision groups before the narrow test (Stage 2).
5. A stage would change how existing content behaves beyond what its section lists.
6. A change here would force a change in the portal plan's merged code, beyond the static
   change log (8d).
7. The drift test (8a) fails either of its stop conditions.
8. The prediction world needs something from the main world that is not in section 12.
9. A cleanliness check can be passed only by adding an exception to it.

## 15. Sources

- Box3D repository, FAQ and releases: `github.com/erincatto/box3d`, read 2026-12-14.
- Jolt 5.5.0 source as fetched into `build/_deps/joltphysics-src`.
- Design review with Gemini, 2026-12-14: stage order, channels in a group filter,
  and the rejection of partial re-simulation came out of that review.
- Design review for Stage 8, 2026-12-17: a Carmack-lens reviewer and Gemini, separately,
  over five candidate designs. Both chose a separate prediction world, then kept it after
  arguing against it. Re-running the main world was not one of the five; it was found
  later in Unity's documentation, which is why 8a measures it.
- Unity Netcode for Entities 1.2, "Physics": a predicted world and a client-only world.
- Glenn Fiedler, "Networked Physics (2004)": rewind and replay of a client-controlled
  object.
- Source modders' reports of why its vehicles are not predicted: `hlcoders` mailing list,
  2005-06-30 and 2007-01-12.
