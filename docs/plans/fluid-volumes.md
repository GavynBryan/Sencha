# Fluid Volumes

Status: execution plan, revision 1 (2026-12-19), read at `5ad91f97f`. Approved by the
owner on 2026-12-19. Nothing is built. Each stage lands as its own branch and pull
request.

This plan gives Sencha water a character can wade and swim in, that floats and sinks
rigid bodies, that changes the picture when the camera is under it, and that has a
surface worth looking at. Loss Function will have water levels, some of them in
multiplayer.

It was planned by Claude and Gemini Neon, who each read the engine independently and
then reconciled the two proposals.

Seven stages:

0. Refactors that the rest stands on. No behaviour change.
1. Fluid volumes: the component, the query, Kyusu authoring, the cooked surface face.
2. Characters: immersion, wading, and a predicted swim mode.
3. Rigid bodies: buoyancy and drag.
4. Under the surface: sampled depth, the underwater effect, the camera rules.
5. The surface shader, with depth fade.
6. Refraction.

Order of work: 0, 1, 2, 3, 4, 5, 6. Stage 3 must wait for the joints branch
(`docs/plans/physics-overhaul.md`, Stage 6) to merge, because both change
`PhysicsStepSystem`. Stages 4 to 6 depend only on Stage 1 and may move ahead of 2 and
3 if the joints branch is late.

Words used here: a **stage** is one of the seven above. A **fluid volume** is a box of
water, oil or anything else a body can be in. Its **surface** is the top face of that
box. A character's **immersion** is the fraction of its capsule below the surface, from
0 to 1. The **band** is the thin slice around the surface that a camera's eye may not
rest in. **Replay** is a client re-running its own unanswered ticks after the authority
corrects it (`movement/CharacterTickStep.h`).

## 1. Decisions already made

| Decision | Reason |
|---|---|
| Engine identifiers say "fluid", not "water". | `CLAUDE.md`: name mechanisms, never intents. The mechanism is a volume with a surface, a density and a drag. Water is one material and one set of numbers. |
| A fluid volume is a component on a box brush volume, not a brush type. | "Make Trigger Volume" is already three components on a brush (`ElementVerbs.cpp`, `brush.trigger`). A fluid volume is the same composition with one component swapped. |
| The cook draws the volume's top face as the surface. | One brush then sets both where the water is and where it is seen, so the two cannot drift apart. |
| Wading is tuning. Swimming is a locomotion mode. | Decision D16 of `movement-architecture.md`: a mode is earned when the controllable degrees of freedom change. Swimming steers in three dimensions, changes what jump means, and must not snap to the ground. Forcing those into Free would be three special cases in the one kernel every character runs. |
| Swimming is predicted on the owning client, like walking. | Owner, 2026-12-19: this is a multiplayer engine. Today replay steps only the Free mode, and a pawn in any other mode is snapped to the authority's state on every snapshot. |
| Replay steps any registered mode through the mode registry. This amends D17 of `movement-architecture.md`. | D17 said modes need no step function in the registry, because each mode's scheduled system was enough. That left replay with a hard-coded check for Free. Vehicle seats (physics overhaul, Stage 7c) need the same fix. One registered function per mode is not a strategy hierarchy: Free and Swim stay plain functions. |
| First-person swimming follows the look direction. Jump rises. | Owner, 2026-12-19. Look pitch is already in the network command record, so the wire format does not change. |
| Buoyancy is a field on every `RigidBody`, not an opt-in component. | Owner, 2026-12-19. Opt-in would mean tagging every prop that might ever reach water, and a missed one would fall through a pool as through air. |
| The field is `buoyancy`, a ratio, not a density. | `RigidBody` already has `mass`. A `density` beside it reads as though it sets the mass, and it does not. Deriving density from mass over volume fails for the default: a body with no authored mass takes the backend's default density, which is water's, so every default prop would hover. |
| Buoyancy uses Jolt's own `Body::ApplyBuoyancyImpulse` behind the facade. | It computes the submerged volume and the centre of buoyancy for every shape we have and for the hulls Stage 5 of the physics plan adds, so a tilted box rights itself with no authored float points. |
| The camera's eye is above or below the surface, never across it. | Owner, 2026-12-19. Clipping the underwater effect at the waterline costs almost nothing on the GPU (section 3), but a person floating at a surface does not perceive a split view, and the split needs a meniscus line, two fog states in one frame and a flat surface to hold up. |
| The band rule is an engine helper. What a camera does with it is template and game code. | `docs/gameplay/camera.md`: camera policy is game code. The helper is pure arithmetic. |
| Refraction is required. | Owner, 2026-12-19. It is its own stage because it needs a copy of the drawn scene that the renderer does not take today, and it is the part whose cost on the Intel iGPU is least certain. |
| The surface is flat. Motion comes from normal maps. | A flat surface matches the single plane buoyancy and immersion use, and the material vertex stage is the engine's and fixed (`docs/renderer/material-shaders.md`). |

