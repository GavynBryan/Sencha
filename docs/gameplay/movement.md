# Character Movement

Status: **current architecture** (2026-08). This documents the movement runtime
as it exists in the tree: `engine/include/movement/`, `engine/src/movement/`,
the character motor in `engine/include/physics/CharacterMover.h`, and the
authored profile format. Tests live in
`test/framework/MovementArchitectureTests.cpp`,
`test/framework/MovementProfileDataTests.cpp`, and
`test/editor/MovementResponseSimTests.cpp`.

Movement is a peer feature directory alongside `gameplay_tags/`, `attributes/`,
`effects/`, `abilities/`, and `camera/` — one system per file, registered
through its own `RegisterMovement*` functions. There is no movement manager and
no movement state machine class.

## The model

The pipeline is built on a strict three-way split, and most extension questions
answer themselves once the split is clear:

- **Physical facts** — what the world did to the character last step.
  `SupportState`, `Immersion`, `KinematicState`. Found by asking physics, read by
  everything. A fact is never a mode: nothing switches to "airborne" because
  support vanished; systems and authored data *condition on the fact directly*.
- **Locomotion decisions** — what the character wants this tick.
  `MovementIntent` (from input or AI), the active locomotion mode, and the
  resolved tuning coefficients. Exactly one mode system writes
  `LocomotionOutput` per character per tick.
- **The motor request** — the single composed `MotionRequest` the character
  motor consumes. Action producers (jump, dash, knockback) contribute through
  override/impulse channels; `MotionCompositionSystem` folds everything into
  one request, and only the motor reads it.

Behavior variation enters through data: tuning is authored in hot-reloadable
`movement.profile` assets, discrete actions are AbilityKit abilities and
effects, and locomotion state is exposed as gameplay tags. New modes enter
through a registry, not through engine edits.

## The fixed tick

All movement systems run in the `FixedLogic` phase; the motor runs in the
`Physics` phase of the same tick. Registration and ordering live in
`engine/src/movement/MovementRegistration.cpp`.

| # | System | Does |
|---|--------|------|
| 0 | `ImmersionSystem` | Before the rest that read it, brings the `Immersion` of each character simulated here that carries one up to date with where its last step left it; see "Swimming". |
| 1 | `SupportTagProjectionSystem`, `ImmersionTagProjectionSystem` | Set the `movement.grounded` tag from last step's `SupportState`, and `movement.in_fluid` and `movement.submerged` from `Immersion`. |
| 2 | `AbilitySystem` (AbilityKit) | Runs abilities: actions that ask the authority for something (fire, cast, interact). Jump is not one of them; see below. |
| 3 | `ModeRequestCollectionSystem`, `SwimModeRequestSystem` | Consumes granted `movement.request.*` tags into the arbitrated transition mailbox; asks there for the swim mode, or for free again, as `Immersion` says. |
| 4 | `LocomotionModeTransitionSystem` | Applies at most one mode transition per entity: exit old session, enter new, set the mode. |
| 4a | `ModeTagProjectionSystem` | Sets the active mode's `movement.mode.*` tag to one stack and every other mode's to none. |
| 5 | `AttributeResolveSystem`, then `MovementTuningResolutionSystem` | Resolves this tick's `ResolvedMovementTuning` from the profile layers against the current facts, mode, and tags. |
| 5a | `CharacterCrouchSystem` | Makes each character that can crouch shorter or taller; see "Crouching". |
| 6 | `LocomotionSystem` | Writes `LocomotionOutput` for each character, by the step its mode registered. |
| 7 | `JumpExecutionSystem` (and any action producer) | Contributes to the override/impulse channels. |
| 8 | `RootMotionSystem` | Asks the World's `RootMotionSource` how each character is carried this tick; force-writes the planar channel and the turn. |
| 9 | `MotionCompositionSystem` | Composes the single `MotionRequest`; clears the channel mailboxes. |
| 10 | `CharacterControllerSystem` → `CharacterMoverPool::Drive` (Physics phase) | Collide-and-slide against the request; writes back `LocalTransform`, achieved `KinematicState`, and the new `SupportState`. |
| 11 | `StrideCycleSystem` (PostFixed phase) | Counts the `StrideCycle` of each character that carries one, from the ground the tick covered. |
| 12 | `FootfallSystem` (PostFixed phase) | Notes the steps, landings and jumps of each character with `Footfalls`; see "Footfalls". |

Facts therefore describe the *previous* step: locomotion at tick N reads the
support and velocity the motor produced at tick N-1. That one-tick latency is
by design and is invisible at fixed rates; do not try to shortcut it by reading
the physics backend mid-tick.

## Components and resources

Components (all POD, `engine/include/movement/MovementComponents.h`):

