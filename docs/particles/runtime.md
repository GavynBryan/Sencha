# Particle runtime

The CPU particle runtime: who owns particles, which clock moves them, how they
are stored, what every limit does when it is reached, and what a reload does.
How particles are drawn is in [renderer/particles.md](../renderer/particles.md);
how an effect is authored and started is in
[gameplay/particles.md](../gameplay/particles.md).

Code: `engine/include/particles/`, `engine/src/particles/`.

## Ownership

| Piece | Owns |
|---|---|
| `ParticleEffect` (`particle.effect` data subtype) | one effect's compiled emitters: checked values, baked lifetime tables, render settings |
| `ParticleRuntime` (World resource) | every living particle, every effect instance, the frame's spawn requests, the leases on effects being played |
| `ParticleSystem` (scheduled, `PresentationUpdate`) | the elapsed-time measurement, the `particles.*` live settings, the frame's `ParticleEnvironment`, refusal logging |
| `ParticleEnvironment` (per update, read and never kept) | what the step reads of the world: a `PhysicsQueries` view to collide against, the active links and the local collision sets at their apertures (Through a link), the World's gravity, of which a particle takes the strength and its own way down (Which way they fall), and the wind, and the `ParticleViewer`s (each camera the frame may draw particles for: the presented one first, then the one carried through each aperture the renderer's selection asks a view for, at every depth) |
| `ParticleBounds.h` | what an emitter draws covers (`ParticleDrawnBounds`, shared by extraction, the level of detail and Hoshi's marks; a ribbon's head included) and how far its particles can travel (`ParticleTravelBound`) |
| `ParticleAnchoring` (owned by the system) | keeping anchored instances in step with the World each frame: starting placed emitters, placing, hiding and ending |
| `ParticleOperations` (`vfx.emit`, `vfx.emit_on`, `vfx.attach`) | turning a cosmetic verb or lease into a spawn request or a release; nothing else |
| `ParticleEmitterComponent` (authored) | which effect an entity places, whether it emits, its space and what its particles do when it is destroyed |
| `ParticleExtractor` (render) | the frame's render-form particles; see the rendering doc |

There is one runtime per World that presents. `RegisterParticleSystem` installs
it, and the engine calls that only where a window presents
(`Engine::Run`, beside `InstallAttachments`). A dedicated or headless host
has no runtime, allocates nothing, and `vfx.emit` answers `Unavailable` there.
The runtime is never replicated and never saved.

It is a World resource rather than a member of the system because scheduled
systems are destroyed before the World tears down, and the runtime holds asset
leases that must be released in a defined place:
`RuntimeContent::Disconnect` clears it before the asset stack goes, and a level
change clears it (`LevelChange`), since world-space particles of one level mean
nothing in the next.

Particles hold no entity and no zone. An effect instance holds an emitter frame
(`ParticleEmitterFrame`: origin, rotation and axis in world space, and the gravity frame its particles fall by), its seed,
its scale and colour, its kind and policies, and one `ParticleEmitterState` per emitter. Every step
reads the frame; what differs between kinds is data on the instance (below),
not branches through the step.

## Instance kinds

| Kind | Started by | Follows | Ends |
|---|---|---|---|
| `Transient` | `vfx.emit`; `vfx.emit_on` | nothing: a point and a normal; or, from `vfx.emit_on`, a target as a held one does | when its emission has finished and its last particle expired. One on a target stops following it and spawns nothing more, as `expire` does, when the target is destroyed or cannot be placed |
| `Held` | `vfx.attach`, while the lease lasts | an entity's drawn pose, or a socket of its rig, with an offset | its release policy when the lease is let go, which a dead holder's is; its loss policy when the entity is destroyed, also when the lease is let go because of that |
| `Placed` | `ParticleEmitterComponent` on an entity drawn this frame | that entity's drawn pose | its loss policy when the entity is destroyed or the component removed; retired once hidden and empty |

An anchored instance (one with an entity to follow: held, placed, or a
one-shot from `vfx.emit_on`) is *presented* in a frame when
`ParticleAnchoring` places it: its entity is alive, in a partition of the
frame's `Visible` set, and, for a socket, its rig still has the socket. An
anchor's `WithoutSocket` names where on the entity, from its origin, to play
while its rig lacks the socket, as a body with no view model does; without
one it is hidden then. A placed
instance is presented only through the placement sweep, which runs a cached
`Query<Read<ParticleEmitterComponent>>` over the `Visible` partitions. Whether
an instance was placed is one serial on the instance (`PlacedIn`) compared with
the runtime's frame serial, so nothing has to be cleared each frame and an
instance never placed reads as hidden. A hidden instance spawns nothing and its
emitters' clocks hold still; its world-space particles keep moving, ageing and
drawing; its local-space particles keep simulating and are not drawn.

Its frame comes from `PresentationSampleOf` (or `PresentedSocketPose` for a
socket) at the frame's presentation alpha, so it is the pose the meshes are
drawn at, and the sample's serial says whether that pose jumped (Jumps, below). The pose's position and rotation are used and its scale is not: a
socket offset scales with the body, but local-space particles do not grow or
shrink with the emitter. An instance is never placed from a dead entity, whose
pose would read as the origin.

Nothing about a zone is kept per zone: no ZoneResidency handler and no table
keyed by `StoragePartitionId`, whose slots are reused. Zone participation
reaches particles only as membership of the frame's `Visible` set, and an
instance is found by its entity's generational id, which survives
`MoveEntityToZone`, `MoveEntityToPersistent` and the partition followers. A
dormant or lingering zone fires no event; the sweep simply stops seeing its
entities. This is the frame-set pattern `AudioSystem` uses, keyed by entity
rather than by partition.

### The policy table

| Event | Transient | Held, world space | Held, local space | Placed, world space | Placed, local space |
|---|---|---|---|---|---|
| (a) the source zone leaves `Visible` (dormant or lingering) | unaffected | emission holds; particles live on, drawn | emission holds; particles hidden | emission stops; particles live on, drawn; the instance retires when empty | emission stops; particles hidden; retires when empty |
| (b) the zone returns | unaffected | resumes where its clocks stopped; no trail across the gap | resumes; particles drawn again | a fresh instance starts at time zero (no prewarm) | same |
| (c) the zone detaches or unloads | unaffected | the target dies: (d) | the target dies: (d) | the entity dies: (d) | lost while hidden: destroyed at once |
| (d) the entity is destroyed | — | `on_target_lost` | `on_target_lost`, or destroyed if hidden | `when_destroyed` | `when_destroyed`, or destroyed if hidden |
| (e) the entity moves zone or to the persistent partition | — | follows it; hidden while the new partition is not drawn | same | the same instance continues | same |
| (f) a level change | ends | ends | ends | ends; the new level's emitters start fresh | same |

Every row also holds: world-space particles already spawned keep no tie to the
entity or its zone, so a trail survives the emitter crossing a boundary,
changing partition and dying, and outlives a source zone that unloads. A held
instance whose holder dies ends as one let go does (`on_release`): the
dispatcher lets go of a dead holder's leases as the next fixed tick starts. A placed emitter's `active` flag suspends and resumes the same
instance, and an inactive emitter that never played holds no instance. Editing
which effect a placed emitter plays, or its space, starts it again. A finished
placed one-shot keeps its instance while its entity is drawn, so it plays once
each time its zone becomes visible rather than every frame.

The end policies (`ParticleEndPolicy`):

| Policy | Effect |
|---|---|
| `expire` (default) | spawns nothing more; the particles already spawned live out their lifetimes, then the instance goes |
| `destroy` | every particle goes at once |
| `continue` | the instance stays where it was last drawn, as a transient: finite emitters finish their emission there, endless ones stop |

A local-space instance whose anchor is lost while hidden is destroyed whatever
its policy: its particles were hidden with the anchor and are not shown again
where it was.

A projectile is a placed case. Its prefab places the emitter; the projectile
system's one fact for "drawn now", `ProjectileSystem::Show`, writes the mesh
`Visible` flags of the prefab group and, the same way, every
`ParticleEmitterComponent::Active` in it. So a mirrored projectile's trail
starts at its presented launch and stops at its presented end, on the
authority and on clients alike, and a hidden projectile emits nothing. Being
placed and moving, a projectile's trail never pauses by default, so it has no
gap where it flew unseen (Level of detail, below).

## Level of detail