## 2. What exists today

**Movement.** `Immersion` (`movement/components/CharacterFacts.h`) is a fact with a
volume and a fraction. Movement profiles condition layers on it
(`immersion_at_least`, `MovementProfileData.cpp`), the tuning system reads it, the
debug panel shows it, and the data editor previews it. Nothing writes it.

**Replay.** `CharacterTickModeSupported` (`CharacterTickStep.cpp`) is true only for
the Free mode. `StepOnce` reads `ResolvedMovementTuning` off the entity and never
resolves it again, so every replayed tick uses the tuning of the tick replay started
from, whatever the character has entered or left since. The mode arbiter
(`LocomotionModeTransitionSystem`) is a scheduled system that replay never runs, so a
character cannot change mode during a replay either.

**Free locomotion.** `StepFreeLocomotion` projects the wish direction onto the ground
plane. `StepJump` refuses unless the support is `Stable`. `gravity_scale` has a
minimum of zero. `CharacterMoverPool` turns ground snap and stair stepping off only over
a floor opening; nothing in the movement pipeline can ask for it
(`docs/gameplay/movement.md`, the open items at the end).

**Volumes.** `BrushVolume` marks a brush that encloses air: it never cooks, collides
or lights. `VolumeSensor` makes the cook fit an exact box to it and emit a
`Collider` with `IsTrigger` (`VolumeSensorCook.cpp`). Anything but a box is refused.
`BuildPassthroughScene` (`DocumentCookInput.cpp`) writes that collider with no
profile, so a sensor is always on the World channel.

**Sensors.** `SensorOverlapSystem` tests every moving body and every character against
the sensor volumes once a step and publishes sorted pairs in the World's
`SensorOverlaps` (`docs/physics/sensor-overlaps.md`). It runs no queries when a level
has no sensors.

**Physics.** `PhysicsWorld` has impulses but no buoyancy. `PhysicsStepSystem::Physics`
is one function: propagate transforms, set gravity, sync bodies in, step, sync bodies
out. Nothing can run between the sync and the step. `PhysicsQueries` has
`OverlapShape` and no point overlap. Collision channels 5 to 7 are reserved for the
engine (`docs/physics/collision-channels.md`).

**Rendering.** Post effects are a registered shader, a domain and an order, held per
view as a contribution; a contribution at weight 0 costs nothing
(`docs/renderer/post-effects.md`). Material shaders are a registered fragment shader
that blended, double-sided materials may name (`docs/renderer/material-shaders.md`).
Neither can read scene depth: `depthIndex` in `post_effect.glsli` is never published,
and `docs/deferred.md` ("Scene depth in post effects", "Soft particles") says what is
missing. Nothing copies the scene colour. Opaque and blended surfaces draw in one
`MainColor` scope. Linked views run no post effects.

## 3. The waterline: what clipping would cost

Asked by the owner, so recorded with the answer.

| Approach | Extra passes | Extra GPU time on a straddling frame | Other cost |
|---|---|---|---|
| Draw the scene twice, clipped at the plane | one full `MainColor` | 2 to 6 ms, estimated | Breaks the single forward pass |
| Draw a waterline mask | one small scope | 0.15 to 0.3 ms, estimated | A new pass and a mask draw |
| Test the plane per pixel in the underwater effect | none | about 0.05 ms, estimated | The effect needs the camera basis and the surface plane; only 32 bytes of its push block are free |
| Keep the eye out of the band | none | none | One small helper |

