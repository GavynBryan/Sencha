# Relocation and Character Traversal

Status: proposed execution specification, revision 2 (2026-11-27). Owns the geometry
kernel (Stage 1), the relocation operation (Stage 2) and character traversal (Stage 3).

## 1. Geometry kernel

Pure functions over explicit values in `engine/include/math/geometry/3d/`. They reach
into no ECS, renderer, physics backend, resource or cvar. Every consumer in this suite
uses them: character crossing, linked view cameras, particles, traces, the orbit boom,
light images, bake rays and body classification.

### 1.1 Operations

- signed distance of a point to an aperture plane;
- projection of a point into aperture right and up coordinates;
- point in rectangle with an explicit edge tolerance;
- sphere and capsule support interval along the aperture normal;
- segment against aperture: crossing fraction, crossing point, direction of crossing;
- the mapping from two frames, and its application to a point, direction, orientation,
  linear velocity and angular velocity;
- one-hop segment continuation: given a segment and a span of resolved links, the first
  aperture it passes through from the front, and the remainder of the segment carried
  through the mapping;
- the camera carried through a mapping;
- the destination plane as an oblique near plane for a given view;
- conservative screen bounds of an aperture.

One-hop segment continuation is the operation most consumers share. It is written once.

### 1.2 Tolerances

Named constants, one per purpose: plane side, rectangle edge, capsule fit reduction,
exit separation, clear hysteresis, parallel segment, upright. No shared epsilon. Tests
cover just below, at and just above each.

### 1.3 Tests

Table-driven: head on, oblique, vertical, upside down, near parallel, edge, corner,
high speed, inverse round trip, velocity and angular velocity under rotation, upright
classification, segment starting on the plane, segment ending on the plane.

## 2. The relocation operation (Stage 2)

### 2.1 Why it is its own stage

When this plan was written, `LevelCarry::Arrive` moved entities carried across a level
change through a rigid mapping: it placed the root, rotated rigid-body and kinematic
velocity, moved the group's storage partition, snapped transform history, cleared
perception memory and sensor pairs, and reissued a navigation order with its point
carried across. Link traversal needs the same operation with a different mapping.

Stage 2 extracted it, with no dependency on links. The owner then removed landmark
carry (2026-11-28): a level change carries nothing across, and moving through the world
is zone streaming. The operation and its rules stay, without the partition move (section
2.2). Zone membership's `PlaceEntity` is its placement without a mapping, sharing its
backend mirrors (`docs/zone/membership.md`, "Placement"); link traversal (Stage 3 here)
is its caller with a mapping.

### 2.2 Shape

```cpp
struct RigidRelocation
{
    Transform3f Mapping;                              // old space to new space
    float TickFraction = 1.0f;                        // where in the tick it happened
};

RelocationResult RelocateEntity(World&, EntityId root, const RigidRelocation&);
```

The operation never infers a zone from a position (D1) and never changes a storage
partition: zone membership removed the merged `RigidRelocation::Partition` and its
group move (`zone-membership-execution.md` §5). A caller that also changes the
entity's zone calls the membership transfer,
`RuntimeWorld::MoveEntitiesToZones`, after relocating; a link takes the destination
zone from the link (§3.3 there).

### 2.3 What it transforms

A component that holds world-space state registers one relocation entry: transform a
point, rotate a vector, add to a yaw, or reset. The operation walks the entries for the
components the entity has. A later component adds an entry; nothing edits the operation.

Entries Stage 2 registers, from the state the character stack holds today:

| State | Entry |
|---|---|
| `LocalTransform`, `WorldTransform` | transform |
| character mover position (`CharacterMoverPool::SetPosition`) | transform; this is the authoritative position, writing the transform alone is undone next tick |
| `KinematicState.Velocity` | rotate |
| `RigidBody` linear and angular velocity, and the live body through `PhysicsBodyLink` | rotate; `PhysicsWorld::TeleportBody` then set both velocities, because the components are pull-only once a body exists |
| `MotionBursts` per-burst velocity, `MotionImpulse`, `MotionAxisOverride`, `LocomotionOutput`, `MotionRequest` | rotate |
| `MovementIntent.WishDir` | rotate |
| `LookOrientation.Yaw`, `PendingLookInput` | add the mapping's yaw; requires an upright mapping |
| `SupportState`, `Immersion` | reset; support is found again on the far side |
| `TetherSession`, `ClingSession`, `FlightSession` anchors | end the session through its own exit, not by editing its anchor |
| `ObservationMemory`, decision place and claims | clear |
| sensor pairs touching the group | forget |
| navigation order | reissue with its point carried through |
| `WorldTransformHistory` | section 2.5 |