Each update, before anything steps, `ParticleRuntime::Attend` decides for every
instance whether it steps and at what emission scale. It reads the frame's
`ParticleViewer`s, which `ParticleSystem` builds from the `PresentedFrame`
published before presentation update: the same view-projection, and so the same
frustum, that extraction culls by later in the frame, then the camera carried
through each link end the presented camera looks into, built by the selection
and carried camera the renderer uses ([linked views](../renderer/linked-views.md#particle-detail)).
Every link end that requests a view counts, past the renderer's cap or not, at
every depth the renderer's settings allow; the one view the set can miss is one
seen inside a view the renderer keeps only for its margin for last frame's views
([linked views](../renderer/linked-views.md#particle-detail)). An instance is seen when any
viewer may see it, and is far only when it is past its far distance from every
viewer. With no viewer (a frame with no camera, Hoshi's preview, the tests and
benchmarks that step the runtime directly) every instance is seen and emits its
whole rate.

### Pausing what cannot be seen

An effect's `when_unseen` chooses what an instance does while nothing it holds or
could spawn may be in view (`ParticleUnseenPolicy`):

| Kind | Left out (`ByKind`) | Authored `simulate` / `pause` |
|---|---|---|
| Transient (`vfx.emit`, `vfx.emit_on`, contact effects) | simulates | always simulates: it must run to its end, and a paused transient would hold its slot and blocks for as long as it was unseen |
| Held (`vfx.attach`) | simulates: its timing is the game's (a three-second burn should last three seconds) | as authored |
| Placed (`ParticleEmitterComponent`) | pauses while its anchor stands still: level ambience is many emitters, mostly steady; one whose anchor moved since its last step simulates that update | as authored |

Only an anchored instance that is presented this frame can pause. A hidden one
emits nothing already and must keep ageing its world-space particles so it can
retire; an ended one has become transient. `particles.pause_unseen` (live) turns
pausing off for every effect.

**A moving placed anchor never pauses by default.** Pausing a moving emitter
drops the path it travels while paused, so a projectile trail that inherits no
velocity would leave a gap where it flew unseen. The placed default therefore
pauses an instance only while its anchor stands still: the frame's origin within
`kStillAnchorMetres` (1 mm) of where its last step ended (`StepFrom`). Measuring
from the last step rather than the last frame means an anchor creeping a little
each frame still counts as moving once its creep adds up. A teleport is not
motion: a jump (the serial of the anchor's drawn pose changing, or the anchor
not placed in the frame before) sets the step's start to the new pose, so a
paused emitter teleported somewhere still stays paused, and the jump itself
spawns nothing (Jumps, below). Only the next frame's movement from there counts.
An effect that authors `when_unseen: pause` keeps pausing however its anchor
moves; that is its author's trade, and it resumes as across a jump (below).

**The seen test** (`ParticleRuntime::MayBeSeen`) is conservative per emitter.
Every particle stays within its emitter's *travel bound*
(`ParticleTravelBound`) of where it spawned and of where it is now: the spawn
offset, the fastest start speed slowed by drag, the acceleration with gravity's
and the wind's pull, and twice the turbulence on each axis, integrated over the longest
lifetime by the same exact solution the step uses. A bounce never speeds a
particle up, so collision cannot carry it farther. An instance may be seen when,
for any emitter,

- its drawn bounds (the particles' box grown by `MaxReach`, as extraction culls
  them) grown by the travel bound touch the frustum, or
- it may still emit (a burst due, or emission not finished) and the path its
  origin covers this step, grown by the travel bound and `MaxReach`, touches the
  frustum, or
- it may still emit in world space and inherits velocity, which has no bound.

So a paused instance holds nothing that could reach the view over the rest of its
particles' lives, nor anything it would have spawned this frame; a fountain below
the screen edge whose plume rises into view is seen and steps
(`AnInstanceWhoseSpawnsCouldReachTheViewIsSeen`). For an emitter that does not
move, a simulated twin of a paused instance never has a quad in view
(`PausingHidesNothingASimulatedTwinWouldShow`, two runtimes on one camera path).
A paused emitter's bounds are those it was drawn with and its particles have not
moved, so extraction culls it in the same frame; it is never drawn while paused.

**Paused** (`ParticleActivity::Paused`): the instance is not stepped. Its
particles neither move nor age, its emitters' clocks hold, it casts no collision
rays and is promised none (`APausedEmitterIsPromisedNoRays`), and it costs one
seen test per emitter per frame. Its time unseen is dropped, exactly as time past
the clamp is (below): nothing catches up.

**When it comes back into view**, the first frame it may be seen it steps again,
from where it stopped:

- a steady placed effect (a vent, a fire) looks as it would have: it was off
  screen the whole time, and a steady population is the same at any moment;
- a finite or timed one resumes mid-play, behind by the time it was unseen; a
  placed one-shot that started out of view waits at time zero and plays the
  frame it can first be seen (`AFreshPlacedBurstStartedUnseenFiresTheFrameItIsSeen`);
- a paused still anchor that starts moving steps that frame, whether or not it
  can be seen, from where it stood: its last step ended there, so the path it
  covers is the path it took and distance emission lays it from its first metre
  (`APausedStillEmitterStepsFromWhereItStoodOnceItMoves`). Its velocity is that
  frame's motion. It pauses again once it has stood still for a step;
- a moving placed trail keeps laying its path while unseen and has no gap
  (`AMovingPlacedTrailKeepsLayingItsPathWhileUnseen`; `trail.sdata` relies on
  the default);
- under an authored `when_unseen: pause`, an anchor that moved while paused
  resumes as across a jump: nothing is spawned along the path it travelled
  unseen, no velocity is inherited for it, and a ribbon breaks there
  (`AnAuthoredPauseResumesAMovingTrailAtItsEmitterWithNothingAcrossTheGap`).
  An emitter that inherits velocity is never paused while it emits, by the rule
  above.

Nothing pops: everything a paused instance holds was off screen, and it holds
still until it may be seen.

### Far emission

An effect's `far_distance` and `far_rate` thin a held or placed instance that is
farther than `far_distance` x `particles.far_distance_scale` (live, default 1, 0
off) from the camera: its rate and per-metre emission are scaled by `far_rate`
(default 0: it stops emitting there). Bursts are not scaled. Its particles
already spawned live out their lives, so crossing the distance never pops: going
away the effect thins over a particle lifetime; coming closer it fills back in
over one, which with `far_rate` 0 is the same build-up as a fresh placed emitter
(see "Prewarm" below). The distance is measured to the instance's origin, and a
transient instance always emits its whole rate.

### Prewarm

A placed emitter whose zone becomes visible again still starts at time zero
(row (b) of the policy table) and builds up over its particles' lifetime;
`docs/deferred.md`, "Prewarming a placed emitter", holds the prewarm and its
trigger. Pausing does not change it and does not need it: an emitter paused off
screen keeps its population and shows it unchanged when seen. Far emission at
`far_rate` 0 is a second case of the build-up, at distance, opted into per
effect; neither has been seen to need prewarming, so it stays deferred.

## Clock and step

`ParticleSystem::PresentationUpdate` runs once per rendered frame. It measures
elapsed time on the simulation's presentation clock,
`PresentationTime::SimulationSeconds` (`(tick + alpha) * fixedDt`): the clock
camera effects and attached lights present on. It stops when the simulation is
paused and follows `time.timescale`. It is not wall time. The first frame, and
any frame whose clock went backwards, advances by zero.

The runtime itself reads no clock; a frame is three calls, each a function of
what it is given. Tests, benchmarks and the editor's preview
(`docs/editor/particle-workspace.md`) make them directly (`Update` is `Admit` then `Advance`, for a frame with nothing anchored):

1. **Admit** (`ParticleRuntime::Admit`). Queued requests become instances. The
   frame serial advances and the frame's counters reset.
2. **Anchor** (`ParticleAnchoring::Place`). Placed emitters are swept and
   started, anchored instances placed, hidden or ended (above).
3. **Advance** (`ParticleRuntime::Advance(effects, seconds)`):
   - **Refresh.** Each resident effect's reload version is compared with what
     the runtime last saw (see Hot reload).
   - **Attend.** Each instance is decided stepping or paused, and given its
     emission scale (Level of detail, above).
   - **Step.** Every stepping instance's emitters advance by the clamped interval; an
     instance started this frame is given a step of zero length, so a burst at
     time zero is visible the frame it starts.
   - **Retire.** A transient or held instance whose every emitter has finished
     emitting and holds no particle is destroyed, as is a placed one that holds
     no particle and was not placed this frame.

### The clamp

The interval is clamped to `particles.max_step` (default 0.1 s, cvar). Time
past the clamp is **dropped, and dropped for everything alike**:

- **Motion**: particles move by the clamped interval only.
- **Aging**: particles age by the clamped interval only, so nothing expires for
  the dropped time.
- **Emission**: emitter clocks advance by the clamped interval, so a rate owes
  only `rate * clamp` particles and a burst scheduled inside the dropped time
  fires on a later frame, when its emitter's own clock reaches it.

Nothing catches up. An effect behind a long hitch resumes where it was, as if
the hitch had been a pause, rather than spawning a backlog in one frame. The
update records `SteppedSeconds` and `DroppedSeconds`.

Distance emission is the one exception, because what it owes is a path, not a
time: a moving emitter behind a hitch covers the **whole path** it travelled,
with its particles' ages spread over the clamped step, so a trail has no gap
after a hitch (`ThePathPastTheClampIsStillCoveredWithAgesInsideTheStep`). Its
particles are still bounded by the emitter's `max_particles` (`Capped`).
Inherited velocity uses the real elapsed time, so a hitch does not inflate it.

### Motion

A particle moves under constant acceleration a (the world's gravity times the
emitter's `gravity` plus its `acceleration`) and linear drag k: dv/dt = a - kv.
The emitter keeps the two apart, since how hard gravity pulls is the World's to say
(`ParticleEnvironment::Gravity`, which `ParticleSystem` takes from `WorldGravityOf`;
`docs/physics/rigid-bodies.md`, "The world's gravity") and which way is its state's (below), and
`ParticleAccelerationUnder` forms a for the step and for the bounds alike. The step
uses the exact solution (`ParticleMotionOver`): v' = v e + a f and
x' = x + v f + a g, with e = exp(-kt), f = (1 - e)/k and g = (t - f)/k (their
series below kt = 0.001). Because the solution is exact, ten steps of 0.01 s
land where one of 0.1 s does, up to float rounding. With k = 0 it is the
ballistic arc; a long interval settles at the terminal velocity a/k. The
coefficients are computed once per emitter per step, so the particle loop is a
fused multiply-add per component.

### Which way they fall

A state of particles, an emitter's own or a linked one (Through a link), has one way down, that of a
`GravityFrame` (`docs/physics/rigid-bodies.md`, "An entity's own gravity"). `GravityIn(environment.Gravity, frame)`
is that state's gravity, and it alone goes into the step on whichever thread, the travel bound, the
aperture test's reach and a local-space instance's turned pull. One that falls as the World does takes the World's
gravity bit for bit.

| What | Its way down |
|---|---|
| an emitter's own particles, held or placed | the root's of the entity it follows, as it is drawn this frame (`ParticleEmitterFrame::GravityFrame`, set each frame it is placed). A child, a socket or a carried mesh has none of its own |
| what `vfx.emit` plays | `VerbInvocation::GravityFrame`, which the dispatcher fills: what the source names, or that of the entity that asked (`VerbInvocationSource::Producer`, or its root). Nobody behind it: the World's |
| a cue in an actor's log | that of what made it, when it did (`AbilityCueEntry::GravityFrame`): the actor's for a cue of its ability, or that of the side the place is on for one at `aim.start` or at a hit, the shot's where it struck for an impact, whatever it struck and whichever way its launcher falls by then |
| a cue of a pulse | the same, when the latest pulse that gave that cue was made (`AbilityCuePlace::GravityFrame`) |
| what a phase shows once as it starts | the actor's when it entered the phase (`AbilityRecord::PhaseGravityFrame`) |
| a splash | the World's, as the water's is |
| a contact effect | that of the particle that struck, where it struck |
| a linked state | fixed when it is made (Through a link) |

- **As it is drawn.** An entity's frame is the far side's from the tick it crosses in, but frames of that
  tick may still draw it before the opening (`PresentationSample::BeforeLatestJump`). Its emitters go by the
  side drawn: what they were last placed with, or for one first placed then, the up its root had before the crossing.
  Two crossings in one tick are drawn as one, from before the first.
  That is kept with the pose drawn (`RootUpBeforeCrossing`, `world/transform/PresentationPose.h`), and for as long: the
  frame's relocation record is gone by the next frame, which may run no tick and still draw the near side. A snap, as a
  mirror or a correction makes, keeps no up from before it. An emitter first placed between one and the capture that closes
  its tick falls by the root's frame as that is by then, though it is drawn where the root was.
- **What it costs.** Once a frame `ParticleAnchoring` asks whether anything in the World falls
  its own way: where nothing does, no emitter's root is looked up.
- **A one-shot effect goes by the live frame.** What `vfx.emit` plays starts at the point it is given, which is the
  tick's own and not one drawn, so it takes the gravity frame of whoever asked as that is then. An anchored effect is
  placed where its anchor is drawn, and takes the frame that goes with that.
- **Across a jump** (a teleport, a return to a start, a crossing that lays no path, as any that another machine made) an emitter
  whose gravity is another there leaves what it holds behind in linked states of no link (`LeaveBehindFallingAsBefore`),
  to fall on as it did. They count to the same four: with none left, what it holds falls the new way
  (`RefusedCrossings`). A crossing refused its path for want of them is counted once, and not again as it jumps.
- **Turned in place**, an emitter turns the fall of what it holds as well, since its gravity may turn a little every
  frame. Their speeds are measured again then (`MeasureFastest`): the aperture test takes a state's fastest speed and adds
  one pull to it, the new one, so what the old pull gave has to be in that speed.
- **Not turned:** the wind, an emitter's `acceleration` and turbulence are in world space for everybody.
- **On another machine** a held or placed effect falls as it does on the authority, since the frame of what it follows is
  replicated. One that starts once falls as the authority found it does, and is told so (On another machine).

#### On another machine

Which of them is told, and which each machine works out for itself:

| What | Told by |
|---|---|
| a held or placed effect, a trail, a socket's | nobody: what it follows is replicated with its gravity frame, and is drawn there |
| what a logic graph holds | nobody: the lease is told as a lasting fact without a gravity frame, and falls by what it is on (`docs/architecture/lasting-facts.md`) |
| what a response, a logic graph, a reaction or an animation's gameplay event shows once | the relayed verb, `NetCosmeticVerb::GravityFrame`. These run on the authority alone |
| a cue in an actor's log | the replicated entry. The owner's guess of it falls by the owner's own frame, and is matched with the authority's entry whichever way each falls |
| an animation's cosmetic event, a footstep, a splash | nobody: every machine makes it for itself |
| what a game shows on an authored event it hears | nobody: a client announces those its own simulation makes, and what it shows of them it shows alone |
| a cue of a pulse, and what a phase shows once | the replicated record of the activation. The owner's guess falls by the owner's own frame, as with a cue |

A client cannot work out from what it has which way a cue fell. The entry names no shot, and a mirrored actor's frame is
that of the tick it is drawn at, which is behind the cue. So a cue is told even where it fell as its actor did. An effect goes
by the up alone, so one is given a frame that only turns about up as one that turns nothing (`GravityFrameForEffect`,
`world/GravityFrame.h`), where the frame is taken: as a cue is appended, a pulse or a phase recorded and a verb dispatched. So
the authority shows its effect with the bytes it sends, and someone on the floor costs the same whatever doorways they came through.
There is one encoding, `GravityFrame`'s own schema: the log and the records each
send a list of them, and `NetGravityFrame` (`net/NetGravityFrame.h`) puts one into a message. What it costs is in
`docs/plans/networking.md`, section 7.5.

### Wind and turbulence

**Wind** acts through drag. An emitter's `wind` response s pulls its particles
toward the air's velocity w at its drag rate k: dv/dt = a + k(s w - v), which is
the motion above with acceleration a + k s w. The exact solution and its
partition independence are unchanged, the extra term is computed once per
emitter per step, and the particle loop is untouched. A particle with no drag is
not carried, so the compiler refuses `wind` without `drag`. Local-space
particles feel the wind turned into their frame, as they do gravity.

The air's velocity is a [presentation setting](../renderer/presentation-settings.md):
`wind` (`speed` in m/s, `heading` in degrees, 0 toward +Z and 90 toward +X),
layered game, world, graph, scene like bloom and resolved at the play zone by
`PresentationSettingsSystem`, which the particle system reads each frame
(`PresentationSettingsSystem::Current`). Every particle feels the play zone's
wind, wherever it is; a host without presentation settings has still air.

**Turbulence** is a seeded wander, not a force: a particle's position is its
path plus D(age), where each axis of D is `turbulence` metres times
`GradientNoise` (`math/GradientNoise.h`, the noise camera shake uses) of the
particle's seed at `turbulence_frequency` x age plus a phase of its own. A step
adds D(age + t) - D(age), so the sum over any partition of a life telescopes
to the same D, up to float rounding
(`TurbulenceWandersWithinItsStrengthTheSameAtAnyFrameRate`), and within the
clamp it is frame-rate consistent exactly as motion is: time past the clamp is
not wandered. D never exceeds twice the strength on an axis. Turbulence moves
positions only, not velocities, so drag does not damp it and it never makes a
particle faster. It costs three noise changes per particle per step, each
fetching its lattice gradients once when the step stays inside one noise cell
(`GradientNoiseChange`), about 25 ns a particle on the benchmark machine; the
step takes the per-particle loop (below) for an emitter that has it.

### Emission

Emitter time runs in double precision. Nothing spawns before the emitter's
`delay`; burst times and the emission window are measured from its end. A burst
fires in the step whose interval reaches its time (bursts are sorted at compile,
and an index makes each fire once). The window is `duration` long, or lasts
until the instance is stopped when `duration` is zero. A `loop` emitter repeats
its bursts and keeps its window open every `duration` seconds; the cycle count
is kept on the emitter state, so a step crossing a cycle boundary fires the next
cycle's bursts at their own instants and a step of any length crosses at most
`ceil(step / duration) + 1` cycles (the shortest loop is 0.05 s). A rate emitter carries the fractional particle it is owed between steps;
over the part of a step inside its window it spawns `floor(carry + rate * span)`
particles at the instants they fell due. Each spawned particle is advanced by
the exact motion for the part of the step after its spawn instant and starts
with that age, so a rate emitter is evenly spaced in time and does not pulse at
frame boundaries, and the same emission over any partition of the same total
time yields the same particles (`RateEmissionIsTheSameOverAnyPartitionOfTime`).
A particle whose sub-step age already exceeds its lifetime is counted spawned
and expired and never stored.

Every spawned particle starts where the emitter was at its spawn instant: the
origin is interpolated between where the step began (`StepFrom`) and the frame
just placed, by the part of the step before the spawn. A fast rate emitter
therefore leaves an even line rather than a clump at the step's end.

**Distance emission** (`per_metre`) spawns by the path the origin travelled in
the step, within the emission window: owed = carry + per_metre x distance, and
the j-th particle sits at path fraction (j - carry) / (per_metre x distance),
aged by the rest of the step. The same path split over any number of frames
yields the same particles (`DistanceEmissionIsTheSameOverAnyPartitionOfThePath`).
The path assumes constant velocity between two placed poses.

**Inherited velocity** (`inherit_velocity`, a fraction from 0 to 1) adds that
fraction of the emitter's velocity, the path over the real time between its
poses, to each particle's starting velocity.

**Jumps.** An anchored instance is placed with the serial of its anchor's drawn
pose, the `RelocationSerial` that `PresentationSampleOf` reports with it
(`docs/core-systems-map.md`, "Pose discontinuities"). When the serial differs
from the one it last saw, or when it was not placed in the frame before (its
first placement included), the step begins where the step ends
(`ParticleRuntime::Jump`): no path, so no distance particles across a teleport,
a crossing through a mapping or a return from hidden, and no inherited
velocity. The serial changes in the frame the drawn pose jumps, so a crossing
drawn on its near side for part of a frame's alpha is a path up to the frame it
is drawn across. A world-space instance's particles stay where they were
spawned. A rate or burst particle in that step spawns at the new pose. A
world-space instance's emitters also mark their strips broken, so the next
particle a ribbon keeps starts a new strip (Ribbons, below). A fresh instance
paused before its first step keeps where it was first placed, so the frame its
anchor starts moving it steps from there.

**Through a link, a path.** One relocation is not a jump for a world-space
instance: its anchor's root carried through a link. `ParticleAnchoring` notes
the frame's relocation of the root (`FrameRelocations`: the serial after it and
the mapping) with the runtime, one note an instance, and when the instance is
next placed with exactly that serial, one past the last it saw, the step looks
for the link (`ParticleRuntime::ResolveRelocations`). The note is kept until the
instance is placed with that serial or ends, since the drawn serial changes a
frame or so after the relocation
(`ParticleLink.ARelocationDrawnAFrameLaterIsStillAPath`). The path from where the
step began to where the anchor would be had it not been carried (the new origin
through the inverse mapping) must pass an aperture, and its continuation must
land within 1 cm of the drawn origin; then the step runs up to the entry plane
and on from the exit plane:

- distance emission lays that true path, so a trail has no gap at the aperture
  and keeps its spacing across it (`ParticleLink.ATrailLaidThroughALinkHasNoGap`);
- a particle spawned before the crossing instant sits on the near side, turned
  into the near side's frame (its cone axis and inherited velocity) and falling as the emitter did
  there, and one after on the far side;
- inherited velocity is the path's length along both pieces over the real time;
- particles already emitted stay where they were, on the side they were emitted, and fall on as they did.
  Before the step each emitter's chain is exchanged with its linked state for
  that link and side (made if needed; Through a link, below), so the emitter's
  own state is always on the side the emitter is, and what it laid on the near
  side is a linked state behind it, culled by its own bounds. A ribbon breaks at
  the aperture.

Anything else stays a jump: a relocation the path does not find (a dock, a
mapping that is not a link's), no active link, a paused instance, or an
instance with no linked state left for it (`RefusedCrossings`).

**Local space.** A local-space instance stores positions and velocities in its
frame's space, so a jump of its anchor, a crossing through a mapping included,
carries its particles with the frame: they are drawn on the far side as the
entity is, turned by the mapping's rotation, and their strips need no break.
Nothing is emitted by distance in local space, across a jump or otherwise. Its spawns start at the frame's origin with the frame's up as a
cone's axis, world-space acceleration (gravity) is turned into the frame's
current space each step, and extraction places each particle by the frame's
position and rotation. Distance emission and inherited velocity do not apply:
the emitter does not move in the space its particles move in.

**Suspension.** `SetSuspended` holds an instance's emission and its emitters'
clocks while its particles live on; resuming carries on where it stopped. The
placed emitter's `active` flag is its consumer.

**Disabled emitters.** An emitter authored `enabled: false` compiles with no
bursts, rate or distance emission and is never endless, and stays in its place in
the effect, so every other emitter keeps its index and its particles' seeds.

**Endless effects.** An emitter that loops, or has a rate or distance emission
with no duration, never finishes; its effect is `Endless`. Something must stop
it, so `vfx.emit` refuses it and only `vfx.attach` and placed emitters play it.
An instance that becomes transient (an `expire` or `continue` end) never runs
an endless emitter again.

### Randomness

Every random value is a stateless draw: `ParticleSeed(effectSeed, emitter,
serial)` gives each particle a 32-bit seed, and `ParticleUnit(seed, draw)` is
SplitMix64 of the seed and the draw's index. Directions come from
`DirectionInCap` (`math/geometry/3d/ConeScatter.h`, shared with
`ScatterInCone`), uniform over a spherical cap's area; a whole sphere is the cap
with edge cosine -1, a cone the cap of its half-angle, and a sphere's starting
offset is uniform in volume (radius times the cube root of a uniform draw).
Size, starting rotation, spin and flipbook frame are not stored: extraction
draws them again from the seed. `vfx.emit` with seed 0 takes a fresh seed from
the runtime's own sequence; any other seed reproduces the same particles.

## Collision

An emitter that sets `collides` strikes the physics world. It is cosmetic: a
particle is never a body, the simulation never reads a contact, and a particle
that is skipped, culled, refused or destroyed changes nothing in gameplay.

**Where the world comes from.** `PhysicsStepSystem` owns the one retained
`PhysicsWorld`. The engine registers the particle system after the game's
systems, where it registers projectiles, contact lines and the candidate
evaluator, and hands it `&PhysicsStepSystem::GetSimulation()` in
`ParticleSources`, as those systems get theirs; the system holds a
`PhysicsQueries` view of it. A game that registers no physics gives none, and
nothing collides. Tests, benchmarks and Hoshi's preview pass their own
`PhysicsQueries` in `ParticleEnvironment`.

**Ordering.** The queries run on the frame thread in
`FramePhase::Update`'s `PresentationUpdate`, which `FrameDriver` runs after
`FramePhase::Simulate`, so after every fixed tick of the frame, physics step
included. They read the bodies as the frame's last tick left them and never
overlap a step: the engine has one owner thread and steps physics only inside
`Simulate`. A frame that runs no tick queries the same bodies again.

**Which bodies.** Bodies exist only for partitions in the physics domain
(`RigidBodyBinding`), so a particle collides only where its region has physics:
a zone that is visible without physics participation, or a host where the zone
holds no bodies, has nothing to strike and its particles fall through. Triggers
are always passed through. Characters' bodies are passed through unless the
emitter sets `hits_characters`. Collision is world-space only: a local-space
start of an effect that collides (`ParticleEffect::Collides`) is refused and
counted (`RefusedLocalCollision`, logged once at each end of a streak), and
`vfx.attach` answers `Refused` for it. Space belongs to the instance, not the
effect, so this is checked where the two meet rather than by the compiler. An
effect reloaded to collide under an existing local instance does not collide.

**Sweeping.** Each step a moving particle casts one `PhysicsQueries::Raycast`
from where it was to where its exact motion (and turbulence) puts it, so no
speed tunnels through a surface between frames; a newly spawned particle's
path from its spawn point is swept the same way. The path is the chord of the
step's arc: a curve that grazes a surface between its ends is missed.

**Size.** A particle is as big as it is drawn. Its contact radius is its half
size at the end of the step (`ParticleHalfSize`: its size draw times its size
over life at that point of its life, so a particle growing or shrinking
collides at its size then): a quad's half side, a ribbon's half width, and for
a mesh particle the radius of the sphere it is scaled into. A flat quad lies in
the plane of the floor it would rest on, so its radius is zero; one flat across its instance's normal
(`facing_axis`) may meet that floor on edge, so it keeps its half side. The ray reaches
that radius past the path's end, so the particle's surface rather than its
centre meets a surface, and at a contact the centre is put where its surface
touches the struck surface's plane: `radius / cos` back along the path from the
hit, or, for a particle already nearer than its radius, pushed out along the
normal to its radius. A stopped or resting particle stands its radius (plus the
separation below) off the surface, and a bounce reflects the rest of the path
from that point. This is exact against a plane met along the ray; it is not a
sphere sweep, so a particle passing an edge or a corner within its radius
still overlaps it, and one resting keeps the height it settled at if it shrinks
later (`docs/deferred.md`, "Particles with a size when they collide: grazing
contacts, edges and size changes"). A contact effect plays at the surface, not
at the particle's centre. One ray per contact, as before
(`ASizedParticleRestsOnASurfaceRatherThanSinkingIntoIt`,
`ASizedParticleStartingWithinItsSizeOfASurfaceIsPutBackOut`).

**Responses** (`on_contact`):

| Response | At a contact |
|---|---|
| `bounce` (default) | the velocity along the normal is reversed and scaled by `restitution`, the velocity along the surface scaled by 1 - `friction`; the rest of the step's path is reflected the same way and swept again |
| `stop` | the particle stays where it struck, still, until its life ends |
| `destroy` | the particle is gone in that step |

A particle is left `kParticleContactSeparation` (2 mm) beyond its radius off
the surface along its normal, so its next ray starts clear of it. A particle bounces at most
`bounces_per_step` times (1 to 4, default 2) in one step: each bounce is a ray,
and a particle whose bounces are spent waits at its last contact until the next
step, so it never passes through. A ray that leaves a surface (one starting
inside a solid) is no contact.

**Rest.** A bounce whose rebound along the normal would be no faster than
`kParticleRestSpeed` (0.25 m/s) plus what the step's acceleration along the
normal adds in one step comes to rest; a `stop` contact always does. A resting
particle stays where it is, still, wind and turbulence ignored, and costs no ray
until it expires: the pool's `RestAge` column holds the age it came to rest at
(the end of the step it settled in; `kParticleMoving` until then). It stops
turning there too: a quad's spin and a mesh's tumble are evaluated at its rest
age, not its age, so settled debris lies still
(`ARestingParticleHoldsItsTurn`). It does not
slide: debris on a slope stops where its last bounce died, and a particle that
lands at a glancing angle with little speed into the surface stops even if it
was moving fast along it. A resting particle does not notice its surface moving
or going (a door opening under it leaves it in the air).

### The ray budget

`particles.max_collision_rays` (default 1024, live) bounds every colliding
emitter's rays in one update together, about 0.7 ms of queries against the
benchmark's level, within the 1 ms a frame phase may spend before it is a job
candidate; an emitter's own `max_rays` (0, none of
its own, by default) bounds it further. A bounce, a spawn's sweep and a step's
sweep each cost one ray, so a frame's physics query cost is at most the budget,
whatever content does.

**Fair shares.** At the start of the update each colliding emitter is promised
an equal share of the budget, or what it could need if that is less (every
particle it may hold while it still emits, the ones it holds once it has
finished), or its own cap. An emitter stepped earlier may use the rays nobody
is promised and those its own share leaves, never a share promised to an
emitter after it, so one emitter cannot starve the others and what an emitter
does not need passes to the ones stepped after it. The guarantee holds while
the budget is at least the number of colliding emitters; past that each share
is zero and the emitters stepped first are served first
(`AnEmitterAheadInTheStepCannotTakeTheRaysPromisedToOnesBehindIt`).

**Out of rays** (`out_of_rays`, per emitter). A moving particle that needs a
ray when its emitter has none left that update does what its emitter says, and
is counted (`RaysRefused`):

| Choice | What it looks like |
|---|---|
| `skip` (default) | the particle moves its whole step without a ray: it may pass through a wall or the floor that frame. A fast spark can vanish through a surface; one that misses a floor falls through and is gone below it. Particles already resting are unaffected. Over a few frames of shortage the effect looks right except for the escapes |
| `destroy` | the particle disappears in mid-air (`DestroyedOutOfRays`). Nothing ever passes through a surface, but a heavy frame thins the effect visibly, the particles past the budget popping out at once. For collision-sensitive effects (sparks in a corridor, debris that must stay in a room) this is the honest choice |

The refusal is logged once at each end of a streak. It is intended behaviour
under load, not a defect: benchmarks report it apart from unintended loss.

### Contact effects

An emitter's `contact_effect` (a `particle.effect`) is played where its
particles strike, facing along the contact normal, for the share
`contact_chance` of its particles chosen by their seeds (every contact of a
chosen particle plays it). A bounce plays it only when it is an impact, faster
into the surface than a settling bounce; `stop` and `destroy` contacts always
do. It goes through the same spawn-request queue as `vfx.emit`, as a transient
request with a seed derived from the particle's (`SplitMix64` of the instance
seed, the particle seed and the emitter), and starts in the next update's
Admit, aged zero: one frame after the contact. There is no second spawning path.

Bounds:

| Bound | Default | Past it |
|---|---|---|
| contact effects per update | 32, `particles.max_contact_effects`, live | refused and counted (`RefusedContactEffects`), logged once at each end of a streak |
| depth | `kMaxParticleEffectDepth` = 2: a contact effect's contact effects play, theirs do not | refused and counted |
| spawn requests | `particles.max_spawn_requests` (shared with `vfx.emit`) | refused and counted |
| shared room | contact effects never take the last quarter of `particles.max_effects` instances or of the particle blocks | refused and counted, so a storm of contacts degrades itself before it refuses anything content starts |
| cycles | an effect that names itself, directly or through other contact effects | does not load: the contact effect is a data dependency of the effect (`AssetType::Data`, beside its textures), and the data loader refuses a dependency cycle (`DataAssetLoader::LoadDependencies`, "dependency cycle") |

The contact effect loads with the effect that names it and stays resident while
it is, so it is always there to play. It is resolved to a handle when the
runtime takes the effect's definition (first use and each reload), not per
contact. A contact effect that is endless (it would never end by itself, as
`vfx.emit` refuses) or not resident in the runtime's cache is not played and
counts `UnresolvedEffects`; Hoshi's preview is the second case, since its cache
holds only the effect it shows.

There is no surface identity on a query hit (`docs/deferred.md`, "Surface
identity on physics query hits"), so a contact effect is the emitter's, not the
surface's: choosing splashes on water and sparks on metal belongs to a
surface-mapping layer above particles, which callers of `vfx.emit` already
reach through its `normal` and `point`.

### Contact marks

An emitter's `contact_mark` (a `decal.mark`, `docs/renderer/decals.md`, "Marks")
is left where its particles strike: a scorch under a spark, a spot under a drop
of blood. It is independent of `contact_effect`; an emitter may name either or
both. Which contacts leave one is the rule above: those of the particles
`contact_chance` picks, and of a bounce only an impact, so a contact that plays
the effect is one that leaves the mark. Both go through one function
(`EmitterStep::AdmitContact`), which counts each against a limit of its own.

The mark lies on the thing the ray struck, so a crate's stays on the crate. Where
the ray names no thing that is drawn, as with a level's own collision, it lies on
what stands still at that point. Its picture, size and roll come from the
particle's seed, so a particle that strikes twice leaves the same picture twice,
and its size is multiplied by the instance's scale. The instance's colour is not given to it: a mark is coloured by
its own asset.

The step only notes a mark (`ParticleRuntime::ContactMarks`). `ParticleSystem`
hands them to `LeaveDecalMark` on the frame thread right after the step, in the
order the emitters were stepped. Colliding emitters step serially, so
any number of workers leaves the same marks in the same order.

| Bound | Default | Past it |
|---|---|---|
| contact marks per update | 32, `particles.max_contact_marks`, live: most are one piece, of the 64 that may land in a frame | refused and counted (`RefusedContactMarks`), logged once at each end of a streak |
| the limits all marks share | `docs/renderer/constraints.md`, "Marks" | a particle's mark is `Optional` there: it takes room only from other particles' marks and gives its own to any other, so no burst costs a weapon its holes |

A mark that is not loaded, is not a `decal.mark` or wears a material that is not
a decal's is not left, and the log names the first such mark and why, once a
streak. A host without `DecalMarks`, such as a server or Hoshi's preview, leaves none.

## Through a link

A world-space particle whose step carries it through the front of an active
link's aperture goes on from the other aperture, its position and velocity
carried through the link's mapping (`docs/zone/links.md`). Local-space
particles move with their frame and never cross.

**Which apertures.** `ParticleEnvironment::Links` holds the World's active links
(`ActiveLinksOf`); with none, nothing below runs. A particle enters where `LinkEntry::Shown` lets it: the link's
`Directions` let a traveller in at that aperture and the far zone is drawn
(`ShowsWayThrough`). An aperture approached from behind is not a crossing
(`AParticleCrossesOnlyWhereTheLinkLetsItInFromTheFront`). The test is the
shared one, `ContinueThroughLinks` (`zone/ResolvedLinks.h`, on
`CrossApertureFromFront`), which traces, projectiles and the orbit camera use.

**The step with no link.** The emitter step is one template with the link work
compiled in or out (`EmitterStep<kLinking>`, in `ParticleStateStep.cpp` with
`ParticleRuntime::Step`, so the step inlines into the loop over states). An
instance steps the linking form only while a link is active, it is in world
space and `FindApertures` found it needing it (below); otherwise it steps the
form with no crossing test, no passage and no speed bookkeeping, the step from
before links. `StepInstances` picks the form once an update: with no link
active and no linked state held anywhere, no instance tests for either, and the
step's loops are the ones from before links. Link data an instance holds is
apart from it: its linked states and its passage live in a runtime table entry
(`ParticleLinkedStates`), and the instance keeps only that entry's index, so
the loops over an instance's states test it only while some instance holds an
entry (`HoldsLinkedStates`, one count for the runtime), and a game that has
never had a link tests nothing. Relocation notes are made only by a relocation,
and the update's sweep of them is skipped while there are none. A state's fastest
particle (`FastestSquared`) is kept while links are active by `FindApertures`
(the speed it will spawn at, raised, and zero while the state is empty) and by
arrivals; the update that first sees an active link measures it from the
velocities (`AParticleFlyingBeforeALinkIsActiveCrossesOnItsFirstStepWithIt`). Linked
states outlive the links: with none active they move on, unchecked, by the
form with no crossing (`ALinkedStateMovesOnWhenTheLinksGo`).

**Finding the particles.** Before the step, `FindApertures` grows each state's
bounds by how far a particle of it can go this step (`ParticleStepReach`: the
fastest it holds or will spawn, or under drag the terminal speed if faster,
times the step, plus twice the turbulence, plus `MaxReach`), with the path its
origin covers for a state that emits. A box that meets an aperture's bounds and
straddles its plane over its rectangle (`BoxStraddlesAperture`) meets the
aperture (`ParticleEmitterState::MeetsAperture`) and tests each particle's step
against the links; every other state keeps its loop, the fused one included. An
instance with no such state, no linked state and no passage
(`ParticleEffectInstance::StepsLinks` false) steps the form with no link test
whole, so a link far from it costs it the aperture test and nothing in the step.

**Splitting the step.** A particle that does not collide is flown exactly to the
crossing fraction of its chord, carried through the mapping, and flown the rest
of the step. Its gravity on the far side is `GravityFramePast` the link (`zone/CrossingAdmission.h`): turned by the
mapping where the link carries gravity, and what it was where the link preserves it. The authored acceleration and the
wind are the World's on both sides. Through an upright link, and through any that carries gravity for a particle with
neither, that is where the mapping puts the end of its whole flight
(`AParticleCrossingMidStepEndsWhereTheMappingPutsItsWholeFlight`), and on a
straight path where it ends does not depend on how the time is split
(`WhereAParticleCrossesDoesNotDependOnHowTheStepIsSplit`). On a curved path the
crossing instant is the chord's, the limit sensors share. A particle crosses at
most once a step: the rest of the step is flown from the exit without another
test (`AParticleCrossesOnceAStepAtMost`). It keeps its seed, age and lifetime,
so it is drawn as it would have been.

**Linked states.** A crossed particle leaves its state by the swap-removal
expiry uses and is appended to a *linked state* (`ParticleLinkedState`): a
second state of the same emitter, keyed by the link, the aperture entered and which way is up past it,
with its own chain and bounds, made when the first particle needs it. So particles that reach one aperture falling
different ways, as when their emitter was turned over in between, are held apart, each falling its own way
(`ParticleOwnGravity.TwoWaysOfFallingAtOneOpeningAreNotMixedAndTheFifthIsRefused`). Two ups within `kFallAlikeRadians`
(1e-5) are one: they differ by the rounding of the ways they were worked out. Keys are
spatial, as seen from where the emitter is: a particle in a linked state that
goes back through the link it came by returns to its emitter's own state
(`AParticleCrossingBackReturnsToItsEmittersState`) if it falls as those do, and any other crossing
goes to that emitter's linked state for the link, the aperture it entered and its up. A
linked state emits nothing, is culled by its own bounds
(`ALinkedStateIsCulledByItsOwnBounds`), and is dropped once its last particle
expires; the instance retires when every state has
(`ALinkedStateHoldsWhatCrossedAndRetiresWithItsLastParticle`, which checks the
block invariant on every chain). `max_particles` bounds the emitter's own
state; particles that have crossed no longer count against it.

Within an update an instance's own states step first, then its linked states in
the order they were made, each moving only the particles it held when the
update began. A particle arriving in a state is where its crossing left it and
is not moved again that update, and a state made by a crossing is stepped in the
same pass holding only arrivals.

**Collision at an aperture.** A colliding particle in a state that meets an
aperture casts `RaycastThroughLinks` with the engine's local collision sets
(`ParticleEnvironment::LocalCollision`, the character movers' sets) and the
entry particles cross by (`kParticleLinkEntry`, `LinkEntry::Shown`), so the wall
a flush aperture is set on is open across it
(`ParticleThroughFlushWallTest.AColliderPassesADoorSetFlatOnItsWall`) and is
still met beside it. The ray's passage (`LinkedRaycastHit::Through`) is the one
decision: when it reaches the aperture before any contact, the rest of the chord
is carried through the mapping, as a bounce reflects it, and swept again from
the exit with `RaycastFromLinkExit`, so what stands in front of the exit is
struck and the wall the exit is set on is not. No second test of the same chord
against the apertures runs, so the ray and the crossing cannot disagree
(`AColliderCrossesALinkOnlySeenWhereTheWallBehindItsPlaneLeavesNoOpening`,
`ALinkOnlyATravellerMeetsDoesNotLetAColliderThroughAWallBeyondIt`, which
failed before). A link whose zones have no physics holds no sets, and a
`Shown` entry then reads the level alone; a wall flush with an aperture that has
no opening cut in it blocks sized particles, as the ray finds it. A colliding
particle's path is a chord already, so it is carried rather than flown again:
the whole step's velocity is rotated through the mapping, the step's gravity with it. That is exact for a link that
carries gravity and for an upright one. Through a tilted link that preserves gravity, the pull of the part of
the step after the crossing points the turned way for that one step; the next is right. Acceleration and wind are off by
the same part of a step through any link that turns them. Whether the particle then comes to rest is asked of the far
side's pull. Rays come from the budget and fair
shares as before (a linked state is promised rays as an emitter that has
finished emitting is); the crossing costs none. A far zone drawn without physics
has no bodies, so a colliding particle falls through there, as anywhere such.

**Limits.** The table of link data holds one entry an instance at most, taken
when its first linked state or passage needs one and given back when it holds
neither; it is reserved at `particles.max_effects`, so it never grows and is
never full (`EveryInstanceMayHoldLinkedStatesAtOnce`). At most
`kMaxLinkedParticleStates` (4) linked states an instance, every emitter's
together, whichever way each falls: a particle that would need a fifth expires at the
aperture, counted as `RefusedCrossings` and logged once at each end of a streak
(`PastTheLinkedStateLimitAParticleExpiresAtTheApertureAndIsCounted`). A
crossing into a state that needs a block when the pool has none expires there
(`RefusedParticles`).

**Workers.** A state that meets an aperture moves in its serial step, since its
crossings append to other chains; the rest move ahead as before (Workers).
Move and MoveEach are one copy per `kLinking`, called by the serial step and by
`MoveParticleState` alike, so a worker's move is the serial move's code.
`ParticleLink.ParticlesThroughALinkMatchTheSerialStepAcrossWorkers` compares
every column and bound against the serial step with 0, 1, 3 and 8 workers, and
`ALinkNoParticleReachesChangesNothing` that a link nothing reaches changes no
bit.

## Storage

Particles are not entities. They live in `ParticleBlockPool`: one column per
value (position xyz, velocity xyz, age, inverse lifetime, the age it came to
rest at, seed, and a byte marking a ribbon's strip start; 41 bytes a particle),
each allocated once at the runtime's capacity, carved into blocks of
`particles.block_size` particles. An emitter state holds a chain of blocks
(head, tail, count); the chain links live in the pool, so holding blocks
allocates nothing. The invariant, checked by the tests: an emitter with n
particles holds exactly ceil(n / B) blocks, all full but the last.

Within an emitter the step is a few homogeneous loops over a block at a time,
with the emitter's definition looked up once: integrate (and grow the emitter's
bounds), expire, emit. An emitter that collides or has turbulence integrates in
a second loop, a particle at a time, which skips resting particles, adds the
wander and sweeps the path; every other emitter keeps the plain fused loop.
There is no per-particle emitter index and no per-particle allocation.

Expiry is swap-removal: an expired particle is overwritten by the emitter's
last one, and the same index is tested again, so neighbouring expiries and the
last particle expiring are one path. When the removal empties the tail block,
the block goes straight back to the pool.

### Ribbons: spawn order is storage order

A ribbon is drawn through its emitter's particles in the order they spawned
(`docs/renderer/particles.md`, "Ribbons"). Swap-removal scrambles that order, and
the seed does not keep the spawn serial, so rather than recover the order every
frame (a sort by age of every ribbon's particles, O(n log n) each frame), a
ribbon emitter keeps it:

- **It spawns in order.** The compiler allows a ribbon a rate or a per-metre
  emission, not both, and no bursts. Each of those spawns in time order within a
  step, and a loop's cycles follow each other, so every particle is appended
  after every older one. Particles already held are at least a step old by the
  time the step's spawns are appended, so nothing new interleaves with them.
- **It expires in order** (`EmitterStep::ExpireInOrder`): one pass with a read
  and a write cursor over the chain moves each survivor down over the expired
  before it, then returns the emptied tail blocks. Blocks freed mid-life are the
  tail's, so the invariant above (ceil(n / B) blocks, all full but the last)
  holds, and storage order stays spawn order however lifetimes are drawn
  (`StorageOrderStaysSpawnOrderThroughExpiryAndBlockReuse`).
- **Breaks travel with it.** A jump marks the emitter's strip broken
  (`ParticleEmitterState::StripBroken`); the next particle it keeps carries
  `StartsStrip`. When a particle carrying it expires, the mark passes to the next
  survivor, or back to the emitter if it was the newest, so a jump is never
  bridged however the particles around it die
  (`ABreakSurvivesTheParticleThatCarriedItExpiring`).

The cost is the expiry pass: every survivor after the first expiry is copied
once (eleven columns), O(n) per step, where swap-removal copies one particle per
expiry. Its measured cost is under Benchmarks. Extraction then reads the
particles in storage order and sorts nothing.

Effect instances are records in a `HandlePool` addressed by
`ParticleEffectHandle` (`Handle<ParticleEffectInstanceTag>`, generational). The
pool allocates one record per instance on the heap; that is one allocation of
872 bytes per started effect, measured as part of the churn benchmark
below, and accepted rather than adding a second generational pool
(`docs/deferred.md`, "Hand-rolled generational pools", names `HandlePool` the
one). Slots are reused, so starting and ending effects repeatedly does not grow
the pool past its peak.

### Complexity

- **Step**: O(n) for an emitter's n particles: one integration pass, one expiry
  scan, O(1) per spawn.
- **Block reclamation while an emitter lives**: O(1) per freed block, inside
  the expiry scan; each removal is one eleven-column copy. A ribbon emitter's
  in-order expiry copies every survivor after the first expiry once, O(n) a step.
- **Destroying an instance** (retirement, `Destroy`, a restart, `Clear`):
  O(blocks held), walking each emitter's chain onto the free list. No
  per-particle work, plus an O(1) handle erase and effect-lease release.
- **Admission**: O(1) expected per request (effect slots are found by a hash of
  the asset handle).
- **Retirement check**: O(instances x emitters) per update.
- **Level of detail**: O(instances x emitters) per update with a viewer, up to
  two frustum-box tests and one travel bound (an exp) per emitter of a presented
  anchored instance whose policy pauses; one distance test per presented
  anchored instance. A paused instance costs nothing else.
- **Refresh**: O(resident effects) per update; a reload adds one O(instances)
  pass.
- **Placement sweep**: O(placed emitters in `Visible` partitions), one cached
  query and one hash lookup (entity to instance) each; emitters in dormant zones
  cost nothing.
- **Anchoring pass**: O(anchored instances), one liveness check each, a
  partition membership test and a pose sample for a held one, a component check
  for a placed one not swept. A socket adds a socket lookup by name.
- **Zone detach**: its N placed emitters are ended in the next frame's anchoring
  pass, O(N) plus, for `destroy`, O(blocks held); `expire` instances free their
  blocks as their particles expire.
- **Release** (`vfx.attach` letting go): O(queued requests + instances).
- **Collision**: at most `particles.max_collision_rays` rays an update, each a
  broad-phase and narrow-phase query in the physics backend (about 0.7 µs each
  against the benchmark's level, below); resting particles cost nothing. Planning the
  shares is two passes over the colliding emitters, O(instances x emitters).
- **Turbulence**: three noise changes per wandering particle per step.
- **Contact effects**: O(1) per contact, at most `particles.max_contact_effects`
  requests an update.
- **Contact marks**: O(1) per contact, at most `particles.max_contact_marks` an
  update. What one costs once left is in `docs/renderer/constraints.md`, "Marks".
- **Links**: with no active link, one empty check an update. With L active
  links, a box test per state per aperture (2L) an update, and for each
  particle of a state that meets an aperture one segment test per aperture a
  step; a crossing is an O(1) append, its removal part of the expiry scan.

## Workers

The step runs on the frame thread, except that wandering particles may move
across the engine's frame lane (`ParticleEnvironment::Jobs`, from
`ParticleSources::Jobs`; `docs/ecs/parallelization.md`). Moving a particle reads
and writes only that particle's columns and its emitter's definition and
motion; expiry and emission take and return the pool's blocks, colliding moves
spend the ordered ray budget and queue contact effects and marks, and those stay
serial.

**Plan, fan out, step.** After the level of detail and the ray plan,
`ParticleRuntime::MoveAhead` counts the particles of stepping emitters that
wander (turbulence) and do not collide. Past
`ParticleRuntime::kParallelWanderers` (32768), it lists every stepping emitter
that does not collide, splits each into ranges of whole blocks of at most
`kParticlesPerMoveJob` (4096) particles, and moves the ranges through one
`ParallelFor`, each range growing a bounds box of its own. The boxes are merged
per emitter in range order, then the serial steps run as before, in instance
order: an emitter moved ahead takes its merged box and skips its own move, and
every other emitter, colliding ones among them, moves inside its step. Below the
count, or with no job system, nothing moves ahead and the step is the serial
path unchanged. The plan's two lists keep their peak capacity and add no limit:
one entry per stepping emitter that does not collide, and one per 4096 of their
particles.

**Why the result is the serial one.** A particle's move is a function of its
own columns, its emitter and the step, so where it runs does not change it; a
box's minimum and maximum are exact, and merging in range order keeps which of
two equal values (a signed zero) wins, so the merged box is the serial box bit
for bit. An emitter moved ahead moves by the form of the step its serial step
would (Through a link), and that form is one copy of Move and MoveEach per
`kLinking`, which the serial step and `MoveParticleState` both call. The
contraction of a multiply-add is not left to the compiler: a particle's position
and velocity are advanced with `std::fma` (`ParticleScaledSum`), which is exactly
rounded wherever it is inlined, and the acceleration's terms are computed whole
once before the loop (the world-space pull rounded once a component,
`ParticlePullOf`; a local-space one turned out of line, `ParticlePullTurned`). `JobSystem(0)` runs the same ranges inline in order: it is the serial
reference with the plan included.
`ParticleAir.WanderingParticlesMovedAcrossWorkersMatchTheSerialStep` steps two
transient instances and a turning local-space one (turbulent quads, a turbulent
ribbon and a calm emitter, wind, uneven frame times) for 150 frames and compares
every column of every particle and every emitter's bounds against the serial run
for 0, 1, 3 and 8 workers.

**Why only wander.** A calm particle's move is a few multiply-adds (the dense
100k population steps in about 0.39 ms, moves, expiry and emission together),
under the 1 ms gate; a wandering one draws three noise changes, about 25 ns, and
the turbulent 100k population steps in 2.9 ms serially. Once a dispatch is paid
for wander, the calm emitters' moves ride along. Collision does not: the ray
budget's fair shares pass what an emitter leaves to the ones stepped after it,
and the physics queries are not established as safe from workers, so it stays
on the frame thread (`docs/deferred.md`, "Colliding particles across workers").

Extraction writes its records across the same lane
([renderer/particles.md](../renderer/particles.md), "Extraction across workers").

## Limits

Every limit refuses past itself, counts what it refused, and never disturbs
what it already holds. A refusal is reported in `ParticleUpdateStats` and
`RenderStats`, and `ParticleSystem` logs once when a limit starts refusing and
once when it stops (`RepeatedFailureLog`). Nothing here affects gameplay:
particles are cosmetic and the simulation never reads them.

| Limit | Default | Set by | Past it |
|---|---|---|---|
| Living particles (block pool) | 65536, rounded up to whole blocks (2.6 MiB) | `particles.capacity`, before startup | a spawn needing a new block is refused (`RefusedParticles`) |
| Block size | 32 particles (chosen from the benchmark below) | `particles.block_size`, before startup | — |
| Effect instances, every kind | 1024 | `particles.max_effects`, before startup | a request or a placed emitter is not started (`RefusedEffects`); a placed emitter is tried again each frame it is drawn |
| Spawn requests per frame, `vfx.emit` and `vfx.attach` together | 256 | `particles.max_spawn_requests`, before startup | the verb answers `QueueFull` (`RefusedRequests`) |
| Particles per emitter | authored `max_particles`, at most 16384 | the effect | spawns past it are `Capped`: authored, not overload |
| Emitters per effect | 8 | compiled | the effect does not compile |
| Bursts per emitter, keys per curve | 16, 16 | compiled | the effect does not compile |
| Step | 0.1 s | `particles.max_step`, live | time past it is dropped (above) |
| Collision rays per update, every emitter together | 1024 | `particles.max_collision_rays`, live | a particle needing one moves by its emitter's `out_of_rays` (`RaysRefused`; intended, see Collision) |
| Collision rays per emitter | authored `max_rays`, 0 for none of its own | the effect | as above |
| Bounces per particle per step | authored `bounces_per_step`, 1 to 4 | the effect | the particle waits at its last contact until the next step |
| Contact effects per update | 32 | `particles.max_contact_effects`, live | refused and counted (`RefusedContactEffects`) |
| Contact marks per update | 32 | `particles.max_contact_marks`, live | refused and counted (`RefusedContactMarks`) |
| Contact effect depth | 2 | `kMaxParticleEffectDepth`, compiled | refused and counted |
| Linked states per effect instance | 4 | `kMaxLinkedParticleStates`, compiled | a particle that would need another, for another emitter, link, side or up, expires at the aperture (`RefusedCrossings`); an anchor whose path through a link would need one jumps, counted the same; one that jumps to another gravity with no state left for what it holds turns its fall, counted the same |
| Link data entries (linked states and passage) | one an instance, reserved at `particles.max_effects` | the instance limit | cannot be exceeded: every instance can hold one at once |
| Relocation notes | one an instance, reserved at `particles.max_effects` | the instance limit | cannot be exceeded: a later relocation replaces the instance's note |
| Crossings per particle per step | 1 | compiled | the rest of its step is flown from the exit without another test |
| Drawn particles per frame (quads and ribbon joints) | 65536 | `render.particles.max_instances`, live | see the rendering doc |
| Drawn mesh particles per frame | 16384 | `render.particles.max_mesh_instances`, live | see the rendering doc |

A request naming an effect no longer resident when it is admitted is counted
`UnresolvedEffects` and starts nothing.

The level of detail adds no limit either: it only skips steps and thins
emission, and refuses nothing. Anchoring adds no limit of its own: a held or placed instance is an effect
instance, the entity-to-instance map is reserved at `particles.max_effects`,
and a `vfx.attach` request is a spawn request. Transient, held and placed
instances share the one instance limit, so a level whose placed emitters fill it
leaves no room for impacts; every refusal is counted and logged once at each end
of a streak (`ParticleSystem`). A suspended or finished placed instance keeps
its slot while its entity is drawn, holding no particle blocks once its
particles expire (872 bytes). `ParticleUpdateStats::EffectsEnded` counts
the anchored instances ended because their entity went. The
boundary is covered by `EveryLimitRefusesAndCountsWithoutDisturbingWhatItHolds`
and the anchoring tests.

## Hot reload

Effects are read through `DataAssetCache`. The runtime holds, per effect being
played, an owning reference to the cache entry (so the effect, and the textures
its compile declared, stay loaded while any instance plays it) and the compiled
value itself by `shared_ptr`, so what an instance reads never changes under it.
Each update compares the entry's reload version with the one it holds.

On a change, **every instance of that effect restarts**: its particles are
freed, its emitters start again at time zero with the new definition (the
emitter count may change), and it keeps its handle, frame and seed. The
effect's serial changes so extraction resolves its textures again. A save that
fails to compile leaves the cache's value, and so the instances, as they were;
should an entry ever stop reading as a `particle.effect`, its instances are
retired rather than restarted against nothing. A restart
cannot run against a half-old definition, and it costs at most one effect's
particles once.

## Instrumentation

`RenderStats` carries the runtime's counters (`ParticlesLive`,
`ParticleCapacity`, `ParticleMemoryBytes`, `ParticleEffectsActive`,
`ParticleEmittersActive`, `ParticlesSpawned`, `ParticlesExpired`,
`ParticlesRefused`, `ParticleEffectsRefused`, and for collision
`ParticleRaysCast`, `ParticleRaysRefused`, `ParticlesDestroyedOutOfRays`,
`ParticleCollisions`, `ParticleContactEffects`, `ParticleContactEffectsRefused`,
`ParticleContactMarks`, `ParticleContactMarksRefused`,
and for the level of detail `ParticleEffectsPaused` and `ParticleEffectsFar`)
beside the draw counters (`ParticleEmittersCulled` among them), and `CpuScope::ParticleSimulate` reports the last
update's time (measured by the system around `Update`, reported at extraction
because the scope set resets there). `CpuScope::ParticleCollide` is the part of
it spent stepping emitters that collide, rays included, measured by the runtime
around each such emitter's step (`ParticleUpdateStats::CollideMilliseconds`).
The render stats panel shows them under "Particles", and a capture records them.

## Benchmarks

`scripts/bench_particles.sh` runs `ParticleBench.Generate` from the profile
preset, pinned to the performance cores; `SENCHA_PARTICLE_BENCH_ONLY` picks
groups (`transient`, `anchored`, `collision`, `facing`, `culling`, `detail`,
`ribbon`, `mesh`, `workers`, `links`), `SENCHA_PARTICLE_BENCH_SCENARIO` one
scenario of the transient, anchored, detail and links groups for a profiler, and
`SENCHA_PARTICLE_BENCH_BINARY` runs a saved earlier build for an A/B. Simulate is one update (`Admit` and `Advance`),
extract one `ParticleExtractor::Extract` of every particle, medians of 120
frames of 1/60 s after the population reached steady state. A run that
refused, capped or dropped work fails; culling in the culling and
level-of-detail scenarios and ray refusals in the budget scenarios are intended
and reported apart.

- **transient**: eight dense emitters; 50-particle effects on a grid (sparse);
  20-particle bursts started and retired every frame (churn); one burst decaying
  while its blocks return; at 10k and 100k and block sizes 16 to 256.
- **anchored**: held instances on 400 or 4000 moving entities; placed emitters
  moving at 300 or 1200 m/s spawning by the metre; a zone of 250 or 2000 placed
  vents unloading.
- **collision**: fountains over a floor and 81 pillars with collision off, an
  unbounded ray budget and the default one for each `out_of_rays`; a storm of
  contact effects; the dense population calm and turbulent; one spawn's cost.
- **facing**, **culling**, **detail**, **ribbon**, **mesh**: the dense population
  with each facing; the sparse one all on screen and mostly off; 2000 placed vents
  in view, mostly unseen (simulating, and pausing), and past a far distance; the
  dense population as quads and as ribbons; as tumbling and velocity-facing meshes.
- **workers**: extraction of the dense population (camera- and velocity-facing,
  sorted, ribbon, mesh) and of the 100k sparse one at the default drawn budget,
  serially and on 4, 8 and 12 threads; the dense population calm and turbulent
  stepped the same ways at 10k, 65536 and 100k.
- **links**: four dense emitters spraying at an aperture 1 m away, at 10k and
  50k (four emitters of at most 16384 each): with no link (`links_none`), with a link no particle reaches
  (`links_far`), and through the link (`links_through`, which fails if nothing
  crossed).

**Method.** Measured 2026-11-28 on an Intel i7-13620H (six performance cores,
twelve threads, pinned to them), GCC 15.3.1, profile preset. The machine is
shared, so every run waits for no compiler running and a one-minute load under
2.5, and a run during which either changed is discarded. Phase 6's comparison
interleaves the build before it (saved) with the build after it, three clean
runs each, one after the other (load 1.4 to 2.7); the spread is the range
across the three as a share of the median. The same saved binary measured 4 to
10 % slower on simulation an hour after its first runs, so differences across
sessions of that size are the machine, not the code: the earlier phases'
unattributed 5 to 15 % transient regression and the 1.98 to 2.19 ms quad
extraction step were recorded across sessions and are not attributed here
either (a profile of both builds shows the step's cycles unchanged).

**Before and after Phase 6** (block 32; milliseconds; spread in brackets):

| Scenario | Simulate before | after | Extract before | after |
|---|---|---|---|---|
| dense 10k | 0.036 (2 %) | 0.035 (1 %) | 0.215 (1 %) | 0.143 (0.2 %) |
| dense 100k | 0.432 (3 %) | 0.405 (2 %) | 2.17 (3 %) | 1.44 (1 %) |
| sparse 100k | 0.459 (1 %) | 0.465 (2 %) | 2.51 (1 %) | 1.68 (1 %) |
| churn 100k | 0.860 (2 %) | 0.834 (3 %) | 3.11 (2 %) | 1.98 (1 %) |
| attached, 4000 emitters | 0.495 (2 %) | 0.542 (2 %) | 2.80 (0.2 %) | 1.79 (0.2 %) |
| distance, 640 emitters | 0.423 (1 %) | 0.406 (1 %) | 1.55 (1 %) | 1.03 (1 %) |
| zone detach steady, 2000 | 0.352 (1 %) | 0.364 (1 %) | 1.58 (1 %) | 1.04 (0.4 %) |
| turbulent 100k | 2.94 (1 %) | 2.98 (4 %) | 2.17 (0.4 %) | 1.45 (3 %) |
| facing velocity 100k | 0.389 | 0.395 | 3.38 (1 %) | 2.40 (0.3 %) |
| facing upright 100k | 0.426 | 0.402 | 2.00 (2 %) | 1.17 (0.4 %) |
| culling, all on screen 100k | — | — | 2.52 (1 %) | 1.66 (0.3 %) |
| culling, a fifth in view 100k | — | — | 0.457 (2 %) | 0.317 (0.3 %) |
| ribbon 100k | 0.759 (1 %) | 0.753 (1 %) | 2.59 (2 %) | 1.77 (0.4 %) |
| mesh, tumbling 10k | 0.036 | 0.035 | 0.536 (1 %) | 0.416 (1 %) |
| mesh, facing velocity 10k | 0.036 | 0.035 | 0.569 (0.4 %) | 0.478 (1 %) |
| 2000 placed vents in view | 0.430 (2 %) | 0.427 (3 %) | 1.58 (1 %) | 1.04 (1 %) |
| collision 10k, unbounded rays | 6.70 (0.1 %) | 6.88 (0.3 %) | 0.224 | 0.152 |
| collision 10k, default budget, `skip` | 0.814 (1 %) | 0.834 (1 %) | 0.221 | 0.151 |
| contact storm, 100 sprays | 8.46 (1 %) | 8.42 (1 %) | 0.458 | 0.319 |
| one spawn | 60.7 ns | 58.4 ns | — | — |

Serial extraction is 29 to 42 % cheaper everywhere (mesh 16 to 23 %). Three
changes, each measured on its own against the build before it: writing records
in planned ranges, with the seeded draws inline and only the draws a record uses
made (15 to 33 % across the extraction scenarios; ribbons unchanged); the
packing helpers inline, which the profile showed GCC leaving out of line as
cold calls, `PackColor` alone a fifth of extraction's samples (a further 10 to
14 %, ribbons 32 %); and sorting by precomputed integer keys (sorted emitters
42 to 45 %). Simulation is unchanged within a few per cent either way: no
change touched the calm step, and the differences, up to 9 % for 4000 held
emitters, show no matching difference in the step's cycles in a profile of the
two builds. Collision costs about 3 % more in the unbounded scenario, which casts
2 % more rays: particles now rest their half size off the floor, so the
population differs. The flat profile (`perf record`, cycles; call graphs are not
permitted on this machine) after the changes puts extraction's time in the
range writer, everything per record inlined into it.

**Across workers** (Phase 6 build; milliseconds):

| Extraction, 100k | Serial | 4 threads | 8 | 12 |
|---|---|---|---|---|
| camera-facing quads | 1.44 | 0.373 | 0.262 | 0.219 |
| velocity-facing quads | 2.39 | 0.636 | 0.415 | 0.327 |
| sorted quads (8 emitters) | 5.99 | 1.64 | 1.20 | 1.20 |
| ribbons (8) | 1.78 | 0.472 | 0.386 | 0.387 |
| meshes | 4.19 | 1.15 | 0.826 | 0.640 |
| sparse, 65536 drawn of 100k | 1.09 | 0.377 | 0.274 | 0.267 |

| Step | Serial | 4 threads | 8 | 12 |
|---|---|---|---|---|
| calm 100k | 0.372 | 0.373 | 0.372 | 0.372 |
| turbulent 65536 | 1.94 | 0.672 | 0.557 | 0.541 |
| turbulent 100k | 2.97 | 1.00 | 0.797 | 0.647 |

At 10k nothing is written or moved across workers (below both thresholds) and
the times match the serial ones. Four threads write 100k camera-facing quads in
0.373 ms against 1.44 / 4 = 0.359: one dispatch costs about 15 µs here, against
the roughly 300 µs measured under WSL2 that set the 1 ms gate
(`docs/ecs/parallelization.md`). That is why `kParallelRecords` is 32768 rather
than the 1 ms of records the gate would give (about 70k camera-facing quads):
32768 of the cheapest records take about 0.47 ms serially and about 0.13 ms on
four threads. A sorted emitter or a ribbon is one range, so eight of them stop
scaling at eight threads; a step past eight threads gains little because
expiry and emission (about 0.3 ms at 100k) stay serial. The calm step is not
moved across workers, by design.

**Block size: 32**, unchanged from Phase 1. Simulate at 100k for block 16 / 32 /
64 / 128 / 256: dense 0.399 / 0.405 / 0.393 / 0.370 / 0.341; sparse 0.568 /
0.465 / 0.448 / 0.497 / 0.760; churn 0.862 / 0.834 / 0.931 / 1.29 / 1.94. Block
occupancy is the deciding cost: a 20-particle burst holds 62 % of its slots at
16 and 32, 31 % at 64 and 8 % at 256, and churn and sparse populations slow as
blocks grow. 32 keeps small emitters at 62 to 78 % occupancy within 5 % of the
best dense figure.

**Other readings, this run.** A ray costs about 0.7 µs against the level (6.88
ms for 9706 rays), so the default budget of 1024 holds collision to about 0.75
ms; past it `skip` keeps every particle and refuses the rest of the sweeps, while
`destroy` settles at about 1080 particles of 10k. The contact storm refuses all
but 32 of its 131 contact effects a frame. Turbulence adds about 26 ns a
particle a step serially. Pausing the 1688 unseen vents of 2000 cuts their step
from 0.36 to 0.15 ms. Extraction is proportional to what is in view: with a
fifth of 100k sparse particles on screen it costs 0.32 ms.

**Through a link** (2026-12-12, three runs each of the build before particles
crossed links and the build after, interleaved; each run waited for a one-minute
load under 2.5 and was discarded if a compiler, profiler or other process past
80 % of a core ran during it; best of three, spread the range as a share of the
median). The links group simulates 0.034 ms at 10k and 0.173 ms at 50k with no
link, 0.033 and 0.173 ms with a link nothing reaches, and 0.283 and 1.42 ms
through the link, crossing 83 and 417 particles a frame with none refused.

*No link.* Instructions are the first measure, since they do not move with the
machine: `ParticleRuntime::Advance`, inclusive, under Callgrind, 210 updates
each, the build before against the build after: 4000 held emitters 1820.3 M
against 1777.6 M (-2.3 %), 250 vents unloading (destroy) 133.3 M against 129.9 M
(-2.6 %), 2000 vents mostly unseen and simulating 1073.4 M against 1046.1 M
(-2.5 %), the churn population of 100k 1583 M against 1563 M (-1.2 %). The step
has no residual in instructions: without the explicit fused multiply-add of a
particle's move (`ParticleScaledSum`) it is -1.5 % to -1.6 %, and the fusion
takes about 0.9 % more. Wall-clock across the 50 simulation scenarios has a
median difference of +0.2 % (-4.0 % to +8.8 %), most within the run-to-run
spread of 1 to 5 %; the largest are on effects with many instances each holding
few particles: churn 10k +6.1 % and 100k +8.8 % (spread under 2 %), 400 held emitters
+7.0 %, 4000 held +4.8 %, the detail runs +2.4 % to +4.6 %, 2000 vents unloading
+3.8 % to +4.5 %. Those are not the step's cycles: run alone, one scenario to a
process, pinned to the performance cores below a load of 2, alternating the
builds, the process's cycles are 1858 M against 1861 M for churn 100k (best of
five), 2396 M against 2400 M for 4000 held (best of three) and 854 M against 866 M
(+1.4 %) for the unseen vents (best of three, spread 4 %). Which of the suite's
runs before one shifts the other by that much, the heap's state going into it
among the candidates, is not established. Extraction is unchanged (median +0.0 %
over 122 scenarios). The link check in `Retires` runs only after every emitter of
an instance is empty, so an instance still holding particles pays nothing in it.

*One link far from the emitters.* `FindApertures` tests each world-space state
against the apertures while any link is active, and an instance it finds clear of
them steps the form with no link test, so the cost of a far link is that test
and nothing in the step. Against no link, 4000 held emitters simulate 0.513 ms
and 0.612 ms with a link far from them (+19 %), 400 simulate 0.0455 ms and
0.0547 ms (+20 %), and 2000 placed emitters in view 0.425 ms and 0.470 ms
(+11 %); in instructions of `Advance`, +18.6 % and +12.9 % for the first and the
last. Before an instance clear of the apertures stepped the form with no link
test, the same scenarios cost +70 % and +49 %. About 390 instructions an emitter
remain in `FindApertures`; a game with links pays them, one with none pays
nothing (`docs/deferred.md`, "The aperture test for emitters far from every
link").

**Each state's own way down** (2026-12-24, instructions of the whole benchmark program, extraction and set-up
included, profile preset, pinned to one core, the build before against the build after, where nobody's gravity is turned;
the count repeats to one part in a million). 4000 held emitters +0.83 %, 2000 vents in view +0.88 %, the same mostly
unseen and paused +1.38 %, or simulated +0.94 %, 2000 vents unloading +0.71 %, the churn population of 100k +0.50 %, sparse
100k +0.29 %, dense 100k +0.03 %, the links group +0.09 %, collision +0.18 %. It is paid by the emitter and the frame, about
100 instructions of an anchored one, and not by the particle. Where somebody's gravity is turned an anchored emitter's root is
looked up as well, about 180 instructions more.

## GPU simulation

Not built. The owner's ruling: GPU simulation thresholds are investigation
triggers, not automatic architectural decisions. This records where the CPU
runtime stands, when looking at the GPU becomes worthwhile, and what would have
to change.

**Measured CPU ceilings** (Benchmarks, below; one 13th-generation laptop part,
pinned to its six performance cores):

| Work | Serial | 4 threads | 12 threads |
|---|---|---|---|
| step, calm, per particle | about 3.7 ns | serial (nothing to move across) | — |
| step, wandering, per particle | about 30 ns | about 10 ns | about 6.5 ns |
| extraction, camera-facing quad | about 14 ns | about 3.7 ns | about 2.2 ns |
| extraction, quad facing its velocity | about 24 ns | about 6.4 ns | about 3.3 ns |
| extraction, ribbon joint | about 18 ns | about 4.7 ns | about 3.9 ns |
| extraction, mesh particle | about 42 ns | about 11.5 ns | about 6.4 ns |
| extraction, sorted quad (12.5k an emitter) | about 60 ns | about 16 ns | about 12 ns |
| collision | about 0.7 µs a ray, at most `particles.max_collision_rays` (0.7 ms) | frame thread only | — |
| upload | 32 bytes a record, one `memcpy` into the frame scratch | — | — |

So at the default limits (65536 particles, 65536 drawn) a calm population costs
about 0.25 ms to step and, past `kParallelRecords`, about 0.25 ms to extract on
four threads; a fully wandering one about 0.65 ms to step on four. The serial
part of the step (expiry and emission, about 0.3 ms a 100k) and the upload
(2 MiB at the drawn budget) are what does not scale with workers.

**When to investigate.** Any one of these, measured in a shipped scene on the
reference tier with `CpuScope::ParticleSimulate`, `ParticleExtract` and the
scratch's particle columns (Instrumentation, and `frame.trace.output`):

- particle CPU time (step plus extraction, workers included) past about 2 ms of
  a 60 Hz frame, after the level of detail and culling have done what they can.
  On the benchmark machine, with twelve threads, that is roughly 300k calm or
  230k wandering visible particles, four and three and a half times the default
  limits;
- content that needs `particles.capacity` or `render.particles.max_instances`
  past about 250k, where the upload (8 MiB a frame) outgrows the frame scratch's
  sizing and the drawn budget would have to grow with it;
- many emitters each wanting more than the per-emitter limit of 16384
  (`kMaxParticlesPerEmitter`) for one effect: dense volumetric smoke, sand or
  fluid-like sprays.

Below those the CPU runtime's determinism, collision and authoring model are
worth more than the headroom.

**What would have to change.**

- *Collision.* The GPU has no physics world. It would collide against the depth
  buffer (screen-space: only what is on screen, wrong behind occluders) or a
  baked signed-distance field per zone (a new cook product and streaming), not
  against `PhysicsQueries`. Moving bodies, characters, and the per-frame ray
  budget with its `out_of_rays` choice would not carry over as they are.
- *Contact effects.* A contact becomes known on the GPU; starting an effect from
  it needs an append buffer read back a frame or more later, bounded like the
  spawn queue, so contact effects would start late and the per-frame limit
  would be enforced on the GPU side.
- *Determinism.* The serial path is the reference today, and serial and parallel
  runs match byte for byte. GPU floating point (fused operations, transcendental
  precision, reduction order) differs across vendors and drivers, so tests would
  compare within tolerances, golden images would need a reference per device
  class, and anything that replays particle state would lose exactness.
- *Extraction.* It would disappear for GPU emitters: the record would be written
  by the simulation in place, the back-to-front sort would become a GPU sort,
  the drawn budgets and the level of detail's pausing would become counters and
  indirect draw arguments, and `ParticleRenderFrame` would carry buffers rather
  than records. The runtime's per-emitter bounds, which culling and the level of
  detail read on the CPU, would arrive a frame late or not at all.
- *Ribbons and storage.* Spawn-order storage relies on in-order expiry over a
  block chain; on the GPU that is a compaction (prefix sum) per ribbon per
  frame, and the block pool becomes GPU buffers with an allocator of their own.
- *Authoring.* Lifetime tables, turbulence and the seeded draws would need a
  shader copy kept identical to the CPU one (the facing tests already keep CPU
  copies of shader math), and Hoshi's preview would have to run the same path.

A hybrid keeps CPU emitters for everything that collides, plays contact
effects or must be exact, and offers a GPU emitter only to effects that need
none of those.

## Outstanding limitations

- A spawn request carries no tick: several requests from one frame's ticks all
  start at the frame's update, aged zero (`docs/deferred.md`).
- No prewarm: a placed emitter whose zone becomes visible again starts from
  time zero, so a steady vent builds up over its particles' lifetime; so does
  one coming back inside its far distance with a `far_rate` of 0
  (`docs/deferred.md`, "Prewarming a placed emitter").
- The level of detail sees from the presented camera and the cameras carried
  through the links it looks into, the views the renderer may draw. Should the
  active camera change between presentation update and extraction, an instance
  paused for the old view can draw frozen for one frame.
- An effect that authors `when_unseen: pause` spawns nothing along the path its
  moving anchor covers while paused. The placed default pauses only a still
  anchor, so it leaves no gap; its saving is lost for a level full of moving
  placed emitters, which simulate whenever they move.
- A ribbon emits by a rate or a per-metre emission, not both, and has no
  bursts: storage order is spawn order only while spawns come one at a time by
  one rule (Ribbons, above).
- Pausing is exact only in what it hides, not in time: a paused instance comes
  back behind by the time it was unseen, which a timed or one-shot placed effect
  shows.
- Far emission measures from the instance's origin, not its particles, and
  scales rate and per-metre emission but not bursts.
- An entity with no transform history (and no ancestor with one) is drawn at its
  tick pose and reports only the serial a relocation gives it, so a snap
  teleport of such an entity draws a trail across the jump. Moving entities
  carry history.
- A teleport on the authority reaches another machine through the replicated
  serial, but its interpolated pose sweeps across the gap after the serial has
  changed, so a mirror's trail still draws across it (`docs/deferred.md`, "A
  teleport drawn on the machines that mirror it"). A client's correction of its
  own predicted pawn, taken within a tick, is not a jump.
- A mirrored projectile that arrives on a frame that runs no tick is drawn, and
  emits, at its built pose for that frame until `ProjectileSystem::Present`
  runs; the meshes share the glitch since they obey the same fact.
- Distance emission assumes constant velocity between two placed poses: a
  curved path inside one frame is drawn as its chord.
- Transient, held and placed instances share one instance limit; there is no
  reserve per kind.
- A held instance's socket is looked up by name each frame it is placed.
- The `particle.effect` subtype is registered on every host, so on a dedicated
  host a placed emitter's effect reference (and a cue presentation's effect
  dependency) still loads the compiled effect and names its textures as
  dependencies. No runtime is created and nothing is simulated there; the
  loaded data is the cost. Not measured or exercised on a dedicated host here.
- `vfx.emit` refuses an effect that is not resident. Content that names an
  effect (a cue presentation, an ability) declares it as a dependency and loads
  it; a console `verb vfx.emit` line names an effect nothing may have loaded.
- An emitter turned over where it is turns the fall of what it had in the air, which a shot in the air does not do.
- The particle workspace's preview has no World, and falls by the default.
- A billboard whose centre has not crossed an aperture is cut by the aperture
  surface's depth, and drawn whole on the far side once it has: for one step
  half a sprite is missing at the plane.
- A particle that crosses a link is tested against the chord of its step, and
  split at the chord's crossing fraction: a curve through a non-upright link
  crosses at the chord's instant, not the arc's.
- An emitter's `max_particles` bounds its own state, not what has crossed a
  link, so an emitter firing through one may hold up to `max_particles` on each
  side.
- An emitter attached to a part of an entity that straddles an aperture reads
  its frame from the entity, not the carried part (Stage 8 of
  `docs/plans/spatial-portals/`).
- Only wandering particles move across workers, and only past
  `kParallelWanderers`: a colliding emitter's step and every emitter's expiry
  and emission run on the frame thread (`docs/deferred.md`, "Colliding particles
  across workers").
- An emitter's bounds include particles that expire in the same step, for that
  frame.
- Collision sweeps the chord of each step's arc with a ray reaching a particle's
  radius past it: exact against a plane met along the ray, but an edge or corner
  passed within the radius is overlapped, an arc that grazes a surface between
  its ends misses it, and a resting particle that shrinks keeps its rest height
  (`docs/deferred.md`, "Particles with a size when they collide: grazing
  contacts, edges and size changes").
- A colliding particle comes to rest rather than sliding, and the rest test adds
  one step's acceleration, so at a low frame rate a bounce settles a little
  sooner. A resting particle does not notice its surface moving or going.
- A contact effect starts one frame after its contact, aged zero, and every
  contact of a particle its chance chose plays it; a particle's death plays
  nothing (`docs/deferred.md`, "A particle effect when a particle dies").
- With more colliding emitters than rays, each fair share is zero and the
  emitters stepped first are served first.
- The wind is the play zone's, horizontal and steady: every particle feels it,
  wherever it is, and there are no gusts. Hoshi's preview has no wind, plays no
  contact effects and shows no contact marks (`docs/deferred.md`, "Contact
  effects in Hoshi's preview").
- Collision runs on the frame thread, and its cost grows with the rays it casts,
  up to the budget.
- Curves are baked to 32 samples; a key between samples is smoothed within one
  sample spacing (1/31 of life). The bake is `BakeParticleLifetimeTable`
  (`particles/ParticleLifetimeTable.h`), which the compiler and every editor view
  of a curve share.