The estimates are Gemini Neon's and were not measured. The per-pixel test is cheap, so
cost did not decide this. What did: the split view is not what floating at a surface
feels like; the near plane cuts the surface mesh and needs a meniscus line to hide the
cut; fog would be on in one half of the frame and off in the other; and the line is
only straight while the surface is flat.

A game that wants the split later can register its own effect. Nothing here prevents it.

## 4. Rules for whoever implements a stage

These restate repository rules where this work is most likely to break them.

- **Search before writing a helper.** Grep `engine/` and `editor/` by verb first. The
  maths here (plane distance, point in box, clamp with hysteresis) mostly exists.
- **One mechanism per job.** One function answers "what fluid is here"
  (`QueryFluidAt`). Characters, the camera and tests all call it. Rigid bodies read
  the sensor pairs that already exist, and section 8 says why that is not a second
  mechanism.
- **Legible to a junior reading blind.** Short functions, names that say what a thing
  holds, a comment where a number or an order is not obvious. `check_complexity.py`
  and the function catalogue are the floor, not the target.
- **Determinism.** Whatever feeds the physics step or a character tick is ordered by
  entity or body id, never by an unordered container. No platform maths function on a
  value that feeds either (`physics-overhaul.md`, Stage 1a).
- **Firewall.** Jolt stays inside `engine/src/physics/`. ctest `physics_isolation`.
- **Layering.** `camera/` may not include `movement/`, `controller/` or `input/`
  (`check_engine_layering.sh`). The band helper takes numbers, not components.
- **Existing content behaves the same** unless a stage lists the change.
- **Never write "phase"** for anything but the engine's `FramePhase`.
- **Module ABI.** A stage that changes a public header takes main's
  `SENCHA_GAME_ABI_VERSION` plus one, checked again right before merging. Loss
  Function's `required_abi` follows.
- **Build with `SENCHA_WARNINGS_AS_ERRORS=ON`**, as CI does.

## 5. Stage 0: refactors

No fluid code. Each item is a seam the later stages use instead of a special case.
They may land as one pull request or several.

**0a. One function resolves a character's tuning.** Extract the per-entity body of
`MovementTuningResolutionSystem` into a function that takes the World and an entity
and writes `ResolvedMovementTuning`. The system calls it. `MovementStatePanel.cpp`,
which builds the same context by hand, calls it. `StepOnce` calls it at the head of
every step, so a replayed tick resolves from the facts it has now. Remove
`ResolvedMovementTuning` from the "read rather than advanced" half of
`CharacterTickResumedComponents`' comment, since it is now advanced.

Behaviour change: a replay that crosses a change of support or tags now uses the right
tuning for each tick. That is a fix; add a regression test that fails without it.

**0b. A mode registers its step.** Add an optional step function to
`LocomotionModeEntry`, with the same inputs `StepFreeLocomotion` takes and the same
`LocomotionOutput` back. Free registers `StepFreeLocomotion`. `StepOnce` looks the
character's mode up and calls its step. `CharacterTickModeSupported` becomes "this
mode has a step". A mode without one behaves as today: unsupported, snapped.

The mode's scheduled system and its registered step must be the same kernel. Free
already works that way (`FreeLocomotionSystem` calls `StepFreeLocomotion`); the rule is
written into `LocomotionMode.h` so the next mode follows it.

Amend D17 in `movement-architecture.md` to say so. This plan's pull request adds the
pointer; 0b rewrites the paragraph.

**0c. A motion request says whether to snap.** Add `AllowGroundSnap` and
`AllowStairStep` to `MotionRequest`, default true, composed from the mode's
`LocomotionOutput`, and have `CharacterMoverPool` pass them to the mover, which already
supports both. The pool's own rule for a floor opening still applies: a move snaps when
the request allows it and no opening is met. This closes the open item in `movement.md`.