| Component | Written by | Read by | Notes |
|-----------|-----------|---------|-------|
| `SupportState` | `CharacterMoverPool::Drive` | locomotion, tuning resolution, gameplay | `Stable` / `Steep` / `None`, contact normal, surface entity, what it is made of, its friction, surface velocity, and how fast the character came to it (`ArrivalSpeed`). Support is only what is under the capsule's rounded bottom: a wall beside it or a ceiling above it is `None`. |
| `Immersion` | `SampleImmersion` only | tuning resolution, the swim mode, its two tags | How much of the capsule's height is under the surface of the fluid it is in, and which volume that is. A fact, not a "swimming mode". Opt-in: a character that meets fluid carries one because its content says so (`"Immersion": {}` in a prefab), and no other pays for it. Never replicated: it follows from where the character is and from volumes every machine loaded. |
| `KinematicState` | `CharacterMoverPool::Drive` | locomotion | Full achieved world velocity, vertical channel included. A character that hit a wall does not keep the velocity it asked for. |
| `MovementIntent` | the game's steering system, or AI | locomotion | World-space planar wish direction, magnitude = input strength, the share of it that points up or down (`WishRise`, the look's pitch, which only a mode that climbs and dives reads), plus `Jump` and `Crouch` (held, not edge-triggered). Jump is the one discrete action carried here, because a client must be able to replay it from a tick's input alone; actions that wait on the authority are ability activations. The engine has no producer: turning actions into intent is game code (`templates/*/src/*SteeringSystem.cpp`), ordered by calling `OrderBeforeMovement` in its `Order`. `SteerAlong` (`movement/SteerAlong.h`) is the part they share: a stick pushed along an aim. |
| `CharacterCrouch` | `StepCrouch` only | the motor's capsule, `AimOrigin`, cameras | How tall a character stands and crouches, and how far down it is. Opt-in; see "Crouching". |
| `CharacterMovement` | transition system (Mode), spawn (Profile) | everything | The authored profile handle plus the current `LocomotionModeId`. |
| `ResolvedMovementTuning` | `MovementTuningResolutionSystem` only | locomotion, action producers | This tick's coefficients. Nothing else writes it. |
| `LocomotionOutput` | the active mode's locomotion system | composition | Velocity plus up axis plus gravity scale, a multiple of the world's gravity. Exactly one writer per entity per tick. |
| `MotionAxisOverride` | action producers via `MotionComposition.h` helpers | composition | One-tick mailbox; planar/up channels, first-write-wins, forced variants replace. |
| `MotionImpulse` | `AddMotionImpulse` | composition | One-tick additive velocity (knockback, explosions). |
| `StrideCycle` | `StrideCycleSystem` only | camera bob, rigs, anything keyed to footfalls | How far through its stride a character is (0 to 1, a step with each foot, then wraps), counted by distance over the ground it stands on at the tick's resolved `stride_length`, and the speed across that ground. Opt-in: a character carries one only when its content says so (`"StrideCycle": {}` in a prefab), so a crowd of characters nobody watches from inside pays nothing. A neutral component (`components/StrideCycle.h`) so cameras and animation read it without depending on movement. In the air, or with a stride length of zero (the default), it holds its place and reports no ground speed. Never replicated: each machine counts what it sees, so a client's replay does not count a stride twice. |
| `Footfalls` | authored | `FootfallSystem`, `FootfallCueSystem` | Asks for a character's steps, landings and jumps to be noted, and names the cues they are presented with. Brings a `StrideCycle` and the `FootfallState` the system keeps. |
| `MotionRequest` | `MotionCompositionSystem` only (a dilated character's step writes its last step's) | `CharacterMoverPool`, path followers | The single composed motor request. `PlanarOverridden` records that an action, root motion or held motion replaced locomotion's planar velocity. |
| `ModeTransitionRequest` | `RequestLocomotionMode` | transition system | The arbitrated transition mailbox. |
| mode session components (`ClingSession`, …) | mode registry hooks | that mode's systems | Added on entry, removed on exit; see Modes. |

**One producer per character per tick.** Nothing resets `MovementIntent` between
ticks, so whoever stops producing must leave it at zero. The producer is chosen
by the character's state, not by schedule order: a character tagged
`movement.controlled` is steered by the game's input steering system; otherwise
a navigation agent with a live order is steered by `NavAgentSystem`
(`docs/navigation/runtime.md`, "Agents"), which writes zero once when the order
ends. An NPC prefab copied from a pawn prefab keeps `movement.controlled`, and
its orders then fail as `TakenOverByInput`.

World resources: `LocomotionModeRegistry` (the open mode set), `MovementTags`
(resolved `movement.*` tag ids), `MovementDefs` (the `MoveSpeed` attribute and
`Jump` ability ids), `MovementProfileBindingCache` (bound profiles, created on
demand by the tuning system).

## Modes

A locomotion mode is a **registration, not a type**
(`engine/include/movement/LocomotionMode.h`). Registering mints two gameplay
tags — `movement.mode.<name>` (active) and `movement.request.<name>` — and
optionally binds a session component whose add/remove the registry owns. A game
module adds a mode without touching any engine system. `Free`, `Swim` and `Seated`,
in which something else places the character (`seats.md`), are built in.

```cpp
LocomotionModeRegistry& modes = world.GetResource<LocomotionModeRegistry>();

// Mode with session state:
const LocomotionModeId flight = modes.Register<FlightSession>("movement.mode.flight", &StepFlight);

// Mode that keeps nothing of its own between ticks:
const LocomotionModeId glide = modes.Register("movement.mode.glide", &StepGlide);

// Mode that must capture a surface before entering:
const LocomotionModeId cling = modes.RegisterWithCandidate<ClingSession, ClingCandidate>(
    "movement.mode.cling",
    [](const ClingCandidate& c) { return ClingSession{ c.Surface, c.Normal, c.Anchor }; },
    &StepCling);
```

Mode ids are registration order, stable within a run and meaningless across
runs. **Never serialize a `LocomotionModeId` or a mode's tag ids.** Authored
data references modes by name; the profile binding resolves names at runtime.

### Requesting a transition

Two producer paths feed one mailbox:

- Grant the mode's `movement.request.<name>` tag (typically from an ability's
  effect). `ModeRequestCollectionSystem` consumes the tag and files an
  `Explicit` request.
- Call `RequestLocomotionMode(world, entity, target, class)` directly from a
  system, with any `ModeRequestClass`.

The mailbox holds one pending request; `Automatic` loses to `Explicit` loses to
`Forced`, and equal class is first-write-wins. Use `Automatic` for
detection-driven entries ("wall is available"), `Explicit` for player commands,
`Forced` for scripted or damage-driven overrides.

### Applying a transition

`LocomotionModeTransitionSystem` applies at most one transition per entity per
tick. It collects requests first and applies them after iteration, because
entry/exit hooks add and remove session components — a structural change that
must not happen inside an active query. The sequence for an accepted request:
exit the old mode's session, enter the new one (converting the staged candidate
if the mode has one), set `CharacterMovement::Mode`.