Attachments and held records follow a zone change through `DispatchPartitionMoves`
when the membership transfer moves the root (`zone-membership-execution.md` §3.3). They
carry no history of their own.

Verify at stage start: that the list is complete. Search for every component with a
`Vec3` or `Quat` member whose meaning is a world position or direction. An entity
holding one with no entry is refused by name, not relocated silently wrong.

A caller's own refusals (which entities it is willing to move at all) stay with the
caller. They are policy, not part of the operation. Who may change zone is the
membership rule, and the membership transfer refuses parented entities and held records
itself (`zone-membership-execution.md` §3.3, §3.4).

### 2.4 `RelocationSerial`

A component holding a counter, advanced once per relocation, replicated to every
machine. It answers "was this entity moved discontinuously since I last looked" for any
consumer on any clock:

- replication interpolation does not blend two samples with different serials (`06`);
- pawn commands name the serial they were sampled under (`06`);
- a presentation consumer that keeps its own history of an entity compares serials;
- the particle system's attached and distance emitters use it (`06`).

Beside it, a World resource keeps the mappings of the current frame's relocations keyed
by entity, so a consumer that wants to carry its own history across can, and one that
only wants to reset need not read it. The resource is cleared at the end of the frame's
presentation.

`TemporalDiscontinuityReason::Teleport` on the frame-wide bus is published as well. It
exists today and nothing publishes it.

This resolves `docs/deferred.md`, "Presentation consumers observing a teleport". That
entry asks for a transform-history contract change, not a workaround in one consumer;
the serial and the next section are that change. The particle plan's second phase waits
on the same entry. Stage 2 resolved it when it merged.

### 2.5 Presenting a relocation

`WorldTransformHistory` holds `Previous`, `Current` and `Snap`. A snap draws the entity
at `Current` for the whole frame, which loses up to one tick of motion. At a low tick
rate that is a visible hitch exactly when the player is watching the aperture.

Stage 2 lets history carry a relocation instead:

- `Previous` is stored already carried through the mapping, so `Previous` to `Current`
  is continuous motion in the new space;
- the tick fraction at which the plane was crossed is stored beside it;
- for a presentation alpha before that fraction, the presented pose is the interpolated
  pose carried back through the inverse mapping: the entity is still drawn on the side
  it came from;
- after it, the interpolated pose is used as is.

A caller with no meaningful mapping (a debug teleport) keeps using
`RequestTransformHistorySnap`.

`PresentationPoseOf` is the single reader, so cameras, attachments and extraction agree.
This is the only place where "which side is it drawn on this frame" is decided.

### 2.6 Tests

- `RelocationTests`: every registered entry, an unregistered world-space component
  refuses, serial advances once, partition move carries attachments and held records.
  When zone membership Stage 3 removes the partition move, that case moves to the
  transfer's tests and these assert the storage partition is unchanged.
- The regression gate for zone change is the zone membership scenarios in
  `test/templates/SavedGamesTests.cpp`, `DISABLED_` until their stage passes: A, a
  crate pushed through a dock (`DISABLED_ACratePushedThroughADock...`); B, an NPC
  following the player through a dock (`DISABLED_AnNpcFollowingThePlayer...`); F, a
  crate pushed back and forth through a dock (`DISABLED_ACratePushedBackAndForth...`).
  Their in-session halves gate zone membership Stage 3; zone membership Stage 5
  enables them (`zone-membership-execution.md` §6).
- A classification test fails until every engine component either has a rule or is
  listed as holding no world-space state.
- `TransformHistoryRelocationTests`: presented pose at alpha below, at and above the
  crossing fraction; a child presented through a relocated parent.
- A character mover moved between two active zones keeps its mover. `RigidBodyBinding`
  has this test (`PhysicsPartitionMigration.ActiveToActiveKeepsBackendBodyAndEntityIdentity`);
  `CharacterMoverPool` does not.

## 3. Character traversal (Stage 3)

### 3.1 Where it runs