**0d. A slot between the sync and the step.** Split `PhysicsStepSystem::Physics` into
its two halves around `Simulation.Step`, and give the schedule a place between them
for systems that apply forces to bodies that exist this tick, at this tick's poses.
Agree the shape with whoever holds the joints branch before writing it: carrying
(`BodyCarry`) and vehicles want the same slot. If joints has already made one, use it
and delete this item.

**0e. A volume sensor keeps its profile.** `BuildPassthroughScene` merges into an
authored `Collider` instead of appending a bare one, so a sensor may name a collision
profile. Existing trigger volumes author none and cook as before.

**0f. A point overlap.** `PhysicsQueries::OverlapPoint`, over Jolt's `CollidePoint`,
with the same filter and the same ordering by entity id that `OverlapShape` has. It
avoids building a throwaway shape per call (`docs/deferred.md` already records that
cost for `OverlapShape`).

Checks: the existing movement, replay and physics tests pass unchanged; the new
replay-tuning regression; `physics_isolation`, `engine_layering_directions`, the
complexity ratchet. Benchmarks: section 12, "Stage 0".

## 6. Stage 1: fluid volumes

**The channel.** Take bit 5 as `Fluid`. An engine profile, Fluid Volume, is on Fluid
and meets Prop and Character. It does not meet Shot or Sight, so bullets and
perception pass through water unless a query asks for Fluid. A query filter
`kFluidQuery` is on and meets Fluid alone.

**The component.** `FluidVolume` (`engine/include/physics/components/FluidVolume.h`),
authored, saved with its scene:

| Field | Meaning |
|---|---|
| `density_scale` | Multiplies every body's `buoyancy` in this volume. 1 is water. |
| `linear_drag`, `angular_drag` | How fast the fluid slows a body's motion and spin. |
| `flow` | Metres per second the fluid carries what is in it. Zero for still water. |
| `fog_color`, `fog_density`, `ripple` | The underwater look (Stage 4). |
| `draws_surface` | Whether the cook draws the top face (below). On by default. |

The surface plane is not a field. It is the top face of the entity's box collider,
found from the collider and the entity's transform by one function,
`FluidSurfaceOf`. The cook refuses a fluid volume whose top face is not level with the
world's up, by name, as it refuses a non-box sensor.

**The query.** `QueryFluidAt(world, point)` answers which fluid volume holds a point,
its surface plane, and how far under the surface the point is. It uses `OverlapPoint`
with `kFluidQuery`. Where volumes overlap, as two boxes making an L-shaped pool do, the
one with the higher surface wins, and entity id breaks a tie. `ImmersionOf(world,
capsule)` is the same query for a character: the fraction of the capsule's height
below the surface.

A fluid volume does not continue through a world link. `MovementRelocation.cpp`
already forgets `Immersion` on a relocation, and the next tick asks again.

**Kyusu.** A verb "Make Fluid Volume" beside "Make Trigger Volume", adding `volume`,
`volume_sensor` and `fluid_volume`. A `ComponentEditorVisual` tint, so
`VolumeRenderer` draws it with no new editor render code. The inspector comes from the
component's annotations.

**The cook.** For a fluid volume that draws its surface, the top face goes into the
cell's render stream with the material painted on that face, with cleanup `None`, and
with no lightmap chart: a lightmapped receiver skips baked lights, and water wants
their highlights. The sides and bottom are not drawn. The cook warns when the face has
no material, or one that casts shadows. Kyusu previews the face in its viewports.
Bump the cook step version this changes.

Left for later: registering fluid volumes as navigation areas
(`DocumentNavigationCook.cpp` passes no area volumes today). It waits for an agent that
must avoid or prefer water.

Checks, all headless: the query on one box, a rotated box (refused by the cook, and by
`FluidSurfaceOf` at run time with a log line), two abutting boxes, a point on the
surface; a zone attaching and detaching; the cook's profile, single emitted face, and
refusals.

## 7. Stage 2: characters

**Who writes `Immersion`.** One function, `SampleImmersion`, calls `ImmersionOf` and
writes the component. It is called from two places: a system after
`CharacterControllerSystem` in the physics step, for every character that carries
`Immersion`; and replay, once after a correction has put the character at the
authority's position and then after every replayed move. `Immersion` is not replicated:
it follows from where the character is and from volumes both machines loaded, and an
entity id would not mean the same volume on both. It stays opt-in: a prefab that never
meets water does not carry it and pays nothing.