The active tag is a projection of the mode, not a write of the transition.
Each mode's active tag, `movement.grounded`, `movement.in_fluid` and
`movement.submerged` are **projected**
(`GameplayTagRegistry::SetProjected`): its projection is its only writer.
`ModeTagProjectionSystem` sets the active mode's tag to exactly one
contributed stack and every other mode's to none (`SetContribution`); it
reads first and writes only where the tags differ, so a still character's
container is never written. It withdraws the old mode's stack before adding
the new one's, so a full container changes mode in place; a tag a full
container cannot take is refused and counted without a write
(`docs/gameplay/abilitykit.md`, D-A). Setting rather than adding covers every way a mode
is set (a transition, a load, a rollback) and whatever a decode wrote. The
stack is a contribution, so a save leaves it out and a restored character is
tagged again with no transition.

Because the projection is the only writer, nothing else may hold the tag:

- a scene load drops a projected stack and reports it by name;
- Kyusu neither offers nor accepts one;
- an effect granting one, or an ability owning one, is refused at resolve;
- `tags.grant` and `tags.revoke` refuse one.

The authority projects every character. A client projects only what it
predicts: it knows no other character's mode (`CharacterMovement::Mode` is
owner-only), so another peer's character keeps the tags the authority's own
projection sent. `SupportTagProjectionSystem` and `ImmersionTagProjectionSystem`
follow the same rules.

A request tag is not projected: it is a one-tick mailbox content may author,
consumed whole (`Erase`).

`CanEnter` runs **before** the current session is touched, so a candidate-based
mode can validate its staged surface without disturbing the live state. A
rejected or self-targeting request discards the staged candidate rather than
leaking it.

### The candidate pattern

For modes that must find something in the world before entry (a ledge, a wall,
a rail), the shape is:

1. A detection system stages a `Candidate` component (a POD holding the
   captured surface/normal/anchor) and files an `Automatic` request.
2. `CanEnter` is the registry-generated "candidate exists" check.
3. On acceptance the registry converts candidate → session atomically and
   removes the candidate; on rejection it discards the candidate.

`test/framework/MovementArchitectureTests.cpp` (`CandidateBecomesSessionAtomically`,
`MissingCandidateLeavesCurrentModeIntact`) is the executable specification.

### Mode-owned locomotion

A mode registers its step (`LocomotionStepFn`, `movement/LocomotionStep.h`): one
character, one tick, facts and intent and tuning in, `LocomotionOutput` out.
`LocomotionSystem` runs it for every character in the mode, and
`StepScaledCharacterTick` runs the same function for a replayed tick and for a
dilated character, so every mode is predicted by the client that owns the
character and slowed or hastened with it. Its session, if it has one, must be a
component a replay resumes (`CharacterTickResumes`), or a correction loses it.
`StepFreeLocomotion` is the reference: support-relative velocity, friction /
accelerate / drag / gravity through the pure kernels in `MovementStep.h`, all
coefficients from `ResolvedMovementTuning`.

Gravity and the up axis are the character's own (`GravityOf`,
`docs/physics/rigid-bodies.md`, "An entity's own gravity"). No movement system holds
or is handed either: the bulk systems, each step of a dilated character, and a
replayed tick ask what they step, so a tick run again falls as it did
live. A mode's step is handed the answer.

`LocomotionOutput::AllowGroundSnap` is whether the motor may pull the character down
onto ground just below it. A mode that leaves the floor without jumping sets it false.

A step that looks at what is around the character asks `LocomotionStepInput::Movers`, and
one that is carried by something other than the ground multiplies that velocity by
`CarryScale`, which keeps its speed for a character whose own time is slowed.

`LocomotionOutput::UpAxis` is the seam that makes non-walking modes cheap: the
motor treats "planar" as the plane perpendicular to whatever up axis the output
declares, so a climbing mode can set the up axis along the wall normal and
reuse the same motor, step logic, and composition unchanged. The capsule stands
along it too, and the gravity handed to the motor points opposite to up. A mode that leaves
`UpAxis` unset stands the character along its own up, and one of any other length is made
unit (`RunLocomotionStep`). While a mode gives an up of its own, only its moves use it:
crouching, room at a link's exit and being put back by a correction still go by the character's gravity frame.

### Standing along one's own up

A character whose `GravityFrame` turns its up onto a wall falls to that wall and stands,
walks, takes steps, jumps, lands, crouches and stops there as on the floor. All of it
follows from two values the frame gives:

- **Its up.** `LocomotionSystem` and each step of a dilated or replayed character read it
  with `GravityIn` and `GravityOf`. It goes through `LocomotionOutput::UpAxis` and `MotionRequest::UpAxis` to
  the mover, which stands its capsule along it (`CharacterMover::StandAlong`): a turn about the centre
  that moves it nowhere. What acts on a character from outside a step asks `GravityOf`:
  crouching, immersion, a launch's rise, room at a link's exit, and how far a dock holds it off.
- **Its wish.** `MovementIntent::WishDir` is measured in the frame. The callers of a mode's
  step rotate it into world space once (`IntentInWorld`), so a mode is handed the wish as it points
  in the world and forward on a wall is along the wall. Navigation steers in the World and takes each
  wish into the frame where it makes it (`WorldToFrame`), and so does the follower with what a traversal's executor wrote.

Its look follows. `LookOrientation`'s yaw and pitch are measured in the frame, and so is an orbit camera's aim
for the body it follows. Steering turns the wish by the yaw of either, so it needs no conversion; `AimOf` says where a
look points in the World. The same input gives the same run, aim and facing on a wall as on the floor
(`LookInFrameTests`). Animation facts read velocity in the frame, and root motion lies across the character's own
ground.

A character whose up is the World's gets the World's gravity bit for bit, and one whose frame is the identity is the
same bits throughout. A frame turned only about up turns the wish and the look together, as any other does.

In its own axes a run on a wall is the run on the floor to within half a millimetre, or 1.5 mm on
the odd up between the axes, where a landing capsule keeps another share of the backend's
millimetre of collision tolerance (`GravityFrameCharacterTests`). A float position at 8 km
resolves to about half a millimetre, so any walk drifts some centimetres over the run there, on
a wall as on the floor.

#### Which way a body is turned

A body's rotation is its frame followed by a yaw (`StandingRotation`). One system writes it for each kind of body:

| Body | Its rotation is written by |
|---|---|
| carries `AimFacing` | `AimFacingSystem`, every tick, from the look |
| steered by an orbit camera, or by tank controls | that steering, every tick |
| driven by nothing, as an agent or one that only stands | whoever placed it: its spawn, its scene, a link's mapping, a root motion's turn |

The last is not turned every tick by anything, so what changes its frame turns it: `SetGravityAndTurnBody` keeps the way
it faces in its own axes. A scene that authors a frame on such a body authors its rotation to match.

A link that carries gravity turns the frame and the body in one relocation (`docs/zone/links.md`, "Carrying gravity"), within
a step of the tick: the next step already falls the new way.

A new body starts in the frame of the arrival point it is put at, standing along it
(`docs/gameplay/pawn-kit.md`). `PlaceEntity` moves one and leaves its frame as it was.

## Tuning profiles

Character coefficients are authored in `movement.profile` data assets
(`type: "movement.profile"`, version 1 — see
`templates/fps/assets/data/player_movement.sdata` for a live example) and resolved
every tick against the current facts. The asset compiles through
`MovementProfileData.cpp`, binds names → runtime ids through
`BindMovementProfile`, and is cached per handle by
`MovementProfileBindingCache`, which rebinds automatically on asset hot-reload
and on mode-registry growth.

```json
{
  "type": "movement.profile",
  "version": 1,
  "data": {
    "name": "player_movement",
    "layers": [
      { "name": "Base",
        "set": { "max_speed": 4.5, "acceleration": 10, "friction": 6,
                 "stop_speed": 1, "jump_speed": 6.9, "gravity_scale": 2.07 } },
      { "name": "Air control",
        "when": { "support": "none" },
        "set": { "friction": 0 } }
    ],
    "modes": [
      { "mode": "movement.mode.cling",
        "sustain": { "all": ["some.required.tag"] },
        "layers": [ { "set": { "gravity_scale": 0 } } ] }
    ]
  }
}
```

Resolution order (`ResolveMovementTuning`):

1. Start from `ResolvedMovementTuning` defaults, with `MaxSpeed` seeded from
   the character's `MoveSpeed` **attribute** — which is why sprint, slow, and
   haste are effects that modify the attribute, never branches in locomotion.
