# Relocation

Moving an entity discontinuously is one operation with one owner:
`RelocateEntity` (`engine/include/world/relocation/Relocation.h`). It moves an
entity and everything below it through a rigid mapping, from the space it is in
to the space it arrives in, and relocates every piece of world-space state the
group holds: positions are mapped, velocities and directions turned, aims
turned, and state that only makes sense where it was found is
reset or ended. It advances each moved entity's `RelocationSerial`, records the
mapping for the frame, and carries the transform history across so the move is
drawn without a streak or a hitch.

Character traversal through a world link calls it on every commit
(`docs/zone/links.md`, "Character traversal"), and any later teleport calls it
too; none of them writes its own transfer. Its sibling without a mapping,
`PlaceEntity` ("Placement" below), shares its group and its `Mirrors` rules.

## The operation

```cpp
struct RigidRelocation
{
    Transform3f Mapping;                        // old space to new space
    std::optional<Transform3f> PoseMapping{};    // what an upright traveller's body goes through
    std::optional<Quatf> AimRotation{};          // what turns an aim, in the world; Mapping's rotation unless given
    std::optional<GravityFrameCause> GravityCarriedBy{};    // given, gravity goes through Mapping too, instead of the two above
    float TickFraction = 0.0f;                  // where in the tick it crossed
};

RelocationResult RelocateEntity(World&, EntityId root, const RigidRelocation&);
```

It moves the pose and never the storage: every member stays in its partition.
`RelocationResult::Group` lists the members it moved, root first, so a caller
that keeps the storage can record where the group now stands
(`RelocateThroughLink` does both for a link crossing, `docs/zone/membership.md`,
"Standing in another zone").
A crossing that also changes the entity's zone moves it afterwards with
`MoveEntitiesToZones` by the system that owns the `RuntimeWorld` (`MoveCrossed`
for a link, `docs/zone/links.md`), whose followers carry the group's held
records. The operation never infers a zone
from a position.

What moves is the root and its descendants through `Parent`
(`RootAndDescendants`, `world/transform/TransformHierarchy.h`). An attachment is
parented to what wears it, so it is one of them.

In order, it:

1. refuses a root that is gone, a root that has a parent (its transform is in
   its parent's space, not the space the mapping maps), a mapping that is not
   rigid (unit scale within `kRigidScaleTolerance`), and a group in which any
   member carries a component whose rule refuses. Nothing has changed when it
   refuses, and a refusal names the component by its stable name;
2. works out how each member's look and wish turn in its own gravity frame
   (`RelocationFrame::TurnsOf`), once and before any rule runs, so no rule depends on whether the
   gravity frame has been turned yet;
3. runs every `Maps` rule for every member, then every group rule once, then
   every `Mirrors` rule;
4. advances each member's `RelocationSerial`, records each member's
   relocation in `FrameRelocations`, and records its turn in the member's
   `RelocationTurns` when it carries one.

It runs on the owner thread outside any query. It is structural only when a
root needs a gravity frame it has not got ("Gravity that goes along" below), which a character never does, and when a
member has no `RelocationSerial` yet: the serial is
owed by `WorldTransformHistory` (its `DerivedComponents`), so anything drawn
between ticks, every character included, already carries it and is relocated in
place. The cost is a scan of every `Parent` in the World to find the group, then
rules times members: a one-off for an event, never a per-frame walk.

### Placement

`PlaceEntity(World&, EntityId root, Vec3d)` puts a root at a position without a
mapping: a teleport, a refused crossing put back at a dock's plane, a pawn held
at a zone that is not ready. It refuses a root that is gone, has a parent or has
no `LocalTransform`. The root and its descendants move by the same offset, each
member's transform history snaps instead of being carried, the `Mirrors` rules
run for the group as they do at the end of a relocation (so the physics body and
the character mover are told by the same two rules), and the focus that follows
the root, if any, moves with it (`ZonePlacement::RelocateFocusFollowing`). It
runs no `Maps` or group rule and records nothing in `FrameRelocations`; its
snaps advance each member's `RelocationSerial` at the next capture, as every
snap does.

### A turn in place

`FaceYaw(World&, EntityId, float yaw)` (`controller/Aim.h`) turns an entity to face `yaw` about its own up:
a relocation whose mapping turns about the entity's own position, so the position stays where it was, to rounding.
The body turns by what takes the way it faces to `yaw`, and its aim, through `AimRotation`, by what takes the
aim's yaw there, so the two agree afterwards even where they did not before. The pitch is kept. Everything else is
as any relocation: velocities turn with the body, its history is carried so the turn is drawn at once and not
swept, the serial advances and the turn is recorded in `FrameRelocations` and in `RelocationTurns` when it has
one. That last is what takes a turn the authority makes to the machine that owns the entity
(`docs/plans/networking.md`, section 7.5); nothing else carries it. A spawn at a player start and
`pawn.return_to_start` both use it (`docs/gameplay/pawn-kit.md`, "Where"). It refuses what `RelocateEntity`
refuses, a parented entity among them, and answers its outcome.

### Policy stays with the caller

The operation decides what a relocation does to state. Who may be relocated and
where to is the caller's, and so is whether the traveller stands upright
("Upright travellers" below). Link traversal refuses what it cannot carry through
a link: an authored zone-owned character, a destination not ready for it. None of
that is in the operation.

## Rules

A component that holds world-space state registers one rule in the World's
`RelocationRules` resource (`world/relocation/RelocationRules.h`). A component
with no rule holds none. A later component adds its own rule, from the feature
that owns it or from a game module; nothing edits the operation.

| Kind | Runs | For |
|---|---|---|
| `Maps` | under every rigid mapping | state that maps, turns or resets |
| `Mirrors` | after every `Maps` rule of the group | a backend's copy of relocated state |
| `Refuses` | never: the entity is refused | world-space state nothing defines carrying |

`SetRelocationRule<T>` registers one, `RefuseRelocation<T>` registers a refusal,
and `RelocateValue<T, fn>` adapts a function of the component's own value. One
rule per component; a second replaces the first. A rule may write components and
resources but not change archetypes, and sees the whole group in
`RelocationFrame::Group`. Group rules (`AddGroupRule`) run once per relocation
with the whole group. No engine component refuses today; the kind exists for one
whose state nothing can carry and nothing can end.

Classification is closed: `RelocationClassification` fails for an engine
component that has neither a rule nor a place in its list of components holding
no world-space state, so a new component is classified when it is added.

Each feature registers its rules beside its component registration, and
`RegisterEngineRelocation` (`world/RuntimeComponentSchema.h`) asks each in turn.
`RuntimeWorld` calls it, so every runtime World has them. Rules that reach a
backend need the backend and are installed by the host that owns it: the engine
calls `InstallPhysicsBackendRelocation` once the game's physics is registered.

### What the engine registers

| State | Rule |
|---|---|
| `LocalTransform` | mapped, on an entity with no parent; a child's is in its parent's space |
| `WorldTransform` | mapped |
| `WorldTransformHistory` | carried ("Presenting" below) |
| `KinematicState.Velocity`, `MotionBursts` velocities, `MotionImpulse`, `MotionAxisOverride.PlanarVelocity`, `LocomotionOutput` and `MotionRequest` velocity | turned |
| `LocomotionOutput` and `MotionRequest` up axis | turned with the pose |
| `MovementIntent.WishDir` (its rise is a share, and stays) | turned with the pose, in the gravity frame it is measured in |
| `SupportState`, `Immersion` | reset; support is found again by the first sweep on the far side, immersion at the head of the next step |
| `TetherSession` | a point anchor mapped; an entity anchor left alone; a leash whose holder does not cross too is dropped |
| `ClingSession` | anchor and normal carried with the pose when the surface is in the group; otherwise a forced `RequestLocomotionMode` to the free mode, so the mode's own exit ends it |
| `LookOrientation` | the aim turned ("Aim" below), in the gravity frame it is measured in, pitch held within the look's own limits |
| `CameraClearance` | let go; the camera's policy finds what it is near in the frame |
| `RigidBody` linear and angular velocity | turned |
| `PhysicsJoint` | where it was placed (`Placed`), mapped when it is known; a joint between two entities breaks when a crossing carries one of its ends and not the other, and, when it has a place of its own (an end that is the world, or a pulley), when it or an end crosses (group rule; `docs/physics/rigid-bodies.md`, "Authored joints") |
| `ProjectileMotion.Velocity` | turned |
| `ProjectileMuzzle.LastDrawnAt` | nothing: it carries the relocation serial it was drawn after, and is only measured against a pose with the same one |
| `ObservationMemory` | emptied |
| `DecisionAgent` | `ForgetDecisionPlace`: claim, target, destination and contact let go |
| `NavAgentRequest` | given again with a fresh id, so its route is planned from where the agent now is; a point order's point stays where it was, since it names a place in the world |
| sensor pairs touching the group | none: the next sample publishes Exit where it left and Enter where it arrived |
| contact lines that are in the group or out from a member | drawn home through their own exit, `RetractContactLinesOf` (group rule); a line out from a member that stays behind has its tip, transforms and history carried through the mapping, so it draws home on the instigator's side |
| `PhysicsBodyLink` | the live body teleported to the relocated pose, and a dynamic one's velocities set from the turned `RigidBody`, or turned where it has none awake; the others of its group, and the joints between them, go with it (`Mirrors`; `docs/physics/rigid-bodies.md`, "Body groups") |
| `CharacterMoverLink` | the mover moved to the relocated position without a snap (`Mirrors`) |
| `LinkCrossing` | ended; a link crossing sets its own state after relocating |
| `GravityFrame` | carried through the mapping where `GravityCarriedBy` says so, and otherwise left as it was ("Gravity that goes along" below) |

A rigid body's pose and a dynamic body's velocities are pulled from the backend
each step once the body exists, and a character's position is its mover's, so
writing the components alone would be undone by the next step. That is why the
two backend rules exist, and why they mirror rather than map: they read the
components the `Maps` rules already relocated. A relocation outside the physics
step is assumed; a relocation that splits a physics step is for the caller to
avoid.

### State another entity holds about a member

Some state about a relocated entity lives on another entity: a contact line's
tip and the leash it holds its instigator by, a tether whose anchor is a member,
a cling whose surface is a member. A rule for the holder's component, or a group
rule, decides it, since only the relocation knows the group. What is still
meaningful is carried (a tether's or cling's anchor that moved with the group);
what is anchored in the space left behind ends through its owner's own exit (a
contact line draws home, so its leash lets go). A line drawing home has its tip
carried with its instigator, so its span never stretches across the mapping
while it draws in. A tether whose anchor entity stays on the far side of a
mapping keeps that anchor in the space left behind (`docs/deferred.md`, "A
tether to an entity across a link").

A carried body (`BodyCarry`, `docs/gameplay/carrying.md`, "Through a link") has no rule. The
carry follows either of the two through a link, and measures itself in the gravity frame the
relocation left its carrier with. When either's `RelocationSerial` advances any other way it
lets the body go.

A seated character (`SeatOccupancy`, `docs/gameplay/seats.md`) has none either. When the
character or the vehicle is relocated, the character gets up, unless the vehicle takes it through a link
(`docs/gameplay/seats.md`, "Through a link").

### State that needs no rule

Searched for every component with a position, direction or heading member and
left without a rule on purpose. The list is data in
`test/runtime/RelocationClassificationTests.cpp`, beside every component that
holds no world-space state at all:

- offsets in the entity's own frame: `PresentationOffset`, `Attachment` offsets,
  `AimOrigin`, `HearingSensor.EarOffset`, `SightSensor.EyeOffset`,
  `SightTarget.SampleOffset`, `NavLink` offsets (authoring only);
- extents: `IrradianceVolume`, `ReflectionVolume` (and its capture offset), `WorldDock`,
  `LinkAperture`;
- records of something that happened where it happened, which stays there:
  `AbilityCueLog` entries and the places of an `AbilityRecord`'s pulse cues, each with the gravity frame it was made with;
- `NavAgentProgress`: it describes the order the reissue supersedes, and the
  follower replaces it when it plans again;
- `FlightSession`: it holds no world-space state;
- `PendingLookInput`: a World resource of look displacement not yet consumed. A
  displacement from the aim, not a heading, so it needs no turn once the aim
  has turned.

Pose state held outside components (the animation pose pool's model-space poses,
the camera's presentation state, the particle runtime's anchored instances) is
not the operation's: the pose pool is local to the skeleton, the cameras answer
a relocation in their own stage, and an anchored particle instance sees the
serial change and jumps (`docs/particles/runtime.md`, "Jumps").

## Upright travellers

A character's capsule stands along its own up, the world's unless something has turned
its gravity, through a mapping of any tilt. A relocation leaves that up as it was unless it is told to take it along
("Gravity that goes along" below). So whether a link is upright
is a question about the traveller: whether it keeps THEIR up. An ordinary doorway does nothing but turn someone on
the floor, and tilts someone who stands on a wall. All that follows is said of the traveller's own up and measured in
their gravity frame, so it is the same on a wall as on the floor of the same scene turned
(`CrossingInFrameTests`). Two things happen to a character where one happens to a
body that tumbles with the mapping:

- velocities and impulses go through `Mapping`. Speed is kept exactly;
- the aim is turned by `AimRotation`: `Mapping`'s rotation with a share of its tilt
  taken out, the more the opening entered stands rather than lies ("Aim" below);
- poses, the wished heading and up axes go through `PoseMapping`: the turn
  about the traveller's up and the move that leave them standing where
  `Mapping` takes its centre. The turn is the one the aim's yaw made, so body, aim and
  steering agree.

`PoseMappingAbout(mapping, centre, yaw, up)` (`math/geometry/3d/RigidMapping.h`)
makes one. A mapping that keeps `up` is returned as it is, so an upright link
gives the same bits with the field as without it. The caller adds to its
`Position` whatever more it moves the traveller by. Link traversal sets it for
characters, with the yaw change of the look. A character with no look is read as one
looking level along its body (`LookOf`), so a wall turns it as it turns everyone. A
projectile or a prop has none, and every one of its poses goes through `Mapping`.

Whether what is drawn of a body must come upright after a mapping is one question, `NeedsRighting(mapping,
bodyTurn, up)` (`RigidMapping.h`): is the up the mapping carried it to another than the up its own turn stood it along. It is so for
an upright traveller through a link that tilts them, and not so for a crate, for a link that keeps their up, or for a traveller
whose gravity went along. The record, the ring, the lean and the hold on the pitch all go by it.

A rule reads `RelocationFrame`: `MapPoint` and `MapVector` go through `Mapping`,
and `MapPose`, `MapPosePoint` and `MapPoseVector` through the pose's mapping,
which is `Mapping` again for a traveller without the field.

A mapping keeps an up when the cosine between that up and the mapped one is within
`kUprightCosineTolerance` of one (`KeepsUp`). `KeepsWorldUp` asks it of the world's: whether a link
is one a navigating agent may take (`ZoneCrossingRow::Upright`), which the cook asks too. `KeepsOwnUp` asks it of a turn
measured in a body's own space or its gravity frame.

### Gravity that goes along

Given `GravityCarriedBy`, each member's gravity goes through the mapping with it, and the name and entity in it are kept as
what turned it (`LastGravityFrameChange`). A world link that carries gravity gives it (`docs/zone/links.md`,
"Carrying gravity"). Then:

- a root with no frame is given one that turns nothing (`EnsureGravityFrameForTilt`), before any rule runs, where its up
  will not be the World's past the mapping. So a shot fired from the floor falls the turned way from there on.
  Where the World's up stays, it needs none. A member below the root is given none;
- the frame of each member that has one becomes `CarriedGravityFrame(frame, Mapping.Rotation)`, through
  `SetGravityFrame`;
- the root's body turns exactly as its stored frame did, about where `Mapping` takes its centre. That is
  `Mapping`'s rotation but for what storing a frame rounds off, up to 0.25 degrees;
- the look and the wish of a member that has a frame are not touched: they are measured in what turned.
  A member without one is turned by `Mapping` as ever;
- velocities go through `Mapping`, points and poses as above.

`AimRotation` is not given with it, since it settles how things turn. `PoseMapping` may be, with `Mapping`'s rotation, to put
the root elsewhere: a body is set down a little in front of the exit.

## Aim

An aim is a yaw about its owner's own up and a pitch from level, both measured in the owner's gravity
frame (`docs/physics/rigid-bodies.md`, "An entity's own gravity"). `TurnAim`
(`math/geometry/3d/AimAngles.h`) is the one place that works out where a rotation
points it: crossings, commands on the authority, replays, and the platformer
template's camera all ask it.

Two rotations come of a link. The link's rotation (`Mapping.Rotation`) carries the world from one
end to the other. The aim's rotation (`AimRotation`) turns an aim: the link's with some of its tilt
taken out, or the link's itself. Both are given in the world. `TurnInFrame` takes the second into the frame of each
who is turned by it, and that is what a look, `RelocationTurns` and `FrameRelocations` hold: a turn of yaw and pitch.

### What turns an aim through a link

Not always the link's whole rotation. Walking through a wall, a player is upright and looks
level; if the other end lies in a floor, the whole rotation would bring them out looking straight
up, or past straight down when they back in looking a little down, which turns their
heading round. Falling into a floor, they look where they fall, and the whole rotation is
right: straight down comes out looking straight out of the wall.

So the opening **entered** decides, by whether it stands or lies: a wall stands, a floor lies.
`AimRotationThrough(rotation, entryNormal, up)` (`AimAngles.h`) takes a share `t = 1 - (entryNormal . up)^2`
of the link's tilt out. With all of it out, someone who walked in level comes out looking level and away
from the exit; `t` is how much of the shorter way there from `rotation` is turned.

| Entered | `t` | The aim |
|---|---|---|
| a wall | 1 | Comes out looking as far up or down as it went in. Every aim turns its heading by the same angle, and the way back through the inverse is exact. |
| a floor or a ceiling | 0 | Goes through the link's whole rotation, the same bits as without the rule. |
| a slope | between | At 45 degrees, half the tilt is taken out. |
| any opening of a link that keeps the walker's up | any | The link has no tilt to take out: the whole rotation, the same bits. |

`StancePast` (`movement/StancePastLink.h`) is the one caller that decides it, by the up the character
stands along. Link traversal hands it on as
`RigidRelocation::AimRotation`. A relocation that gives none turns aims by its mapping.
Only aims, and through them headings, are turned by it. Velocities, points, projectiles,
particles and a camera's boom go through the mapping.

Someone who walks into a wall comes out looking away from the exit however it is rolled, whichever of its
edges is up. An exit's **roll** is its turn about the way it faces, counted against the entry's: two walls rolled
alike count as not rolled. Its **lean** is how far it is off lying flat in a floor or a ceiling: 0 degrees is
flat, 90 is a wall. The roll is taken out first and the lean after it. For an exit that is not rolled
that is the shortest turn from where `rotation` took up, back to up, and it is worked out as that.

### Where the rule has a seam

A **seam** is a way of hanging an exit where a small change of its angle turns a walker's heading a long
way. The rule has a few, put where levels least often meet them.

An exit lying flat has no downhill side, so its up says which way is out: a walker comes out of a
floor looking away from the exit's up, and out of a ceiling along it. An exit that leans is walked out
of downhill, the level way it faces. The two are added, so that a hair of lean in a floor turns nobody round
(`LevelWayOut`, `AimAngles.cpp`). With unit vectors `m` the way the exit faces, `v` where the link takes
the walker's up in the exit's plane and `up` the walker's own up, the way out is along

`(m - (m . up) up) + s (m (v . up) - v (m . up))`, with `s = sin(12.7 degrees) = 0.22`

For an exit not rolled both parts point the same way. For a wall they do up to a quarter turn of roll; past
it they oppose, and the first, always the longer there, wins. They cancel at two exits only: rolled exactly
half a turn and leaning 12.7 degrees, one facing up and one facing down. Those are the seams of an entry in
a wall.

- An exit that leans more than 12.7 degrees never brings a walker out facing it, at any roll.
- One that leans less and is rolled more than about a quarter turn can bring them out looking uphill,
  over the opening, as it would lying flat.

**Why there is one at all.** A walker's way out is a level direction for each way of hanging the exit, and no
such choice is continuous over all of them (a sphere cannot be combed flat). Walls rolled any way look
straight out and unrolled exits have to stay as they are, which leaves at least one seam among the exits
facing up and one among those facing down. A rule that treats left and right alike has to put them at a roll of half a turn.

**Why at 12.7 degrees.** Upside down on a ramp steeper than the seam, an exit is walked out of downhill; on a
gentler one, uphill. 15 degrees is the step Kyusu's rotate handle snaps to, so the seam has to be below it.
It cannot be clear of every ramp: 12.7 lies between 1 in 5 (11.3 degrees) and 1 in 4 (14.0), and
on those, near half a turn, 1 degree of roll turns the heading by 9 degrees and 2 degrees by 18. On a 15 degree
ramp it is 5.5 and 11. Nearer flat, a floor that leans 1 degree would turn people further from where a
flat one does than the 4.5 degrees it does now.

**What roll does to a ramp.** An exit that leans and is rolled part way brings a walker out nearer downhill
than the shortest turn back to up would. By how many degrees of heading, for an entry in a wall:

| Lean of the exit | Rolled 30 degrees | 60 | 90 | 100 | 135 |
|---|---|---|---|---|---|
| 1 degree | 2 | 3 | 4 | 4 | 3 |
| 3 degrees | 4 | 8 | 10 | 11 | 9 |
| 5 degrees | 6 | 12 | 17 | 18 | 18 |
| 10 degrees | 9 | 18 | 29 | 32 | 44 |
| 20 degrees | 10 | 22 | 39 | 46 | 81 |
| 45 degrees | 8 | 18 | 33 | 40 | 79 |

**Entered by a slope** only part of the tilt comes out, and with an exit rolled half a turn that part can come
out either way about the way it faces. That is one more seam, about 0.06 degrees past half a turn, so that an
exit hung exactly upside down is on one side of it. Across it a walker's heading changes by, in degrees:

| Entry facing up | Exit leaning as the entry does | Exit in a wall | Exit facing 60 degrees down |
|---|---|---|---|
| 10 degrees | 0 | 1 | 7 |
| 30 degrees | 0 | 21 | 61 |
| 45 degrees | 0 | 48 | 130 |

**At run time.** The rule asks about each traveller's own up. For everyone on the floor the level's layout alone
decides who meets a seam; one whose up is turned can meet a seam at an exit where nobody else does.

**For a designer:** on a ramp near 12.7 degrees (1 in 5, 1 in 4), hang an exit exactly upside down or well away
from it, never a degree or two off.

Two things follow, and are meant:

- The drawn view starts where the link carried it and turns to the aim over 0.3 s
  (`docs/gameplay/camera.md`, "Righting"). A shot in that time goes along the aim, where the view is
  going, not where it is drawn.
- The way back is a link entered by its other opening. Someone who comes up out of a floor looking
  level and falls straight back in without looking down comes out of the wall looking as far
  up or down as their neck goes, as anyone does who walks over an opening in a floor looking level.
  They face the way they first went in, so the key they walked in with, still held, walks them in again.

### Yaw and pitch

- A rotation that keeps the aimer's up only adds its turn to the yaw, but still clamps an
  aim already outside the look's limits to them.
- Every direction is some yaw and pitch, so the direction is kept exactly. Only
  the roll is lost, which yaw and pitch cannot say.
- The yaw comes from the level part of the turned direction. Where its pitch is
  past the limits, the pitch stops at the limit and the yaw comes from the turned
  up vector, unless it is past by no more than rounding (a thousandth of a radian), so
  an aim held at the limit keeps its yaw when it is framed back and turned again.
  Looking straight up with the top of the head towards a wall is facing
  away from that wall.
- With limits narrower than the poles and an aim rolled far over, the up vector's
  yaw can be well away from the direction's. The engine's default limits are ten
  degrees from the poles.
- `TurnedAim::YawChange` is how far the yaw turned, at most half a turn. The
  wished heading turns by it.
- `AimBeforeTurn` undoes a turn made with the default limits, the poles, at every
  aim, whole turns of yaw included. Commands are framed with those, so framing
  one never clamps. A turn that a look's own limits clamped cannot be undone
  exactly: a predicted crossing that is refused gives the aim back less what the
  limit took. A crossing entered by a wall takes none. Nor does an aim remember the
  roll a crossing lost, so where one command is carried through several tilted crossings
  and ends past the limit, its yaw there is its own machine's; the next command sampled
  after them agrees again.

## `RelocationSerial`

A replicated per-entity counter (`world/relocation/RelocationSerial.h`), owed by
`WorldTransformHistory` and otherwise added by the first relocation, advanced by
one on every relocation of the entity and of each entity below it, since each
one's world pose jumped, and on every unmapped snap (below). A replicated entity drawn between ticks sends the zero
once in its first snapshot; after that it costs nothing until it changes. A consumer that
remembers the value it last saw knows the entity moved discontinuously since then
when the two differ. It may wrap. Two serials close together are ordered by
their wrapping difference (`SerialBefore`). `RelocationSerialOf` answers zero
for an entity never relocated.

It is predicted state: a client's own pawn advances it when the client predicts
a crossing, and reconciliation restores the authority's value before replaying
(`docs/plans/networking.md`, section 7.5). On a mirror, the value in the world is
the serial of the pose being drawn, which changes on the same tick the drawn
pose jumps.

It answers the question for any clock: remote interpolation, pawn commands, and
a presentation consumer that keeps its own history of an entity's pose
(an emitter that emits along an entity's path) can each compare it. It is not
saved: a load is a discontinuity of its own.

It is the one discontinuity signal: nothing else counts jumps.

Beside the count it holds `LeanTurn`, the turn off standing that the crossing which made this value
carried the body with ("Righting a mirrored body" below). `AdvanceRelocationSerial` is the one way the count
moves on and writes both, and a client copies both from what it was sent, so a turn never stands beside a
later serial.

A move that places an entity rather than carrying it through a mapping (a
spawn's placement, `CharacterMoverPool::SetPosition` for a debug or dock-clamp
placement) snaps the history.
`RequestTransformHistorySnap` is where every such snap is asked for, and it
advances the serial there, so a new caller gets it without asking. It records
nothing in `FrameRelocations`, since there is no mapping to carry anything
through. It advances once per capture: a request on a history already waiting
to snap, including a new history's first snap, which has nothing drawn before
it, adds nothing. A frame-wide temporal discontinuity snaps every history and
advances nothing; it moves no entity. A relocation followed by a snap advances
it twice.

Only the simulation authority advances it on a snap (`IsSimulationAuthority`).
A client mirrors the authority's serial, and a snap a client asks for is its own
correction (a prediction replay, a mirrored projectile's first draw): advancing
the mirrored value there could make it equal to the authority's next one and
hide that jump. So a presentation consumer on a client does not see its own
correction as a jump: `PresentationSampleOf` (below) draws one serial behind
only for a snap that advanced the serial (`HistoryState::SnappingCounted`), and a
correction is drawn after the serial it already had, before its capture and after.

### The serial of a drawn pose

The serial moves when the jump is made, which is not always the frame the drawn
pose jumps. A relocation is drawn across at once, but a crossing is drawn on the
side it came from until the alpha it crossed at, and a snap is drawn at the old
blend until the capture that closes its tick. `PresentationSampleOf`
(`world/transform/PresentationPose.h`) returns the drawn pose with the serial of
the entity whose pose decides it (its own history, or the nearest one up its
parent chain), one behind while that history is drawn from before its latest
jump that advanced the serial. A snap that a mirror or a reconcile made after
setting the serial itself says so with `RequestTransformHistorySnapForSerial`,
and is drawn from before in the same way. A consumer comparing the serial
with the one it last saw sees the jump in the frame it is drawn, at any frame
rate (`docs/core-systems-map.md`, "Pose discontinuities"); particle anchoring is
the first such consumer (`docs/particles/runtime.md`, "Jumps").

## `RelocationTurns`

A replicated per-entity ring (`world/relocation/RelocationTurns.h`) of the
rotations of the entity's last `kRelocationTurnDepth` (8) relocations,
keyed by the serial each one advanced to. Each has two: the mapping's own, in the world, and what it turned an
aim by, in the entity's gravity frame ("Aim" above). Beside them is a bit for each, whether what is drawn of the body needs
righting after it (`NeedsRightingBits`). An owner corrected through a crossing it missed has no other way to tell a
link that tilted it from one that took its gravity along, once a second crossing hides how the first left it. Every serial after its `Floor` is
accounted for: `NetSetOwner` starts the floor at the entity's current serial
when ownership adds the ring (`StartRelocationTurns`), so a relocation from
before it is never mistaken for one that turned nothing. A serial with an entry
turned the world by that entry's own rotation (`TurnRecordAt`, read by the camera's righting, `ViewRighting`). A
serial with no entry turned nothing, as a placement does. `AimTurnBetween` composes what turned an
aim from one serial to a later one, and its conjugate takes an aim back, at any tilt. It answers nothing
for a serial older than the floor, which an eviction raises, or for one the
entity never reached. `NetOwner` owes it (its `DerivedComponents`), and it is
sent to the owner only. Commands sampled under one serial and run under another
are carried through it, and so is the owner's aim after a mispredicted crossing
(`docs/plans/networking.md`, section 7.5). The limit is the ring's depth. A
command older than that runs as sampled, and the run is counted where it happens.
The cost is 300 bytes per owned entity, and on the wire the rotations, 256 bytes,
to the owner on each relocation.

The aim's rotation is kept whole, not as the share of tilt taken out: reading the share would need
the up the crossing was judged by and the opening it entered, which are gone by the time a command
is read.

## `FrameRelocations`

A World resource listing the frame's relocations in order: entity, the root it moved with, serial after, mapping,
the pose's own mapping, the aim's rotation in the entity's gravity frame, the world pose before, the root's up, tick
fraction and tick. A consumer that wants
to carry its own history across reads the mapping; one that only needs to reset compares
serials and never reads it. The two mappings and the pose before say where a view carried
whole through the link would be and where it settles, which `TimedCrossingOf` gives the
righting of a view and of a body (`docs/gameplay/camera.md`, "Righting"; "Righting a body" below).

The tick is the number of ticks the clock has run once the capture that takes the
relocated pose is made, so a relocation is at `(tick + tick fraction)` times the tick
length on the presentation clock (`PresentationClock`), whether it was made in a tick or
between two. The host sets it with `SetFrameRelocationsTicksRun` after each tick, to the
ticks run so far; the engine does that at the end of each fixed tick. A host that never
calls it times every record at tick one, so a consumer that reads the time sees a
crossing long past. Particle anchoring reads the record too: a world-space effect on an
entity carried through a link lays its trail up to the entry and on from the exit
(`docs/particles/runtime.md`, "Jumps").

The engine's `EndFrame` phase empties it with `ClearFrameRelocations` after the
`EndFrame` systems have run. A host that drives its own frames (a test, a tool
that ticks a World by hand) calls `ClearFrameRelocations` at its own frame end;
one that never does sees the record grow by one entry per member per
relocation.

Its bound per frame is the sum over the frame's relocations of each group's size:
the members moved, times how often. It keeps its storage across frames, so a
frame with no more relocations than an earlier one allocates nothing, and
`FrameRelocations::HighWater` reports the largest frame seen. Both the frame's
count and the high-water mark are reported with the frame's timing sample
(`TimingWorldCounts`): the timing panel shows them, and a frame capture writes
them as `relocations_count` and `relocations_high_water_count`. There is no cap:
each entry is an event something caused, and the work is proportional to it.
A prediction replay drops the entries it recorded (`DropAfter`). They re-derive
relocations the frame already reported, or the replay snaps the history
instead.

Beside them it keeps the frame's `MirroredCrossing`s ("Righting a mirrored body" below), at most one a
tick for each mirrored body, with the same tick, emptied with the rest and in neither count. They say what a body is drawn
as and nothing of a mapping, so what carries its own history across does not see them.

## Presenting

`WorldTransformHistory` blends the last two captured poses at the frame's
presentation alpha. A snap would draw a relocated entity at its new pose for the
whole frame, losing up to a tick of its motion exactly when the player watches
it cross. A relocation is carried instead:

- the relocation marks the history `Carrying` with the mapping (a rotation and a
  translation; a rigid mapping has no scale) and the tick fraction. A frame drawn
  before the next capture, which only a relocation outside a tick allows, draws
  the blend carried through the mapping: where the entity now is;
- the capture that closes the tick stores `Previous` carried through the mapping,
  so `Previous` to `Current` is continuous motion in the new space, and marks the
  history `Crossing`;
- for a presentation alpha before the crossing fraction, the blended pose is
  carried back through the inverse mapping: the entity is still drawn on the
  side it came from. At and after it, the blend is drawn as is;
- an upright traveller's position is carried along the link's own mapping and its
  rotation by its upright turn, so it is drawn going into the plane where it
  comes out of it. What it is moved by beyond the mapping, to where it stands up
  clear of the rim, is kept apart (`PoseCarry::Shift`) and drawn only after the
  plane, over the rest of the tick;
- the root's own up from before the relocation is kept beside them (`CrossingRootUpBefore`), since a link that carries
  gravity has turned the live frame already. `RootUpBeforeCrossing` gives it to what must go by the side drawn;
- the next capture clears it.

A tick fraction means where in the tick that the next capture closes the entity
crossed, which is where the presented blend crosses. It defaults to zero, the
right answer for a relocation outside a tick: drawn on the far side for the whole
of the next blend. A relocation with no continuity worth keeping is followed by
`RequestTransformHistorySnap` on every member. The history's lifecycle is one
enum (`Snapping`, `Steady`, `Carrying`, `Crossing`), so a snap outranks a carried
relocation whichever was asked for first: carrying a snapping history does
nothing. A second relocation before the capture composes with the first and
crosses at the later of the two fractions; one blend cannot show two crossings.

`ResolvePresentationPose` decides which side of a relocation an entity is drawn on.
Every other question about a drawn pose (`world/transform/PresentationPose.h`) is answered in the
same file, so from the same side. `PresentationPoseOf`, mesh and shadow-caster
extraction and presentation-domain transform propagation all go through them, so
cameras, attachments, children and extraction agree. A child is drawn through
its parent's resolved pose.

### Righting a body

An upright traveller comes out of a link that tilts them turned over at the plane:
`Mapping` would have it lying on its side and `PoseMapping` stands it up. Which links do is judged by the
traveller's own up ("Upright travellers" above): from floor to wall for someone on the floor, and an ordinary
doorway for someone who stands on a wall. One that takes their gravity along rights nobody. It is drawn first
exactly as the link carried it, then turns upright over `camera.righting.seconds`, on the curve
every righted view uses (`docs/gameplay/camera.md`, "Righting"). Only the drawing leans. The
simulation, collision, traces, saves and the wire hold the upright body throughout, and are the
same bits with the setting at zero.

**What starts it.** `PresentationLeans` (`world/transform/PresentationLeans.h`), a World resource
of this machine alone, reads the frame's `FrameRelocations` once, at the top of
`FramePhase::Update`, before anything reads a drawn pose. A process that presents nothing, as a
headless server, does not run it. A record whose `PoseMapping` turns
otherwise than its `Mapping`, by the root's up (`NeedsRighting`, `FrameRelocation::Up`), starts one for each member of
the group that carries `WorldTransformHistory`. A crate or a bolt goes through whole, so it has
nothing to come upright from, though its own two mappings differ by the hair that clears the
exit's plane. An upright link starts nothing, nor does one that takes gravity along, and either crossed mid-ease carries what is left. A
body another machine moves has no record here and starts from what it is told ("Righting a mirrored
body" below). The
resource is added with the first body that needs it: a game without tilted links has none.

**Where it is kept.** The frame's lean is a `PoseLean` on `WorldTransformHistory`, read while its
`Stance` is `Righting`, which is one branch a resolve for every other body. `ResolvePresentationPose`
and `ResolvePresentationPosition` apply it, so everything that draws from a history leans together.
The lean takes back all the body was moved by to stand up, and a crossing's shift is itself drawn
over the rest of its tick, so `LeanOffPlacedPose` adds what of it is still to be drawn, once, for a
body and for a view. A body drawn before its crossing has no lean from it.

**Which pose to ask for.** `world/transform/PresentationPose.h` gives two. What is drawn on the body
or attached to it takes `PresentationPoseOf`, the pose drawn. What aims, places a view or measures
from the body takes `PlacedPoseOf`: where the body is placed, without the lean, which it comes
upright to. `PresentationSampleOf` and `PlacedSampleOf` give the same with the serial. The two are the
same bits unless `IsDrawnLeaning`, so a wrong choice shows only after a tilted link.

| Reader | Pose | Why |
|---|---|---|
| Static and skinned mesh extraction, shadow casters, meshes standing in another zone (`ExtractedPoseOf`) | drawn | the picture; a skinned palette is in the body's own space, so it follows |
| `StraddlingMeshTable`: both halves, and the point a root crosses by | drawn | the cut must run through the mesh as it is drawn |
| Presentation propagation: children, attachments, what is held in a view | drawn | composed onto the body where it is seen |
| `PresentedSocketPose`, particle anchoring | drawn | an effect stays on the hand it is on |
| A contact line's root and tip | drawn | the root turns with the body it is held by |
| `SoundPlayer` | drawn | a sound comes from where its thing is seen |
| `ViewRighting`, both the camera and its rig | placed | it adds the view's own lean, and would lean twice |
| `PresentedFrame::Placed` and the rig the eye is measured from | placed | the view is that place with the view's lean on it |
| `PresentedFrame`'s offset for what is held in the view | drawn | it is composed onto the camera as propagation draws it |
| The platformer's orbit pivot, `KeepEyeClearOfFluid` in the first-person templates | placed | each places a view that rights itself |
| Camera shake falloff, camera tilt | placed | a body turning over is not a movement of the view |
| Fluid disturbance | neither | reads the captured poses in the tick |
| `IsDrawnBeforeTiltingCrossing` | neither | asks which side of the plane, which a lean does not change |
| A light on the body entity itself | neither | light extraction reads `WorldTransform`, one tick at a time; one on a child leans |

**What a tick may read.** Presentation propagation writes `WorldTransform` on children, and systems
that run before a tick's own propagation read what it left. So `RunExtractionPhase`
(`app/PresentationPhase.h`) propagates, extracts, and then has `TakeLeansOffDescendants` give whatever
hangs below a leaning body the transform it would have had under an upright one. It visits the
descendants of the roots of the bodies leaning and writes those the lean moved. What stands in a presented
view (`InheritsPresentationOffset`) stays where that was drawn, as it did before.

**What ends it.** The time running out, on the upright pose exactly. A snap, a placement, a
frame-wide discontinuity and a zone that stops running end it on the component itself
(`EndRighting`), and a history lost and added again starts upright, so an entity never inherits a
lean. A jump after the last crossing followed, the entity's death and a setting of zero end it at
the next frame.

**Limits.** 64 bodies at once (`PresentationLeans::kMostBodies`) and 4 crossings of one
(`LeanFollower::kMostCrossings`: the one eased and those waiting to be drawn past). Sixty-four is a
chosen number, not a measured one: it fixes the storage, about 17 KB, and the work of a frame, and
running out costs a body no more than its turn. A body with parts that keep their own history takes
one for each, and they have room together or not at all: a body that leaned while its pack hung upright beside it
would look worse than neither leaning. That holds for one moved here and one mirrored, and for one already
leaning that crosses again with a part there is no room for. Past either limit the body stands upright at
once, as with the setting at zero. Each that does is counted (`Refused`) and logged once when a run of such frames starts and once when it
ends. Nothing else is affected: what already leans goes on. A crossing the body is already drawn
past takes no room, since only the last passed is eased from, so a frame that made any number of
them, a camera's included, keeps the last.

**What it looks like.** A capsule turns about its centre and is tallest standing, so in the air no
part of it goes below its settled feet. One moved up to stand, out of a wall's exit close to a floor,
rises as it turns, and dips into that floor by up to about 13 cm mid-way
(`docs/zone/links.md`, "Crossing upright", for how far it is moved). A child with a history of its own
eases to its place in a straight line while its body turns, so it cuts inside the arc: a pack 0.3 m
from the centre is drawn up to 9 cm nearer at half way through a quarter turn.

### Righting a mirrored body

A client draws the characters other machines move from what the authority sends. The way one was carried
through a tilted link is sent with its serial: `RelocationSerial::LeanTurn` is the difference between how
the link would have it lie and how it was stood up, in the body's own space. With `B` the body's rotation
on entering, `M` the mapping's and `P` the pose mapping's, it is `(P B)^-1 (M B)`: what
`LeanAfterCrossing` gives for the body itself. So the client draws `standing * LeanTurn` first, whatever
way the body has turned by the snapshot that tells of it, and does not need the link. The turn in world
space (`M P^-1`) would come out wrong for a body that had turned since. It is the identity for a jump, a
body carried whole, an upright link and everything below the root, which leans with it.

What each machine knows of one crossing, and when:

| Machine | Knows | Draws |
|---|---|---|
| The authority | the record in `FrameRelocations`, on the tick | the body from the record; a server without a window draws nothing |
| The owner that predicted it | its own record, on its own tick. A replay's records are dropped | body and view from that record, once. The authority's copy goes to the prediction shadow and starts nothing |
| The owner that missed it | `RelocationTurns`, when the correction lands between two ticks | the view, from the ring; the body stands at once |
| A client watching | the serial with its turn, when the snapshot arrives; the pose under it, some ticks later | the body, from the frame that serial is first drawn |
| A spectator following it | the same | the body as above, and the view from the same turn |

`ReplicationInterpolation` keeps the turn with each sample. When the serial it presents is the one after
the serial drawn and its turn tilts, it records a `MirroredCrossing` in `FrameRelocations`, in the tick
that snaps the history. That holds the turn and the body's rotation in the world as drawn on either side (a
client may have hung the body from something of its own, whose space its pose is then in), which give
back the mapping's rotation, so a view or a part still leaning from an earlier crossing is carried on.
`PresentationLeans` reads it after the frame's ticks, so the snap is past and does not end the lean, and
`ViewRighting` reads the same one for a camera on the body. From there both are what any other crossing
is: `LeanFollower`, the same time, the same limits and the same report. The time is counted from the
tick whose capture first draws the body past, which is all a client knows of it. The body and the view read it from
the one record, and it does not depend on the frame rate. Each part below the body with a
history of its own is followed too, carried about the body's centre; finding them scans every `Parent`
once for each crossing, as the relocation itself does.

**Two sources for one turn.** An owner's view of a crossing it missed is righted from `RelocationTurns`, and
everything else that is told of a crossing from `LeanTurn`. The two can differ by `LeanTurn`'s rounding, up to about
0.06 degrees: the ring is sent whole and the turn beside the serial in 12 bits a component. Both stay.
The ring carries commands and aims across a crossing, so it needs the mapping's own rotation and what turned the aim,
for the last eight relocations, exactly; only the owner needs that, and at 256 bytes only the owner is sent it. The
turn is one crossing's, about the body and not the world, and small enough for everyone. No view reads both for
one crossing: a predicted pawn's crossing leaves no `MirroredCrossing`, and a mirror is not sent the ring.

- **What gives none.** A serial more than one after the one drawn (two crossings between snapshots, or a
  teleport in the same one), and the first pose drawn from what the authority said: a client that joins,
  or sees the body again, does not know when it crossed.
- **What ends one** is what ends any, and an upright link or one that takes gravity along: the wire says the same of
  those as of a jump, so the body stands at once. A second tilted crossing goes on from what is drawn.
- **What differs from the machine that moves it.** How far the body was moved to find room is not sent, so
  the lean is a turn about where the body stands, and it starts at the snapshot's pose rather than at the plane.
- **What it costs.** The turn is sent at a transform's precision, 12 bits a component: 6 bytes, when it changes.
  That is with a tilted crossing and with the next move that is not one. The first
  snapshot of something no tilted link has carried leaves it out. A record that names the serial also has one more mask
  bit, which for a peer's own pawn is every snapshot that names the pawn. In memory it is 16 bytes beside the count.
- **What it does to capacity.** Nothing until a tilted link is crossed, but for that mask bit
  (`docs/plans/networking.md`, "Measured").

## The frame-wide discontinuity bus

`TemporalDiscontinuityReason::Teleport` is not published by a relocation. The
bus is frame-wide: marking a discontinuity collapses every entity's transform
history for the frame and tells every subscriber to drop its history. A
relocation is a per-entity event; the serial and `FrameRelocations` are its
signal.