Two tags are projected from it for content, beside `movement.grounded`:
`movement.in_fluid` and `movement.submerged` (the eye point is under). Breath, damage
and ability gating are a game's data on those tags. The engine has no breath timer.

**Wading** needs no code: profile layers conditioned on `immersion_at_least` slow the
character and shorten its stride.

**The swim mode.** `movement.mode.swim`, registered by the engine with a step
(Stage 0b) and no session: everything it needs is in `KinematicState`, `Immersion` and
the tuning. One pure function, `SwimModeFor`, takes the current mode, the immersion, the
support and the two thresholds and answers the mode to be in: Swim past the enter
threshold, Free under a lower exit threshold or on stable ground in shallow fluid, and
otherwise no change. The thresholds are tuning, in a `swim` block of the movement
profile.

**Crossing the surface during a replay.** The live tick asks `SwimModeFor` in a system
that files an ordinary mode request, so arbitration with other modes is unchanged.
Replay has no arbiter, so `StepScaledCharacterTick` asks the same function at the head of
each replayed tick and writes `CharacterMovement.Mode`, before tuning is resolved. That
is safe because neither Free nor Swim has a session to add or remove. From any other
mode, replay changes nothing, as today. A dilated live character also runs through
`StepScaledCharacterTick` and has already been arbitrated; asking again must give the
same answer, and a test holds that.

Tuning layers for water condition on `immersion_at_least`, the support and the mode,
which replay has for each tick. Gameplay tags are not re-projected during a replay, so a
layer conditioned on `movement.submerged` would lag there; `movement.md` says so.

`StepSwimLocomotion` is a kernel like `StepFreeLocomotion`:

- The wish direction keeps its vertical part. Acceleration, top speed and drag come
  from the resolved tuning, as in Free, through the same `movement::` helpers.
- Held jump adds upward wish. There is no jump impulse under water.
- Buoyancy is a spring toward a float depth: the further below it, the stronger the
  rise. That is what settles a character with its head out, which a constant gravity
  scale cannot.
- At the surface, held jump with a ledge in front leaves the water at the profile's
  exit speed, so a character can climb out of a pool.
- The fluid's `flow` is added as a carry, the way a platform's surface velocity is.
- `AllowGroundSnap` and `AllowStairStep` are false (Stage 0c).

**Templates.** The first-person steering systems (`fps`, `arena`) pass a wish
direction along the look direction, pitch included, while the pawn is in the swim
mode. The platformer's camera-relative steering does the same with its orbit. Each
template's `player_movement.sdata` gains wading layers and a `swim` block.

**Loss Function.** The same change to its steering, layers in its movement profile,
and a decision in data on which Vector abilities work while submerged.

Checks, headless: wading speeds; entering and leaving the mode with hysteresis, with no
flicker for a character bobbing at the threshold; settling at the float depth from
above and below; diving along a pitched look; climbing out at a ledge; flow carry;
serial and parallel equivalence. Prediction: `PredictionConvergence` cases that replay
across the surface, wholly inside the swim mode, and through a correction that moves
the pawn from one side of the surface to the other.

## 8. Stage 3: rigid bodies

**The field.** `RigidBody` gains `buoyancy`: 1 hangs where it is, more floats, less
sinks. The default is below 1, so a prop nobody thought about settles on the bottom and
crates and barrels are authored to float. The default is one named constant beside
`kDefaultBodyFriction`; the first playtest sets its value.

**The facade.** `PhysicsWorld::ApplyBuoyancy(body, surface, buoyancy, drag, flow, dt)`
over `Body::ApplyBuoyancyImpulse`. The types are backend-free. It does nothing to a
static or kinematic body, as the impulse functions do. It takes gravity from what the
physics world was told, times the body's gravity scale, so there is one gravity.

**The system.** `FluidBuoyancySystem` runs in the Stage 0d slot. It walks the pairs in
`SensorOverlaps` whose sensor carries `FluidVolume`, in the order they are published,
which is sorted by entity id. For each awake dynamic body it calls `ApplyBuoyancy`
with the volume's surface, `density_scale` times the body's `buoyancy`, and the
volume's drag and flow. A sleeping body is left asleep.

