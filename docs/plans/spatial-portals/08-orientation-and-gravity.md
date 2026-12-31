# Orientation and Gravity

Status: execution specification, revision 2 (2026-12-16), approved by the owner. Carried links are built (data, crossing,
prediction, map), and so is Kyusu's preview of who arrives. Read at `9d3d9eed5`.
Owns stages 16.0 and 16A to 16F. Reviewed twice with Gemini, before
section 2.3 took its present form; section 10 records what changed.

The character's half of stage 16E is built ahead of 16B: every traveller is under world
gravity today, so a preserved crossing needs no `GravityFrame`. Sections 3 to 5 are marked
where it settled otherwise. The contract is in `docs/zone/links.md`, "Crossing upright",
and `docs/gameplay/relocation.md`, "Upright travellers" and "Aim".

Delivers:

1. Link apertures that a character can cross at any orientation, flat floors and
   ceilings included.
2. Two behaviours per link, as authored data:
   - **Preserved** (default): pose, velocity and view go through the mapping; the
     traveller's gravity does not change; the view rights itself smoothly.
   - **Carried**: the traveller's gravity goes through the mapping too. Nothing
     changes from its own point of view.

Rotation alone never changes gravity.

Consumers: Loss Function (carried doorways as level architecture), and a
first-person dungeon with a gravity gun (props thrown through links, a crate
falling along a wall with the player following; both behaviours in one level).

## 1. What exists