2. Apply the top-level `layers` in authored order. A layer applies only when
   its whole `when` condition matches: optional `mode` (by name), `support`
   (`any` / `none` / `stable` / `steep`), `immersion_at_least`,
   `surface_friction_at_most` ("Slippery ground"), and a tag query
   (`all` / `any` / `none` against the character's tags).
3. Apply the active mode's `layers` from the matching `modes` entry, if any.

`ResolveCharacterTuning` (`movement/CharacterTuning.h`) does this for one character
from the facts it stands in now. The tuning system asks it for every live character,
and a replayed or dilated step asks it again before it moves, so a tick run after a
correction has the tuning of where the correction put the character. The character's
tags are not projected again inside a replay: a layer that must hold there conditions
on `support`, `mode`, `surface_friction_at_most` or `immersion_at_least` rather than on the tag that mirrors it.

Within a layer each coefficient applies `set`, then `scale`, then `add`.
Authored order is the conflict-resolution rule — later layers win. Neutral
values (`set`/`add` 0, `scale` 1) mean an authored-but-untouched coefficient
never changes movement on its own.

`speed_limit` is the fastest the character goes by any means: walking, falling,
carried by a platform, thrown by an impulse or an override. It is held after
composition (`ComposeMotion`), on the whole velocity, so direction is kept. It is
not `max_speed`, the speed locomotion accelerates towards. A limit below
`kMinimumCharacterSpeedLimit`, 1 m/s, composes to it: a limit of zero would hold the
character in the air, gravity included. The default is
`kDefaultCharacterSpeedLimit`, 50 m/s: a fall of 128 m under one gravity reaches
it, and nothing the templates author comes near. Local collision sets reach far
enough for one 60 Hz tick at that speed, so a fall into an aperture at the limit
still finds the opening (`docs/physics/local-collision.md`, "Limits"); a profile
that raises it makes its character ask those links for more reach, up to
`LocalCollisionSets::MaxAskedReach`, 8 m.

`stride_length` is the one coefficient movement itself does not use: it is the
ground one stride covers, which `StrideCycleSystem` counts footfalls by. Stride
length grows with speed in a real gait, so a profile that walks and runs gives
the slower layer (a crouch, a walk tag) a shorter stride rather than letting the
cadence fall with speed.

### Slippery ground

A character is not pushed by the friction of what it stands on, as a crate is. It reads it, and its profile says what
it means: a layer with `surface_friction_at_most` holds while the ground's friction is that or less, and never in the
air. Scale `friction` down and it slides on; scale `acceleration` down too, or it can still turn and stop at once.

```json
{ "name": "Slippery ground",
  "when": { "surface_friction_at_most": 0.03 },
  "scale": { "friction": 0.06, "acceleration": 0.15 } }
```

The friction is the surface's own (`SupportState::SurfaceFriction`), from its collider or from the triangle underfoot,
and not the combined value a contact of two bodies has. Ground that says nothing has 0.2. It is sent to the player who
owns the character, so ticks replayed after a correction start with the right grip.

### Footfalls

`FootfallSystem` fills the World's `FootfallLog` (`movement/FootfallLog.h`) with each time a foot met or pushed off the ground in the tick:
who, a step, a landing or a jump, how fast, where, and what the ground is made of. A game reads it to decide what a landing means,
such as damage or a noise enemies hear. It is cleared and filled at the end of each tick, so fixed logic, which runs before that, reads the previous tick's.

- A step is the stride passing its start or its half way while on stable ground.
- A landing is coming to stable ground at `least_land_speed` or more, after at least a tenth of a second off it, which a bump
  run over is not. Its speed is `SupportState`'s `ArrivalSpeed`: how fast the character and the ground closed along the
  ground's normal, as the sweep that met the ground was asked to move. A lift falling as fast as the character is met at no
  speed, so it is not landed on. A step on the same tick is not noted.
- A jump is one that took the character's up axis, noted where it last stood, in place of a step or landing on the same tick.
  Whatever steps a character says each tick whether it jumped (`NoteJumped`); one that has not been seen to stand since it
  was made or loaded notes none.

The tenth of a second and both speeds are in the character's own time, so a slowed character lands as hard as it would have and steps as hard, less
often.

The ticks a client replays after a correction do not run the system, so a replay notes nothing twice. A landing the replay
finds first is noted on the next live tick, unless the correction itself already had the character on the ground, which is not
noted. One the replay moves less than a tenth of a second later is not noted again; one
moved further is. `FootfallCueSystem`
(`app/`) presents the log's rows where a window presents
([footsteps-and-impacts.md](../audio/footsteps-and-impacts.md)).

The coefficient list exists in exactly one place: the `MovementTuningFields()`
table in `MovementProfileRuntime.cpp`. Layer application, the authoring schema,
and diagnostics all walk it.

`ResolveMovementTuning(..., collectTrace = true)` returns a per-layer trace
(matched, failure reason, coefficients after) — this is what the Data Editor's
rulebook view renders live, and it is the first tool to reach for when a
character feels wrong.

## Actions and composition

Discrete movement actions do not own the character; they contribute channels
that compose over the active mode's output
(`engine/include/movement/MotionComposition.h`):

- `TrySetPlanarMotionOverride` / `TrySetUpMotionOverride` — first-write-wins
  per channel. An action that arrives second this tick simply loses.
- `ForceSetPlanarMotionOverride` / `ForceSetUpMotionOverride` — deliberately
  replace whatever claimed the channel (reactions, scripted takeovers).
- `AddMotionImpulse` — additive velocity, applied after the channels
  (knockback, explosions).

Channels are support-relative: overrides replace the *controllable* planar/up
velocity, and the supporting surface's velocity is added afterward, so a jump
from a rising platform inherits the platform. The mailboxes are cleared by
`MotionCompositionSystem` after composing; a producer scheduled after
composition is a bug, and its value deliberately survives into the next tick
rather than being silently dropped.

### Launch

`movement.launch {target, direction, speed = 10, rise = 0}` sets a character
moving at `direction × speed` plus `rise` along its up axis, whatever it was
moving at: a jump pad, a bumper. It force-writes both channels for the coming
composition and nothing more, so from the next tick the character carries that
momentum and locomotion slows it as it slows any other. It is neither a burst
(a velocity held for a time, which a lease owns) nor an impulse (added to the
approach velocity, so the outcome depends on how the character arrived): a
launch is the same however the character came in. It is authority-only; a
predicting client is corrected to it (`docs/gameplay/responses.md`).

### Impulse

`movement.impulse {target, direction, speed = 1, rise = 0, along_ground = false}`
adds `direction × speed` plus `rise` along the character's up axis to however it
was moving, once, through `AddMotionImpulse`: a shove, a blast. A walker
shoved sideways keeps walking forward. `speed` is speed along the direction, so
less than zero shoves the opposite way: a gun's kick is the aim direction at a
negative speed. With `along_ground`, a character on ground it can stand on loses
the part of the shove into or off the ground, so a kick on the floor slides it
rather than lifting it. It reads its arguments as a launch does and is
authority-only in the same way. Effect reactions push through
the same function (`docs/gameplay/reactions.md`).

Jump is carried by `MovementIntent.Jump` rather than an ability
(`JumpExecutionSystem.h`): a predicting client replays its own movement from
each tick's state and input, and the ability path spawned timed effect
entities that reconciliation cannot recreate. `StepJump` gates on support and
the jump cooldown, and `JumpExecutionSystem` writes `JumpSpeed` to the up
channel with a `Try` write (a jump loses to an action that already claimed the
channel). The feel is still authored -- the template profile has a "Jump
startup" layer conditioned on the jump request. An AI or a navigation bridge
jumps the same way a player does: by setting the intent.

### Root motion

A `RootMotionSource` (`engine/include/movement/RootMotionSource.h`) is a
World resource that another layer installs; animation installs its clip
sampler. For one character and one tick it answers how that character is
carried: a planar velocity, in world space and relative to the support, and a
turn about the up axis. Movement asks and never knows what answered, and a
World without a source has no root motion.

The answer is a pure function of the tick, in the authority's numbering, so a
replayed tick gets exactly the answer the live tick did. `StepCharacterTick`
asks again rather than remembering, so a replay after a correction is carried
by what the source says now.

`RootMotionSystem` runs after the action producers and before composition. A
sample force-writes the planar channel, because the character goes where it is
carried whatever it was asked to walk, and sets the turn. The up channel stays
the mode's, so gravity and jumping still hold. The motor applies the turn to
the transform alone, since the mover's upright capsule has no heading.

## The character motor

`CharacterMover` (`engine/include/physics/CharacterMover.h`, Jolt
`CharacterVirtual` behind the physics PIMPL firewall) is deliberately dumb: it
collides, slides, applies step and ground-snap policy, and reports what it
achieved. It owns no velocity and integrates no gravity — the movement pipeline
composes those — so the same motor serves any up axis and any mode.
`CharacterMoverPool::Drive` feeds it each character's `MotionRequest` and
writes back position, achieved velocity, and support.

Each character also carries an inner body on the `CharacterBody` layer, the
same capsule, named by its entity. Physics queries strike it (rays, sweeps,
overlaps, sight); it pairs with no layer, so it changes no contact and no
motion. `PhysicsQueryFilter::IncludeCharacters` leaves it out.

A character moves in world space and writes its `LocalTransform` as such, so a
character is a root. One placed under another entity, as a prefab instance's
members are under the instance, is detached when its mover binds, keeping
where it stands (`CharacterMoverPool::Reconcile`).

Config knobs (`CharacterMoverConfig`): capsule radius/height, slope limit,
step height, ground-snap distance, skin width, push mass.

### Steps

A character stopped by something too steep to stand on is lifted by its step height, moved
on, and put down. If what it comes down on is an edge, the motor looks for a floor a little
further ahead (`CharacterMover::StairForwardTest`, 0.15 m), and takes the step only if one is
there. Which way ahead is:

- **Out from the edge it is against,** when the capsule's rounded bottom touches the edge of a
  step, below the centre of its bottom sphere, as the backend counts what enters the ground's
  normal. The ground's normal leans out from that edge, so this finds a tread that the way it
  walks would run past, as beside a wall. An edge that touches the capsule's side higher up
  does not count, as the backend leaves it out of the ground's normal too.
- **The way it walks,** otherwise: a riser higher than the rounded bottom, or nothing.

The backend would use the ground's normal in both cases. With no edge in it, that normal leans only as
the floor does, or by its rounding, and says nothing of where the step is. A floor a millionth of a
radian off level then kept a character at the foot of a 0.34 m riser for good on 14 of 144 tries.

The choice reads the contacts the last tick left, where the backend uses the ground's normal of
this tick, so a character that has only just reached an edge looks the way it walks for that tick.

### Moving ground

A request is in world velocity, and the one made this tick was made from the
ground as the last step found it. If the ground has slowed since, as a lift does
at the top, the request still carries its old rise. A standing character then
falls onto the ground for that tick, as a crate on it does, and stays standing.

Ground that slows harder than things fall (9.8 m/s² by default) throws what is on
it, characters and crates alike, and a platform that stops at once always does.
So a lift has to brake: a joint's motor does (`docs/physics/rigid-bodies.md`,
"Motors"), and a platform moved by script or animation should ease into its stop.