Why pairs and not `QueryFluidAt` per body: the sensor system already tests every
moving body against every sensor each step, and a fluid volume is a sensor. Asking
again per body would run the same overlap twice. The pairs say who is in which volume;
`FluidSurfaceOf` gives the plane; the backend measures the submerged volume. Characters
cannot use the pairs because replay needs an answer in the middle of a tick, and bodies
are never replayed. The cost is that a body's buoyancy starts one tick after it enters.

A rejected sensor sample (`OverflowCount`) keeps the last occupancy, so floating bodies
keep floating through an overflow.

Body replication (physics plan, Stage 4) makes a client's copy kinematic, which
`ApplyBuoyancy` ignores, so this stage adds no networking branch.

Checks, headless: a body that floats, one that hangs, one that sinks; a tilted box
rights itself; flow carries a floating body; a sleeping body under water stays asleep
and a touched one wakes; a kinematic body is unaffected; a body joined to another
(a floating door, once joints are merged) solves in the same step; the trace hash
(`PhysicsWorld.TraceHashIsStable`) extended with a scene of floating bodies, on Linux
and Windows.

## 9. Stage 4: under the surface

**Sampled depth.** Resolve "Scene depth in post effects" in `docs/deferred.md` as it
describes: the presentation's depth gains sampled usage, a depth-only view registered
through the descriptor cache, and a barrier into a read layout around the post chain.
Publish `depthIndex`, and put the two numbers that turn a depth into a distance in the
free 32 bytes of the post push block. Depth is reversed (`docs/renderer/depth.md`):
take the conversion from `clip_depth.glsli`, never write it out.

**The effect.** `sencha.underwater`, a Scene-domain effect, so it works in linear light
and never touches the UI. One pass: fog toward `fog_color` by distance, a tint, and a
slow ripple of the sample position. Its order puts it before bloom, so distant lights
are dimmed before they bloom; that means moving bloom off `INT16_MIN` or ordering
around it, decided when built. The ripple honours `render.reduced_flashing`.

**Who turns it on.** `FluidViewSystem`, in the frame update after the presented frame
is published. For each presented view it calls `QueryFluidAt` at the presented eye,
which is the eye after a world link has carried it, and holds a contribution for that
view's subject at weight 1 with the volume's look, or lets it go. It depends on
`physics/` and `render/post/` and on nothing of movement.

**The band helper.** `KeepEyeOutOfBand` in `engine/include/camera/`: given the eye
height a camera wants, the surface height, the band's half height and which side the
eye was on last frame, it answers the height to use and the side. The eye changes side
only once it wants to be past the far edge of the band, which is the hysteresis that
stops a bobbing swimmer from flickering. The half height is the near plane's half
height plus a margin: about 9 cm at the default near plane of 0.1 m and 70 degrees.
A second small function gives that number from a `CameraComponent`.

**Templates.**

- First person (`fps`, `arena`): the camera system asks `QueryFluidAt` near the eye and
  applies the helper to the eye's height. Camera bob is scaled down near the surface so
  it cannot carry the eye across.
- Orbit (`platformer`): while the subject's eye point is above the surface, the boom's
  end is kept above the band; once the subject is submerged the camera may follow it
  under, through the same helper.
- Fixed (`horror`): nothing. An authored camera is where the level put it.

**Loss Function** copies the first-person rule into its `PawnCameraSystem` and tunes
each volume's look.

Known limit: a room seen through a world link takes the main view's state, because
linked views run no post effects. Levels should not put a link between a dry room and
a flooded one until that changes; `docs/deferred.md` gains an entry with that trigger.

Checks: the helper's hysteresis, headless; `FluidViewSystem` holds nothing when dry and
follows an eye carried through a link; the template camera rules. Then the GPU
measurements in section 12.

## 10. Stage 5: the surface shader