| Area | Today | Where |
|---|---|---|
| Tilted links | Everything crosses, characters under world gravity included (16E's first half). A navigating agent is refused (`CrossingRefusal::NotUpright`) | `docs/zone/links.md`, "Crossing upright" |
| Floor to ceiling | Keeps world up and works (16A) | `docs/zone/links.md`, "Openings in a floor" |
| Floor openings | Before 16A a default character standing on a floor aperture reached 2.59 m from the plane (centre 0.92, half height and hysteresis 0.95, probe 0.72) and the reach was 2.5 m, so `Choose` answered `BeyondReach` and the uncut floor stayed solid. The reach is now derived from the capsule and the speed limit, 3.2 m | `CharacterApertureReach`, `LocalCollisionSets::ReachMargin` |
| Up axis | Locomotion, composition and the mover's request carry an up axis, the character's own (16B) | `movement/components/MotionChannels.h` |
| Capsule | Stands along the request's up axis (16B). Before, `CharacterMover::Move` set up and never rotation, so it stayed world-vertical | `physics/CharacterMover.cpp` |
| Gravity | One per World, owned by `WorldGravity` (16.0, section 2.3). Each character stores a `GravityFrame` (16B, section 2.1) and stands, falls and walks by it | `world/WorldGravity.h`, `world/GravityFrame.h` |
| Bodies | Jolt has a scalar gravity factor per body and no direction | `RigidBodyBinding::SyncToPhysics` |
| Look | Yaw and pitch in the entity's `GravityFrame` (16B). Before, about world up, read that way by `AimOf`, `AimFacing` and every template's steering and camera | `controller/` |
| Prediction | `RelocationTurns` keeps each relocation's two rotations, the link's own for the camera's righting and what turned the aim for commands and replay | `docs/plans/networking.md` 7.5 |
| Bodies through links | Not built. Portal Stage 7 waits on physics Stage 1f. Nothing feels a body through a link before Stages 10 and 11. No grab mechanism exists. | `04`, `docs/plans/physics-overhaul.md` |
| Editor | `LinkFaceOf` reads a face at any angle: upright within about 10 degrees of vertical, a floor or ceiling within about 10 of horizontal, a slope otherwise | `document/LinkAuthoring.cpp` |

What the physics overhaul supplies so far: impulses and mass, contact events and a
contact predicate, pair exclusion, a fixed joint, cross-platform determinism. None of it
is a gravity direction.

## 2. The mechanism

### 2.1 One component

Built, on every character. It stands, falls, walks, looks, aims, faces and is drawn by it:
`docs/physics/rigid-bodies.md`, "An entity's own gravity".

`GravityFrame { Quatf Rotation }`: applied to world up, it gives the entity's up.

- Gravity is `Rotation` applied to the world's gravity; up is `Rotation` applied to +Y.
- `LookOrientation` yaw and pitch, and `MovementIntent::WishDir`, are measured in it.
- On every character through `CharacterMovement`'s derived set, because prediction replay
  may not change archetypes. On a projectile only while its up is not the World's (built), and optional on a rigid body.
  Absent means the world's gravity and costs nothing.
- Replicated at full precision, predicted, saved, and authorable, so a prop or an agent
  can be placed already standing on a wall.

A direction alone is not enough: yaw needs a zero, and a frame derived from a direction
has a singularity. With world-up as the reference it falls exactly on the ceiling, where
this feature puts people.

### 2.2 One writer

`SetGravityFrame(world, entity, rotation, cause)` is the only writer. A link is one
caller; a volume or a moving platform would be another. It:

- snaps tilt: when up is within a named tolerance of a world axis it turns the frame
  by the shortest arc onto that axis, algebraically, keeping the turn about it;
- takes rounding off that turn: within 1e-5 radians (0.0006 degrees) of a multiple of 45 degrees it is
  that multiple, so a loop of doorways does not drift. The tilt snap alone was planned, on the
  ground that a snap of yaw is a turn nobody asked for. Measured, it did not hold: all ten test loops
  came back with other bytes after one lap, off by up to 0.00003 degrees, and up to 0.03 after a thousand,
  because the links' own turns are rounded. At this size it takes nothing a level or a player put
  there. A loop that never passes such a multiple keeps its rounding;
- normalizes and fixes the sign of the quaternion by W, then X, Y and Z, so equal frames are
  equal bytes, half turns included. The first non-zero component was planned; it put
  the change of sign next to the identity, where a leftover of 2e-7 in Y chose it;
- records the cause for inspection: what did it, the entity behind it, tick, previous up. Built
  (`world/GravityFrameChanges.h`); a link gives its own entity.

"Falls as the world does" is asked of up, never of the whole rotation: a walker may come
back to the floor with a frame turned about +Y.

Two sources contending for one entity are not arbitrated; the last writer wins. Deferred
until a second source exists.

### 2.3 One gravity

Built by 16.0. Before it nothing owned gravity. Physics, locomotion, the character phase
and particles each held their own 9.81, as did the defaults of `CharacterMoveRequest` and
`PawnReplayRequest` and two editor previews. No code set any of them. They agreed only
because the same number was typed each time. Up was a separate constant, so up and gravity
could disagree.

- **Owner.** A World resource, `WorldGravity { float Strength }`, in the `world/` layer
  (`world/WorldGravity.h`). Not `PhysicsWorld`: characters move in hosts without physics,
  and particles do not depend on it. Its member initializer is the only place the number
  is written.
- **No resource is the default.** A World without one answers with `WorldGravity{}`. Some
  twenty tests, tools and previews build a World with no shared setup; an install step
  they could each forget would be the same fault again.
- **One question.** `WorldGravityOf(const World&)` answers `Gravity { Vec3d Up; float Strength }`,
  with `Acceleration()` derived, so up and gravity cannot disagree and a world at zero
  strength still has an up. `GravityOf(world, entity)` takes an entity and reads its
  `GravityFrame`; what moves a character asks that.
- **No passing it around.** Constructor arguments, members and getters on
  `FreeLocomotionSystem` and `CharacterControllerSystem` go, and so do the gravity and up
  arguments of `StepCharacterTick`, `StepScaledCharacterTick`, `CharacterMoverPool::Drive`
  and `Step`, and the fields of `PawnReplayRequest`. `DilatedCharacterStepSystem` stops
  holding the locomotion system for it. What stays is the pure kernel that takes values,
  `StepFreeLocomotion`, and `CharacterMoveRequest`, whose fields lose their defaults so a
  caller that leaves them out does not compile. Loops read it once, before the loop.
- **Physics is told.** `PhysicsStepSystem` gives the value to `PhysicsWorld` before a step,
  which sets it in Jolt only when it differs and then wakes what sleeps. This is the one
  copy, it goes one way, and `PhysicsWorld::GetGravity` goes: projectiles ask the World.
  `PhysicsWorldConfig::Gravity` stays as the construction value for a physics world used
  with no World, and takes its default from `WorldGravity`.
- **Strength is not authored yet.** No level-settings document exists and nothing needs
  another strength. Recorded in `docs/deferred.md`. Trigger: the first level with its own.
  Changing it during play would also have to be replicated.
- **Content** keeps its scales (`gravity_scale` on a profile, body, projectile or emitter):
  a multiple of the world's gravity, never an acceleration. An emitter keeps its scale
  apart from its authored acceleration, and the step and the bounds form the sum that the
  loader forms today, from the same operands, so results are equal bit for bit.
- **Kept that way** by a source test, as `physics_isolation` is: the constant appears in
  one engine header and nowhere else in engine, editor or template code.

## 3. Crossing

`R` is the link's mapping rotation, `F` the traveller's frame.

| | Frame | Look and wish direction |
|---|---|---|
| Carried | `R * F` | unchanged |
| Preserved | unchanged | turned by `R` less the share of its tilt that the opening entered stands upright |

Either the frame takes the turn or the look does. For an upright link and a traveller
under world gravity, Preserved is exactly today's yaw turn.

Preserved, when `R` tilts the traveller. Built first as: the world aim direction is kept. Played,
that was wrong through a wall: someone walking level into a wall came up out of a floor looking at
the ceiling, and backing in looking a little down spun the view half round. The owner chose "looking
level" (2026-12-19). So the opening entered decides. With `n` its front and `t = 1 - (n . up)^2`,
the aim is turned by `R` followed by `t` of the turn that takes its tilt out, any roll of the exit about
its own front first. Through a wall
the pitch is kept and the heading turns alike for every aim; into a floor or a ceiling the aim goes
through `R` whole, as first built; a slope is between. The rule is in `docs/gameplay/relocation.md`,
"Aim". Pitch is clamped within 10 degrees of the pole, and yaw comes from the carried up vector
there. What yaw and pitch do not say is presentation (section 5).

"Upright" becomes a question about the traveller: whether `R` keeps this traveller's up.
Someone walking on a wall may meet an ordinary doorway. `ZoneCrossingRow::Upright` and
`NotUpright` stay for movers that declare they only stand upright: navigating
agents, and today nothing else. An aim is turned in the traveller's frame (`TurnInFrame`), since about world up
an ordinary doorway would turn a wall-walker's wrongly. Built.
The cooked navigation links keep the world-up test.

### 3.1 The capsule

It stands along the frame's up. `LinkTraversal`'s capsule, its room check, the pool's
probe box, and the mover's rotation on creation, relocation and restore all take the
frame. They are world-vertical today. So is the plane below which a contact holds
the character up (`mSupportingVolume`, `physics/CharacterMover.cpp`): Jolt measures it in
the mover's own frame, so without the rotation nobody could stand on a wall.

- **Carried.** Built. The room check uses the new frame. Seen from the traveller, nothing turned.
- **Preserved and tilted.** Relative to the carried pose the capsule turns about its
  centre at commit. The exit's local collision set has the opening cut and the near side
  carried behind it, so legs or a shoulder may stay in the opening. Only a rim closer
  than the capsule's extent, or furniture standing close in front of the entry, forces a
  push: swept, first along the exit normal, then along the traveller's up inside the
  opening (falling into the low half of a floor opening would otherwise put the feet under
  the floor in front of a wall exit). At most one half height. No room there is
  `ExitBlocked`. Built: the ball about the centre is what is swept, since it passed the
  opening whichever way the capsule stands, and the push then gives back what it can
  towards the plane. The push is drawn after the plane, over the rest of the tick; the
  view does not ease over it yet (section 5).

The capsule does not right itself gradually. Jolt has no swept rotation for a character,
a turning capsule wedges in doorways, and replay would need a second frame.

### 3.2 Straddling

One gravity for the whole body, switched at commit. In a carried crossing the entry frame
before and the exit frame after are the same frame seen from either side, so no half of
the body is under another gravity.

### 3.3 Floor openings

- **Reach.** The probe box grows each way by what the mover reads that way (step height
  up, floor snap down) instead of by the sum in all six directions. The reach constant is
  then derived from the largest supported capsule and the speed limit, with a boundary
  test and its triangle cost measured.
- **Support.** The opening holds nothing up; the rim does, until the centre is over the
  opening. While a character overlaps an aperture facing its up, ground snap and stair
  stepping are off, or the far lip or the rim would catch it.
- **The rim band.** A falling centre that passes behind a floor plane outside the fitted
  rectangle leaves the opening before the 30-tick rescue counts down. For an aperture
  facing the traveller's up it is put back at once.
- **Refused mouths.** An end that refuses this traveller for a reason every machine works
  out alike (one way, bound to its zone) keeps its floor closed: the uncut level is
  chosen. A reason only the authority knows (the far zone runs no logic) must not choose
  it, or the client falls in where the authority walks over. The admission is asked
  through a predicate given to the pool, which is in `physics/` and knows no zones.
- **Blocked mouths.** `ExitBlocked` would leave a character waist deep with nothing under
  it. It is put back at the nearest roomy pose on the rim by the rescue search, since a
  character without a jump could not climb 0.9 m.

### 3.4 Speed

- `speed_limit` in the movement profile (its `max_speed` is the speed walking aims for) and
  `max_speed` on `RigidBody`: a limit on total speed, applied
  after composition and through Jolt's own limit. Data, with a default above anything
  current content reaches, stated with the local collision reach it implies.
- `minimum_exit_rise` per link, in metres, for a Preserved exit facing the traveller's up.
  Never on a Carried one. It is a floor, not an addition: a traveller already fast enough
  to rise that far keeps its velocity exactly, so momentum is preserved. A slower one
  leaves at the speed that reaches it under its own gravity scale. A height, since one
  speed lifts a character at `gravity_scale` 2.07 half as far. Default 1 m: half the
  default character's height, so its feet clear the rim, and a margin for what a tick's
  gravity takes. Half height less step height was planned, 0.55 m, but stairs are off at an
  opening in a floor, and 0.55 m never got a walker onto the rim. Without a rise a slow
  walker sinks back in, and a gentle fall between two floors crosses every four ticks for
  ever. At 0 there is no help and the character behaves so. Built.
- `ExitSeparation` lifts an upward crossing by 2 cm. That energy was to be taken back out of
  a faster exit speed, and is not. `MinimumExitRise.AFallBetweenTwoFloorsSettlesAtOneHeight`
  drops a character between two floors from 0.3 to 4 m, with a rise of 0 and the default, and
  holds every one of 400 passes to within a tick's fall of the greater of the two heights.

## 4. Prediction and replication

- `GravityFrame` joins the components a character tick resumes. A substep reads it fresh,
  since a crossing in one substep changes the next.
- `WishDir` becomes frame-relative. In world space a carried crossing that client and
  authority made on different ticks replays a direction pointing into the floor. Frame
  relative, it needs no correction. Content under world gravity is unaffected.
- `RelocationTurns` stores each crossing's rotation and, beside it, what turned the aim. For a
  carried crossing the second is identity. Built.
- A command's aim is framed in the newest serial the authority confirmed, as before, and
  the authority turns it forward to the pawn's serial, at any tilt. Built. An earlier
  revision held that a tilted crossing cannot be undone from yaw and pitch, and sent the
  aim as sampled with a 16-bit tag of the crossings behind it, holding the last aim on a
  mismatch. It can be undone: a world direction is always some yaw and pitch, the
  rotation has an exact inverse, and only the roll is lost, which no command carries. It
  needs the framing not to clamp pitch, so only writing the look does.
  `TurnAim.TurnedBackItIsTheAimItWas` holds it over the whole sphere, and
  `CommandsAcrossARelocation.AnAimFramedAcrossTiltedCrossingsPointsWhereThePlayerMeant`
  over every split of four tilted crossings between the machines and the wire.
- `WishDir` turns by the change in yaw of its own command's aim. Built.
- `ReplicationInterpolation` buffers the frame with the pose and the serial. Applied on
  arrival, a remote body would turn before it is seen to cross.
- The commit of a preserved tilted crossing writes the upright facing in the same tick,
  and the history does not blend that turn into the part of the tick before the plane.

The first half moved the protocol version to 15 and the module ABI to 133; the aim's own rotation
moved them to 16 and 144.

## 5. View righting

Carried: none, built so. The camera hangs from the body, the body from the frame. An orbit camera goes by the frame of the
side its body is drawn on.

Preserved and tilted: built for a first-person camera and an orbit camera on a boom
(`docs/gameplay/camera.md`, "Righting" and "On a boom"). Presentation only, from commit. The drawn view keeps its carried
roll and eye position and eases to the upright pose over an authored time (default 0.3 s;
a live cvar until tuned).

- The eye may still be behind the exit plane. The camera is then drawn from the entry
  side through the existing one-hop continuation (`EndTheEyeIsThrough`). Out of a one-way
  end it is allowed only for a traveller who came out there (`RecentLinkExits`), or a
  camera could peek through a one-way wall. The eye's path is one smooth curve that meets
  the plane inside the opening.
- Shots use `AimOf`, which already has the final direction. After a fall into a floor the crosshair
  is right but for the clamped few degrees. After a walk into a wall the view is a quarter turn off
  the aim at first, so a shot goes where it settles. Accepted. They leave from the settled
  eye, up to 1.4 m from the drawn one until it arrives.
- Look input is not turned by the roll. At 0.3 s this should not be felt; judge it on the
  floor-to-wall map.
- The residual is keyed by relocation serial. A rolled-back crossing drops it; one the
  authority made and the client missed starts it.
- A drawn body gets the same easing (`docs/gameplay/relocation.md`, "Righting a body"). So does one
  another machine moves, from the turn sent with its serial ("Righting a mirrored body" there).
- An orbit camera's boom is righted by the same state, leaned before the boom is continued
  through links and eased in the orbit's own angles, its pitch within the orbit's limits
  (`docs/gameplay/camera.md`, "On a boom").
- Built as: the eye goes in a straight line about the body's centre, not along an arc, so
  that a floor to floor crossing does not swing it half a metre to the side. It passes the
  plane inside the opening for anything that fell in; camera.md gives the bound.

## 6. Everything that assumes world up

| Reader | Change | Stage |
|---|---|---|
| `AimOf`, `AimFacing`, `LookOrientation` users | compose with the frame. Done | 16B |
| Template steering; Loss Function steering | frame-relative wish; facing composes with the frame. Done here; Loss Function's is its own | 16B |
| `MovementAnimFacts` (speed, forward, right, vertical) | measure in the frame. Done | 16B |
| `ContactLineSystem` hand offsets and fallback normal | frame's up. Done | 16B |
| `MovementVerbs` | reads the frame, not last tick's output. Done. `HeldMotionStep` keeps the up of this tick's locomotion, which is the frame's unless the mode declares its own, so live and replayed ticks agree | 16B |
| The repeated fallbacks to world up | gone: the frame's up is unit by construction. Done | 16B |
| Orbit camera, tank steering | frame's up; pivot and yaw in the frame. Done in 16B: about world up a stick could not push up or down a wall, and no crossing on one could be righted | 16B |
| Projectiles | gravity by frame; launched with the launcher's; changed by carried links. Done | 16C |
| Particles | gravity kept apart from authored acceleration; each state of particles falls by the frame of what gave it off, turned by carried links; `upright` and `flat` quads take that up. Done | 16C |
| Rigid bodies | fall by their root's frame, turned by carried links; buoyancy, link contacts and a vehicle's upright go by it. Done | 16C |
| What an entity carries, drops or spawns | held in its frame, and given it. Done | 16C |
| Seats and whoever rides a vehicle | given the vehicle's gravity while they sit, turned with it by carried links, and let out along their own up; a first-person view leans from it. Done | 16C |
| Loss Function: `VectorAbilities`, `CompassHud`, `Sway`, `AimWriter`, squad spacing | its own change after 16B | 16D |
| Spawn, respawn, placement | a new body takes its spawn point's frame; `PlaceEntity` keeps the entity's. Done | 16B |
| Sensors, sight, hearing, dock crossing, root motion, stride, jump | already follow the transform or the up axis | tests only |
| Audio | no spatial audio exists | |
| Navigation and candidate spatial queries | world-up; deferred. An agent whose up is not the world's is refused by name | 16B records it |

Deferred, recorded in `docs/deferred.md` by the stage that creates it:

- **Navigation on tilted ground.** Detour is Y-up. An agent whose up is not the world's
  is refused a route by name. Trigger: the first agent meant to walk a wall, or to follow
  a player through a carried link. Consumer: Loss Function's hunters.
- **Arbitration between gravity sources.** Trigger: the first volume or platform that
  sets a frame.

## 7. Rigid bodies

Gravity per body (16C) needs no links. Done: `SetBodyGravity(body, scale, up)`
(`docs/physics/rigid-bodies.md`, "A body's own gravity").

- Only for bodies that need it: a sorted list, empty in a game without them.
- Only awake bodies, without resetting the sleep timer; a change wakes the body.
- `RigidBodyBinding` pushes `GravityScale` every tick and would restore world gravity on
  top; both go through one path.
- Jolt's bounce correction does not see the force, so a hit on such a body bounces up to
  `restitution * g * dt` (at most 0.16 m/s) too fast. Recorded as a limit.
- The contact impulse estimate subtracts the body's own gravity.

Bodies through links (16F) is portal Stage 7 with this column added: gravity by centre of
mass.

- Carried: no band. A body's frame goes through with it, so it falls the same way seen from
  either side: one that lies across the plane sleeps there, and one held still at it does not
  cross. One shaken across it by a millimetre crosses as often as through any link.
- Preserved and tilted: no band. It would add energy on every pass between two floors.
  The switch stays at the plane, and the exit speed keeps a body from resting on it.

Removing a local collision set must then wake what rests on
it; today's code says nothing can.

Two findings from physics Stage 1f that 16F must handle:

- Removing a set, each rebuild in `BuildPending` included, leaves the bodies that named it
  meeting no static geometry. Their source is chosen again after `BuildPending` and before
  the step.
- `LocalCollisionTriangles`' two cuts left a 2 cm gap between the near and far floors, and a
  0.4 m box sliding at 3 m/s caught on it and tumbled. Done: the floors now meet at the plane
  (`docs/physics/local-collision.md`, "What a set holds").

A body held through a link is the third step, not the first. Held by the player on the
same side: 16F. Held from the other side: the hold target goes through the mapping each
tick, which needs only 16F and the hold itself. A held body pushing on things on both
sides at once: portal Stages 10 and 11.

## 8. Authoring and inspection

### Kyusu

- `WorldLink` gains `gravity` (`Preserved`, `Carried`) and `minimum_exit_rise`. Additive:
  a saved link without them is Preserved with the default rise. They travel through the cooked endpoint to
  `ResolvedLink`.
- The link sheet labels it "Gravity on arrival: World stays down / Turns with the
  doorway", with a sentence under it for the link as placed. Built; it says "a wall" and
  not which, since a level has no names for its walls.
- Each aperture of the selected link draws where an arrival ends up: a standing figure and
  an arrow along its down. The figure updates while the aperture or the setting changes.
  Built (`docs/zone/links.md`, "Who arrives, and how they stand").
- **Link to Marked Face** takes a face at any angle. On a floor or ceiling the aperture's
  up follows the view, and **Turn 90°** on its sheet changes it. Done
  (`docs/zone/links.md`, "Making a link").
- "Not upright" stops being a warning. Validation warns only where the content cannot
  work: an opening too small for the arriving capsule, or a Preserved exit facing up with
  an exit rise that does not clear the rim (built). It also advises against a Carried link
  both ways with an end in a floor (built).
- `link.place_at` takes both fields.

### Seeing an entity's gravity

- `entity.gravity` prints down, the strength, the cause, the source, the tick and the
  previous up. `entity.gravity.set` turns it, for testing. Built, with `gravity.debug.draw`.
- The debug entity panel shows the same; `gravity.debug.draw` draws each non-world up
  axis.

## 9. Stages

Each is one branch and one pull request, buildable on its own.

| Stage | Delivers | Needs |
|---|---|---|
| 16.0 | One owner for gravity (2.3). No behaviour change: the trace hash and the movement tests stay as they are. Done. | |
| 16A | Floor openings work: reach, support, rim, refused mouths. Speed limits. Floor to ceiling playable. Done. | 16.0 |
| 16B | `GravityFrame` on characters: mover, locomotion, look, aim, facts, prediction, replication, inspection. Proved by an authored value and the console, no link change. | 16A |
| 16C | Projectiles, particles, bodies, what a character holds, throws, drops and spawns, vehicles, seats and the cameras of whoever sits in them. Done. | 16B |
| 16D | Carried links: data, cook, crossing, editor, maps. Done. | 16B |
| 16E | Preserved tilted links. Done ahead of 16B, for characters under world gravity: re-expression, commands, room at the exit, the cook and Kyusu no longer warning. Linking a face at any angle in Kyusu, the minimum exit rise and the righting of an orbit camera are done. Left: the righting of a body others see, and travellers with a frame of their own. | Nothing for the first half; the last of the rest needs 16D |
| 16F | Bodies through links under both behaviours (with portal Stage 7). | 16C, 16E, physics 1f |

16C and 16D can run side by side.

### Tests

- **Replay through a crossing**, in the style of `PawnStateReplayTests`, for both
  behaviours: client early, client late, authority refuses; final pose, frame and facing
  equal; with and without time dilation.
- **Determinism**: the trace hash gains a body under its own gravity, and a character
  crossing both kinds. Serial and worker runs agree.
- Frame: closed loops of doorways return to the same bytes; half turns; yaw kept by the
  tilt snap.
- Floor mouth: feet first in; standing and walking on the rim; small mouth; refused,
  blocked and late zones; at the speed limit.
- Remote body sampled at every render time around a crossing: never turned early.
- Aim direction before and after a preserved crossing, over the whole sphere.
- Editor: undo for both fields, linking faces at any angle, the preview's computed down,
  an old file loading unchanged.

### Test maps

In `templates/fps`, cooked by a fixture, each with a headless walk through it (floor to wall is
`momentum`, built): wall to wall; doorway to wall at 90 degrees, carried; floor to floor; floor to wall, preserved,
both ways; floor to ceiling.

### Cost

A character gains 16 bytes (about 48 was planned, with the cause beside the frame) and a world-gravity character one comparison. Bodies
under world gravity gain nothing. Measured: the idle-link instruction count, the
character bench, and local collision build time after the reach changes.

## 10. Review record

Two rounds with Gemini against the code. Taken from it: the reach failure, the fourth
gravity copy, `SyncToPhysics` undoing a custom gravity, frame-relative `WishDir`, snapping
tilt and not yaw, interpolating the frame, splitting the character and body work, the tag
on unconfirmed serials, the second push direction, the authority-only refusal, and the
energy a band would add between two preserved floors.

Not taken: that a preserved crossing fires shots up to 100 degrees off the crosshair (a
world direction always has a yaw and pitch; only roll is lost; the rule of section 3 has since
accepted it, for 0.3 s, through a wall), and that coming up out of
a floor always lifts the player 0.88 m (the opening is cut, so the legs stay in it unless
something stands close to the entry). Gemini withdrew the first and narrowed the second.

## 11. Stop and ask when

1. A carried crossing shows any pose, velocity or view step in the traveller's frame.
2. Replay needs a second frame or an archetype change.
3. The reach needed for the speed limit makes a local collision build exceed 2 ms on the
   test maps.
4. Per-body gravity changes the committed trace hash for bodies that do not use it.