### Crouching

A character with a `CharacterCrouch` (`movement/components/CharacterCrouch.h`)
gets shorter while `MovementIntent::Crouch` is held, from `standing_height` to
`crouched_height` over `seconds`, with its feet where they stand.

- **The capsule is really shorter.** It goes under what it could not stand under,
  shots pass over it, and portals, navigation and zone streaming see its true size.
  `CharacterController::Height` is written from it on the first tick, about the
  middle of the body, so author the same height there as `standing_height`.
- **It stands only where there is room**, testing each step up, so under a low
  ceiling it rises as far as it can and the rest of the way once it is out. In a
  link's opening the room is the one its motor meets there, both sides of the link.
- **In the air its middle stays put instead of its feet**: it draws up both ends,
  and stretches both out again as far as there is room.
- **`AimOrigin` goes down with the top of the body**, `eye_below_top` under it.
  Whatever aims or is held from there follows: shots, and what is carried. A
  `SightSensor` has its own eye and does not. A camera parented to the body asks
  `DrawnEyeOffset` for the height between ticks.
- **Who may crouch is the game's.** Whether a held key counts in the air or on a
  ladder, and how slowly a crouched character walks, belong to the steering system
  that writes the intent.
- **Over a network** the intent is replayed with the rest, so a client's own
  character crouches at once. Others are shown at the height the server sent.
- **Saves** keep how far down it is. One that names an arrival does not.

### Swimming

A character that carries an `Immersion` and whose movement profile has a `swim` block
swims in a `FluidVolume` (`docs/physics/fluid-volumes.md`) deep enough for it. Without the
block it walks on the bottom, with its profile's layers for `immersion_at_least`.

```json
"swim": { "enter_immersion": 0.7, "leave_immersion": 0.55,
          "float_immersion": 0.8, "climb_out_height": 0.3 }
```

- **When.** `SwimModeFor` (`movement/SwimLocomotion.h`) answers the mode to be in. It is
  `movement.mode.swim` from `enter_immersion` down, until the character is shallower than
  `leave_immersion`. It moves a character between the free and swim modes only, and leaves
  any other mode alone.
- **Where.** It goes along its wish with the wish's rise, so it swims where the player
  looks, and a held jump rises whichever way that is. How fast, and how the fluid slows it, are the ordinary
  coefficients, so a profile gives the mode a layer with a `drag` and a `max_speed`.
- **Floating.** Wholly under, a swimmer weighs nothing: it stays at the depth it stops at.
  With any of it out it settles to `float_immersion` of it under, and does not push itself
  any higher than that. A `float_immersion` over one never lets it float, so it sinks. Leave
  the eye well over the surface at rest: the templates' 0.8 of a 1.8 m body has it 16 cm up.
- **Climbing out.** A held jump, with the wish against a ledge no more than
  `climb_out_height` over the surface and room to stand there, throws it up onto the
  ledge. The speed is worked out from the height and the mode's gravity, so leave
  `gravity_scale` out of the mode's layer: floating does not need it.
- **On the bottom** a jump pushes it off as it does anywhere it stands.
- **The flow** of the volume carries it, as moving ground carries a walker, and at the
  same speed whatever rate its own time runs at. A character that wades is not carried.
- **Over a network** it is predicted. `Immersion` is sampled at the head of a step, live,
  replayed and dilated alike, and a replayed step asks `SwimModeFor` itself, so ticks run
  again after a correction swim from where the correction put the character.

`movement.in_fluid` is on a character while any of it is under, and
`movement.submerged` while all of it is. What that does to breath, health or abilities is
a game's content. Neither is projected again inside a replay, so a tuning layer conditions
on `immersion_at_least` or the mode instead.

## Held motion

What an ability holds a character to while it lasts is a slot on the character,
owned by the lease's holder (`movement/components/HeldMotion.h`, every character
carries them): two `MotionBursts` slots, one `TetherSession`, one
`LocomotionModeLease`. The leases `movement.burst`, `movement.tether` and
`movement.mode` (`MovementVerbs.h`) fill a slot on acquire and empty it on
release.

- **Burst:** a velocity, held or for a number of seconds of the character's time.
  The live bursts' velocities are summed and forced into the planar channel (and
  the up channel when one rises), over locomotion, jump and root motion. When it
  ends, the character keeps what it was moving at and slows as locomotion says.
- **Tether:** a rope to an anchor entity (followed while it lives; nothing pulls after,
  and another holder may take the slot) or a point. Longer than its length, it forces a pull toward the
  anchor at its speed, never past taut in one step, so the character arrives at
  the rope's length.
  Given `until`, a point along the rope, it is a reel: the length becomes that
  point's distance from the anchor, and reaching it stops the character dead and
  completes the tether, so letting go there drops the character rather than
  throwing it.