**Depth for blended surfaces.** When a view has queued a blended item whose shader
reads depth, `MainColor` ends after the opaque draws, the depth moves to a read-only
layout, and a second scope loads colour and depth and draws the blended items with
depth test on and depth write off. No depth is copied. A view with no such item keeps
the single scope it has today, so nothing else pays. The view block gains the depth's
index, the target's texel size and the depth-to-distance numbers; it has about 1.5 KB
free (`docs/renderer/constraints.md`).

This is the "forward renderer splitting its opaque and blended halves" that the Soft
particles entry in `docs/deferred.md` waits for. Update that entry.

A linked view's projection has a tilted near plane, so a depth there does not convert
to a distance the same way. The view block carries a flag, and a depth-reading shader
falls back to no fade in such a view.

**The shader.** `sencha.water_surface`, registered by the engine in
`MaterialShaderCatalog` the way the engine registers its post effects:

- two normal maps scrolling at different speeds and directions, from
  `frame.ViewPositionTime.w`;
- fresnel between the fluid's colour and the frame's ambient sky colour;
- highlights from the forward point and spot lights;
- opacity that grows with the depth of water behind the pixel, so a shore fades in
  and a deep pool is dark;
- a foam line where that depth is near zero;
- the underside, by `gl_FrontFacing`, for a camera under the surface.

Its materials are blended, double-sided and cast no shadows. Speeds, colours and
strengths are the material's `shader_params` and texture slots. The engine ships one
default water material so a template has water with no art.

Known limit: particles draw after every blended mesh (`docs/renderer/open-work.md`), so
bubbles under the surface draw over it when seen from above.

Checks: headless extraction tests that the split happens only when a depth-reading
blended item is queued and that the linked-view flag is set; a golden image scene,
`water_surface`, seen from above and from below. Then section 12.

## 11. Stage 6: refraction

What it is: seen through the surface, the pool floor and what lies on it shift and
wobble with the ripples.

**The grab.** When a view has queued a refracting item, the scene colour is copied to
a grab target between the opaque draws and the blended scope that Stage 5 made. The
scene colour gains transfer-source usage. The copy is a blit, at a size set by
`render.fluid.refraction`: `off`, `half` or `full`. The default is `half` and is
confirmed or changed by the measurement in section 12. A view with nothing refracting
takes no grab. Linked views take none, and their water draws as in Stage 5.

**The shader.** `sencha.water_surface` samples the grab at the pixel's own position,
pushed sideways by the surface normal times a strength that shrinks with distance.
Before using the pushed sample it reads the depth there: if what it found is nearer
than the water, it is something in front of the surface, and the shader uses the
unpushed sample instead. Without that check a post standing out of the water smears
into the water beside it. The result is tinted by the depth of water it passed
through, then the fresnel and highlights of Stage 5 go on top. With refraction off the
shader is exactly Stage 5's.

The grab holds the opaque scene only. Blended surfaces behind the water, such as glass
under it, are not refracted.

Checks: headless, that a grab is taken only when a refracting item is queued and never
for a linked view; the golden scene gains a refracted view with a post through the
surface. Then section 12.

## 12. Benchmarks

Measure before and after on the same machine, in the same session. A number without
its "before" is not a result. Commit results under `docs/plans/evidence/fluid-volumes/`
(render) and `docs/physics/benchmarks/` (physics), with the commit they were taken at.

**The baseline** is 144 frames a second at 1080p on the Intel iGPU, which is 6.94 ms a
frame. Before measuring, check the display's real refresh: read the interval from
`raw_dt_ms` and GPU cost from the `Phase_*_gpu_ms` columns of a capture
(`docs/renderer/instrumentation.md`, "Capture"). `total_frame_ms` is CPU work.

**Estimates to beat or explain.** These are estimates, not measurements, and each stage
replaces its row with what it measured.

| Cost | Estimate | Give up and redesign above |
|---|---|---|
| Underwater effect, while submerged | 0.6 to 0.9 ms | 1.0 ms |
| Underwater effect, while dry | 0 | any |
| Surface with depth fade, no refraction | 0.1 to 0.3 ms | 0.5 ms |
| Grab at half size | 0.3 to 0.4 ms | 0.6 ms |
| Grab at full size | 0.5 to 0.7 ms | not the default above 0.6 ms |
| Whole frame, submerged, looking up through a refracting surface, bloom on | under 6.9 ms | 6.9 ms |