After every sweep of a character. Correction made by Stage 3: the live tick does not
run `StepScaledCharacterTick`; undilated characters are swept in bulk by
`CharacterMoverPool::Drive` in the physics phase, and only time-dilated characters
and prediction replay run the shared step. So one crossing function,
`AdvanceLinkCrossing`, runs after the shared step's sweep and, for the bulk pass,
after Drive over the sweeps Drive recorded (a crossing relocates, which must not
happen inside Drive's query). Both read the position before and after the sweep.

It reads `ResolvedLinks`. With an empty span it does nothing.

### 3.2 Crossing state

```cpp
struct LinkCrossing        // component on the character, not saved, replicated to the owner
{
    LinkId Link;
    std::uint8_t EntrySide;    // A or B
    CrossingPhase Phase;       // Clear, Overlapping, Committed
};
```

A plain enum with its transitions in one function. It is part of the state replay
resumes from, alongside `KinematicState` and the rest of that list in
`engine/src/movement/CharacterTickStep.cpp`.

It holds no live ids. The link is looked up by `LinkId` each tick; if it is no longer in
`ResolvedLinks` the state returns to `Clear` and the character stays where it is.

### 3.3 Candidates

Bounded work per character per tick:

1. links with an aperture in a zone that is in the Physics set;
2. a slab test of the capsule against each such aperture;
3. the exact capsule support and rectangle test for those that pass;
4. the lowest `LinkId` wins a tie;
5. one link holds the character until it clears (D8).

If measurement shows the slab test over all active links is not negligible, add a small
spatial index inside `ResolvedLinks`. Not before.

### 3.4 Traversable

An aperture is traversable for a character when:

- the link is upright (D4) and `Directions` allows this direction;
- the destination zone is resident and in the Physics set;
- the destination zone is in the Logic set if the character runs logic.

Otherwise the aperture is solid for that character: the crossing is refused, counted by
reason, and the character is held at the plane the way the existing dock clamp holds a
pawn at a dock whose zone is not ready. That clamp is the engine's `PlaceEntity`
(`docs/zone/membership.md`, "Placement"), which the fps template's pawn and the
membership step's refusals both call; a refused link crossing uses it too.

### 3.5 Straddling

- Overlap begins when any part of the capsule is inside the aperture prism.
- The character is on the entry side while its centre is.
- It may stop and it may back out. Backing out relocates nothing. Amended: a character
  that stops with its centre behind the entry plane in the rim band, where it can
  neither commit nor be held, is moved out in front after a named number of ticks
  (`docs/zone/links.md`, "Rescue").
- The crossing commits when the swept centre passes from front to back through the
  rectangle reduced by the capsule radius, so the centre cannot pass where the capsule
  would clip the rim. Authored geometry handles sliding along the rim.
- Amended: before committing, the capsule is checked for room at the pose it would
  come out at; with none it is held on the entry side (`ExitBlocked`) rather than
  relocated into geometry (`docs/zone/links.md`, "Refusal").
- On commit, `RelocateEntity` runs with the mapping and the crossing fraction; a
  zone-owned character crossing into another zone then changes zone (section 3.8). The
  remainder of the tick's displacement is carried through and applied.
- The capsule is placed a named separation in front of the exit plane.
- The phase stays `Committed` until the capsule clears the exit plane by a hysteresis
  distance. Amended: a centre passing straight back through the exit inside the
  rectangle it fits is an ordinary crossing the other way at once; the exit separation
  is what stops an accidental one. Holding every reverse until the capsule cleared
  left a character that turned round on arrival held on the exit plane while it walked
  back (`docs/zone/links.md`, "Commit").

The capsule centre has to move behind the entry plane before it commits. Amended (D6,
2026-12-08): nothing behind the plane has to make room for that. Each aperture of an
active link has a local collision set (`04`, section 7).

- A character whose capsule, grown by one tick of travel, overlaps the aperture's
  prism collides with that aperture's set in place of the level's static geometry.
  Moving bodies and other characters collide as before. The mover is given the set as
  a value on its move request; the choice is a body filter, the grain the controller
  filters at.
- The wall beside the opening and the rim are in the set, so a capsule over the rim
  is stopped by the edge of the opening and slides along it. The opening is cut, so
  the capsule passes the plane. The far side's floor, walls and steps are in the set,
  so the capsule stands on them and slides along them before it commits.
- The exit room check runs against the exit aperture's set: what stands behind the
  exit plane inside the rectangle is cut away and does not count.
- After commit the character is at the exit and uses the exit aperture's set, which
  agrees with the entry's in front of the exit plane and through the opening, where
  the capsule can reach, and keeps the exit's own wall and rim behind it. It returns to
  the level's static geometry when it clears the prism by `ClearHysteresis`.
- A link whose sets are not built is a solid wall and refuses the crossing by name
  (`04`, section 7.4).

No cost for a character away from an aperture. A character at one pays nothing extra
per tick: it collides with one body in place of the level's. The cost is the build,
once per link activation (`04`, section 7.5).

Until coupling (Stage 11) a character in an opening is not touched by moving bodies or
characters on the far side; only the far side's static geometry is in the set.

Amended: this replaces the two contact domains split by the controller's contact
filter. `CharacterVirtual` clears `mCanPushCharacter` only to cancel a moving
surface's push, and `OnContactValidate` is given a body and sub-shape with no
position, so one wall could not be split.

### 3.6 Speed and multiple apertures

Detection uses the whole pre-sweep to post-sweep segment, not trigger events. The
aperture is not a sensor: relocation already produces Exit at the source and Enter at
the destination for real sensors, and a sensor aperture would re-trigger on arrival.

If the segment passes two apertures, the earlier wins, the remainder is carried through
it, and traversal stops for that tick. A deferred-second-crossing counter records it.

The segment is the chord of the tick's motion. A curved path inside one tick is not
reconstructed (`00`, section 9).

### 3.7 Focus and demand

A committed crossing by a focus source calls `WorldPartitionRuntime::RelocateFocus`,
with the destination zone taken from the link.

Verify at stage start: `RelocateFocus` takes a position and resolves the zone by bounds.
D1 forbids that for links. Either the overload that names a zone
(`SetFocus(ZoneId)`) covers it or `RelocateFocus` gains a zone argument.

Before the crossing, the destination is a one-hop neighbour through the link's demand
edge and is usually already resident. Stage 3 leases for every straddler, focus or
not: one path, and it covers a configuration whose neighbours get no physics.

A lease is needed when a non-focus character or body straddles a link whose far zone is
not otherwise held. The crossing holder acquires a Physics lease on both zones at
overlap and releases at clear. Leases have never had a production holder, and three
gaps must be closed in `WorldPartitionRuntime` when this first uses them, as general
work:

- a holder learns that its zone failed to load or was torn down (today it must poll,
  and a failed load is silent);
- forced teardown invalidates leases before entities are destroyed (documented, not
  wired);
- the reason is reported as its own demand reason, not `ExplicitPin`.

Until the lease is honoured the aperture is not traversable for that entity.

### 3.8 Zone ownership

- A pawn in the persistent partition: relocate, no partition move.
- A zone-owned character crossing into another zone: relocate, then change zone
  through the membership transfer with the destination zone from the link
  (`zone-membership-execution.md` §2, "One mechanism or two"; §3.3). It may cross only if it
  carries `CrossesZones` (§3.4 there); otherwise the aperture is solid for it
  (section 3.4 here).

The move survives unload, reload and save through the spec's saved record for moved
entities (§3.6 there), the same record a dock crossing writes. That record is the
residency record `docs/plans/runtime-stable-identity.md` §4 defers; it is not the
`departed` list removed with landmark carry. This step waits on zone membership Stage 3
(transfer and crossing rule) and Stage 5 (saves for moved entities); until they land,
v0.1 limits traversal into another zone to persistent pawns.

### 3.9 Forced teardown

If a zone is torn down while a character overlaps its aperture, the crossing returns to
`Clear` and the character is placed in front of the plane on the side its centre is on.
No mapping to a destination that no longer resolves is ever applied.

### 3.10 Authored event

A committed crossing delivers a `link.crossed` event with the instigator to both
aperture entities through `ResponsesSystem`. Stage 3 declared it by hand, as every
engine response event is: the annotated path cannot name an event's instigator yet
(`docs/deferred.md`, "Marking an event's instigator by annotation"). The catalog
regenerates `docs/reference/vocabulary.md` either way.

### 3.11 Counters and debug draw

Counters: overlap starts, commits, back-outs, refusals by reason, deferred second
crossings, forced-teardown resolutions, lease acquisitions and releases.

Debug draw: capsule support interval, crossing point and fraction, phase, the reason an
aperture is not traversable.

### 3.12 Tests

Headless, at the layer that owns each rule:

- walk through and back; stop halfway; back out after several ticks;
- centre exactly on the plane;
- slide along the rim without crossing; approach a corner diagonally;
- cross faster than the capsule radius per tick;
- flush walls behind both apertures: walk through, turn round on arrival, walk back;
- something standing just beyond the exit while the capsule straddles the entry;
- velocity and facing after links at 90 and 180 degrees of yaw;
- support is found again on arrival; exit over empty space falls;
- non-upright link refuses; one-way link refuses the reverse;
- destination not resident, resident but not in Physics, becoming ready while waiting;
- link invalidated while overlapping; zone torn down while overlapping;
- two apertures on one segment;
- the same input at two render rates gives the same ticks;
- a time-dilated character crosses on the same tick as an undilated one given the same
  scaled input;
- zone-owned character with `CrossesZones` keeps its `EntityId` and mover, and belongs
  to the far zone; one without it is refused.