- **Leash:** the same rope held passively, by `HoldLeash` and `ReleaseLeash`
  (`movement/HeldMotionStep.h`): a contact line left stuck keeps its thrower on
  one. A character has two leashes besides its tether. They hold it only while no
  tether is active, the one it has strayed farthest past first. A relocation drops
  a leash whose holder stays behind.
- **Mode:** a locomotion mode requested for the lease's scope; released, the
  character is asked back to free if it is still in the leased mode.

A slot is the hold: what its holder asked for, written only when the holder
takes or lets go, and named by the holder's key and the tick it was taken on
(`HeldMotionHold`). How far a hold has run is its kind's progress:
`MotionBurstProgress` keeps each burst's actor seconds and whether its time is
up, `TetherProgress` whether the active tether's reel has arrived. Stepping
writes progress and never a hold. After the live tick's step,
`LetGoOfFinishedHeldMotion` empties a burst whose time is up, an arrived reel and
a leash whose holder or anchor is gone, so their holders find them let go of.

A timed burst and a tether complete (`VerbDefinition::Completes`): the burst when
its time is up, the tether when it arrives. A tether whose anchor entity has ended
has failed, which is as over as complete, so a phase holding one can
wait on `on: complete` (`docs/gameplay/abilitykit.md`, "Ability definitions"). A
client predicts the three leases for its own pawn when the ability's prediction
level is `simulation`.

`StepHeldMotion` steps each kind in `HeldMotionKinds` (`movement/HeldMotionKinds.h`,
a World resource) for one step of the character's time: burst, then tether, so a
tether's force replaces a burst's. Each kind names the components holding its
holds and its progress, its step, what it lets go of when finished, and how a
replay keeps the client's own progress for a hold the authority does not know. The engine registers its
two with movement; games cannot add kinds yet.
`HeldMotionSystem` calls it for undilated characters after root motion and
before composition; `StepCharacterTick`
calls it inside every step, so a dilated character and replay step held motion
exactly as the live tick does, and the slots and their progress are among the
components replay resumes.

### Held motion on a predicting client

A correction re-runs the ticks the authority has not answered, and an ability
that took or let go of a hold in those ticks does not run again. So
`HeldMotionSystem` records the holds of the character its World predicts before
every tick's step (`HeldMotionHistory`, `movement/HeldMotionHistory.h`), under the
command tick, 64 ticks deep like the command ring. Replay puts back each tick's
holds before stepping it and the live holds after the last, and the authority's
progress comes with the rest of the predicted state. So a burst taken after the
acknowledged tick is not run before it, one let go of is run up to the tick it was
let go of, and a timed burst replayed from the middle ends on the tick the
authority ended it on. The record keeps the client's own progress too: a hold the
authority's progress does not name -- the two machines took it under different
ticks, or the authority never took it -- runs on from how far the client had run
it (`HeldMotionKind::KeepOwnProgress`). `ExpectReplayMatchesLive` (`sencha/testing/ReplayMatchesLive.h`)
checks that a pawn's replayed ticks end byte for byte where its live ones did.

Not yet replayed: a hold only the authority takes, which the client never
recorded, and where a tether's moving anchor was on a replayed tick -- it is read
where it is now (`docs/plans/networking.md`, 7.4).

### Moving ground on a predicting client

A client shows a platform or a crate some ticks behind the host, which moves it. Its own pawn rides what it sees there, so the
host's word on where the pawn is has to be taken with the ground under it. `GroundHistorySystem` keeps, for each of the last 64
command ticks, where every body that is moved for it stood within 3 m of the predicted pawn and which one it stood on
(`GroundHistory`, `prediction/GroundHistory.h`). A correction then:

1. puts the pawn on its ground as the client had that ground on the acknowledged tick, at the same spot and the same speed over
   it as the host has it;
2. moves the ground through the ticks it replays, and back where it is after the last.

A pawn in the air no longer moves with what it left. It keeps the offset it took off with until it lands, or for two seconds.
Nothing is carried over when the pawn or its ground has gone through a link since.

`CharacterMover::FindContacts` has a pawn that was put back stand at once as the host had it standing. Left to its next move, its
ground would have moved on first, and a jump on that tick was lost.

What is left is real: on a lift that speeds up, a jump starts at the speed the client saw, and is put right by a few centimetres.
On ground that turns, so is a jump's landing. A host that had no room for the ground in a snapshot leaves the pawn off by that
many ticks of its way until the next. Stepping off a platform, the pawn is put along with it for the ticks in which the client
still had it aboard. What is further than 3 m from the pawn is replayed where it is now.

## Dilated characters

A character owns a clock (`ActorTime`, derived from `CharacterMovement`); its
scale comes from the leases on it (`docs/core-systems-map.md`, frame contract).
While the scale is not one the clock marks the character `ActorTimeDilated`, and
the bulk systems -- locomotion, jump, root motion and the motor's drive --
leave it to `DilatedCharacterStepSystem`, which steps it whole through
`StepScaledCharacterTick`, the kernel replay runs:

- **Slowed** (scale below one): one complete step of `dt × scale`.
- **Hastened** (above one): `ceil(scale)` complete steps of `dt × scale / n`, so no
  sweep carries it further than an undilated tick would; stair stepping, ground
  snapping and pushes behave as at normal speed, at a cost that grows with `n`
  (bounded by the hard maximum of four).
- **Stopped** (a scale of zero): no step at all. It hangs where it is, in the air too, nothing it stood on carries it,
  and what action producers write for it is dropped. It keeps its velocity and goes on with it when its time runs again.
- **Carried:** the ground's carry is divided by the scale, so a dilated character on
  a moving platform rides it at the platform's speed.
- **Gravity** is the world's, applied in the character's time: a slowed character
  falls slower.
- **Root motion** is sampled once a tick at the simulation's tick length; its
  velocity is per second of the character's time and each substep takes its share
  of the tick's turn (`docs/gameplay/animation.md`, "Playback time").