**Render, Stages 4 to 6.** Build a bench level, `fluid_bench`, with one large pool, lit
by a few point lights, with props above and below the surface. Run it with
`scripts/bench_render_ab.sh` (scripted camera, fixed frame count, immediate present,
pinned cores), five runs of at least 600 frames, and read the traces with
`bench_trace_stats.py` and `capture_stats.py`. Four camera paths, each its own run:

1. Dry, no water in view. This must match main within noise; it is the proof that
   nothing pays when there is no water.
2. Above the surface, water filling most of the frame. This is the surface's worst
   case, because cost follows the number of water pixels.
3. Under the surface, looking along the pool.
4. Under the surface, looking up through it: effect, surface and grab together.

Run path 2 and path 4 with refraction off, half and full. Report the median and the
99th percentile of GPU time for the scopes involved and for the frame. Then repeat
paths 2 to 4 in a Loss Function water level through a `GameModuleRun` harness, because
the game's own passes share the budget.

Give each new piece its own GPU scope (the underwater pass, the blended scope, the
grab) so a capture can tell them apart.

**Physics, Stage 3.** A bench beside the existing sensor bench
(`scripts/bench_sensors.sh` is the model): one fluid volume and 0, 100 and 600 dynamic
boxes dropped into it, stepped for a fixed number of ticks. Report the step's time, the
buoyancy system's time, and the sensor query counts (`SensorOverlaps::QueryCounts`).
Three cases matter: all bodies awake and floating; all settled and asleep, which must
cost almost nothing; and no fluid volume in the level, which must match main. Run every
bench under a hard timeout.

**Movement, Stages 0 and 2.** Stage 0a adds a tuning resolve to every replayed tick, and
Stage 2 adds a query. Measure a replay of 8 and of 32 ticks for one pawn before and
after each, and the scheduled movement systems over a few hundred characters with
`Immersion` on none of them and on all of them. Characters without the component must
cost what they cost on main.

**Stage 0.** No new numbers are expected. Run the existing sensor and collision-channel
benches before and after the physics step is split, to show the split is free.

**Correctness that benchmarks do not cover.** The swim feel, the float depth, the
default `buoyancy`, the band's size and the look of the water are tuned with the owner
in a playtest room, once all stages are built.

## 13. Left out

- Waves, vertex displacement and anything that makes the surface not flat.
- Planar or screen-space reflections, and environment maps. The renderer has none
  (`docs/renderer/open-work.md`).
- Pools that are not boxes. Abutting boxes cover L shapes and terraces until hulls
  arrive with the physics plan's Stage 5.
- Splitting the view at the waterline (section 3).
- An underwater look for a room seen through a world link.
- Ripples from bodies, splashes, caustics and flowing surfaces. `flow` carries bodies;
  it does not move the picture.
- Underwater sound and splash cues. `sensor.enter` on the volume and `QueryFluidAt` at
  the listener are the hooks, in a later audio ticket.
- Breath, drowning and swimming animation. The tags and `MovementAnimFacts` are the
  hooks.
- Fluid volumes as navigation areas (Stage 1).
- Vehicles in water. `ApplyBuoyancy` takes a physics world, so a driven vehicle's own
  small world (physics plan, Stage 8) can call it when a boat is wanted.

## 14. Risks

- **The joints and vehicles branches** change `PhysicsStepSystem`, `RigidBody` and
  `PhysicsWorld`. Stage 0d and Stage 3 follow whatever they merged.
- **The iGPU budget.** Bloom, the underwater effect, the surface and the grab together
  are the worst frame this engine will have drawn. If path 4 does not fit, refraction
  drops to a smaller grab before anything else is cut.
- **Stage 0b changes how every character is replayed.** It is behaviour-preserving for
  Free by construction, and the prediction tests are the proof. Land it alone.
- **Sensor capacity.** A flooded room full of debris adds a pair per body to a table of
  4,096. The Stage 3 bench reports how close 600 bodies come.
- **A sensor on a new channel.** Stage 1 must confirm that the sensor system still sees
  a volume on Fluid, since its filter was written when every sensor was on World.