- **Rigid bodies** run at simulation rate: a dilated character pushes one through
  its sweeps, with the velocity it crosses the simulation at.
- **Replay** computes each replayed tick's scale from the lease history on the pawn,
  so a dilation the client never predicted is applied from the tick it took effect
  and ended on the tick it ended.

What action producers wrote into a dilated character's override and impulse
mailboxes this tick -- a launch, a knockback -- joins its first step, as
composition folds them into a live tick: composition leaves those mailboxes to
the dilated step, which takes and empties them.

## Extension recipes

### Adding a locomotion mode

No engine edits required. In the game module:

1. **Session component** — a trivially-copyable POD holding what the mode must
   remember (surface, normal, phase, timer). Register it before entities exist.
2. **Register the mode** with the `LocomotionModeRegistry` (plain `Register`,
   or `RegisterWithCandidate` when entry depends on a captured surface).
3. **Entry** — a detection system that stages the candidate and files an
   `Automatic` request, an ability whose effect grants
   `movement.request.<name>`, or a direct `RequestLocomotionMode` call.
4. **Step** — a `LocomotionStepFn` passed at registration: one character, one
   tick, no schedule. It reads what is the mode's own (its session) off the entity
   and everything else from its input, because a replayed tick brings its own. It leaves
   `UpAxis` unset unless the mode stands the character some other way than its own up.
5. **Exit** — the mode's own system requests `Free` (`Automatic`) when its
   conditions fail. Sustain tag queries can be authored in the profile today,
   but see the open items below before relying on them.
6. **Tuning** — add a `modes` entry to the profile; per-mode gravity, speeds,
   and caps are data, not constants in the mode system.
7. **Tests** — every movement system exposes a whole-world `Step(World&)`
   overload precisely so mode logic tests need no schedule, no physics, no app.

### Adding a movement action

Prefer the jump shape: ability (gating, cost, cooldown as data) → effect
granting a one-tick request tag → a small execution system consuming the tag
and writing a channel. Use `Try` writes unless the action is designed to
preempt; use impulses for additive shoves. Schedule the producer between the
locomotion systems and `MotionCompositionSystem`.

### Adding a tuning coefficient

Four places, all mechanical:

1. Fields on `ResolvedMovementTuning` (`MovementComponents.h`) and
   `MovementTuningPatch` (`MovementProfileData.h`).
2. A `MovementTuningFields()` entry (`MovementProfileRuntime.cpp`) — this wires
   layer application and diagnostics.
3. The authoring surface in `MovementProfileData.cpp`: a `FloatField` child in
   `TuningPatchSchema` and a line in `ParsePatch`.
4. The consumer that reads the resolved value.

Patch fields are optionals, so existing assets that never author the new key
are unaffected. No version bump for adding an optional coefficient.

### Detection systems and spatial queries

Ledge, wall, and vault detection belong in dedicated systems that read facts
and stage candidates — never inside a locomotion system's inner loop.
`PhysicsQueries` (`engine/include/physics/PhysicsQueries.h`) is the read-only
raycast/sweep/overlap surface; reach it from a game module via
`ctx.Schedule.Get<PhysicsStepSystem>()->GetSimulation()` (the template already
uses `Schedule.Get` for the shape cache). A `PhysicsQueryFilter` names an entity
whose bodies a query passes through, so a trace from inside a caster does not
report the caster. A detection system running in
`FixedLogic` queries last tick's physics state; stage the candidate and let the
next transition tick convert it. Keep detection work proportional to
characters that could actually enter the mode (gate on airborne, on speed, on
an ability tag) rather than sweeping for every character every tick.

### Adding a physical fact

Follow `SupportState`: physics (or a volume system) writes a POD fact
component, tuning layers and mode systems condition on it, and it is projected
onto a gameplay tag only if gameplay queries genuinely need tag-level access
(`SupportTagProjectionSystem` is the pattern). Do not invent a mode to carry a
fact.

## Rules and traps

- One writer per invariant: only the tuning system writes
  `ResolvedMovementTuning`, only the active mode's step writes `LocomotionOutput`,
  only composition writes `MotionRequest`.
- Mode ids and tag ids are registration-order runtime values. Serialize names,
  never ids.
- `SupportState` says nothing about walls. A character hugging one in the air is
  `None`, so it keeps its air control and its air abilities; `Steep` is a slope
  under it that it slides down. A mode that needs a wall has to look for one.
- Session add/remove is structural and happens only inside the transition
  system's apply phase, via the registry hooks. Do not add or remove session
  components from inside a query.
- The override/impulse components are one-tick mailboxes; ordering against
  `MotionCompositionSystem` is part of an action's correctness, not a detail.
- Movement systems early-out when their components or resources are absent, so
  they are safe in editor and test worlds that never registered movement. Keep
  that property when adding systems.
- Profile hot-reload works through the binding cache; there is no manual
  invalidation to call. If tuning seems stale, check the asset actually
  recompiled (`MovementProfileBindingCache::RebuildCount`).

## Open items

- **Sustain queries are authored but not enforced.** The profile schema and
  `MovementModeSustainMatches` (`MovementProfileRuntime.h`) exist with resolver
  tests, but no runtime system evaluates sustain and requests an exit. Until
  that lands, every mode must exit itself in code.
- **`ModeRequestClass::Forced` does not currently bypass `CanEnter`.** The
  comment on `ModeRequestClass` says a forced request bypasses the target's
  entry check; `LocomotionModeTransitionSystem` evaluates `CanEnter`
  unconditionally, and no test pins the bypass. Treat forced as "wins
  arbitration" only until this is reconciled.
- **`PhysicsQueries`' first gameplay consumer is candidate evaluation**
  (`docs/spatial/candidates.md`), which reads it from FixedLogic through the
  filtered `Raycast` overload. A detection system follows the same
  access-and-phase pattern described above.
- **`ClingSession` / `FlightSession` ship as engine components** with no
  registered runtime mode; they anchor the candidate/session mechanism and its
  tests. A real climbing or flight feature may reuse or replace them.
