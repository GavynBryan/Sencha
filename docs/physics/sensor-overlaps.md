# Sensor overlap observations

`RegisterPhysics` installs `SensorOverlapSystem` after
`CharacterControllerSystem` in the physics phase. It publishes the completed
sample in the World's `SensorOverlaps` resource. It never invokes gameplay
callbacks. Fixed logic can consume that sample on the following tick, before
movement composition and physics. Consumers must check authority, entity
liveness and domain participation again before executing gameplay.
`SensorEventSystem` (`logic/SensorEventSystem.h`) is the engine's consumer: on
the following tick it announces `sensor.enter`, `sensor.stay` and `sensor.exit`
at each volume, on every machine from what its own physics saw. What answers
them decides whether it may (`docs/gameplay/responses.md`).

The physics scene retains the non-static, non-sensor body candidates. The
character mover pool retains `CharacterVirtual` candidates, which have no body
in the broadphase. Both query Jolt's narrow phase against the Trigger object
layer using their existing backend shapes. No primitive shape is rebuilt per
sample, and no sensor-by-character Cartesian scan is performed. Sensors must
be created with `IsTrigger` and the Trigger collision layer; the ECS binding
derives both from `Collider.IsTrigger`.

Each sample collects endpoint overlaps and linear shape casts from the last
sampled position. Endpoint occupancy wins over a cast hit. The resulting pairs
are deduplicated and ordered by complete sensor `EntityId`, then complete
activator `EntityId`, including generations. Occupied pairs produce Enter on
their first sample, then Stay on every subsequent physics sample. A departed
pair produces Exit. A cast through a volume with neither endpoint occupied
produces Enter followed by Exit in the same sample. These are physics facts;
gameplay consumers own stay cadence, eligibility and cooldown.

New bodies and characters sample initial occupancy. Character teleports and
reconciliation through `SetPosition` reset sweep history: skipped space is not
traversed, while the next sample reports destination occupancy. Static ECS
sensors follow their authored transform through the existing rigid-body
bridge. `PhysicsStepSystem` propagates simulation transforms before syncing
bodies, so current-tick local and parent edits reach the sensor pose.
Relocation therefore produces the endpoint Enter/Exit transitions of
the new pose. A moving sensor is not swept through stationary activators.

## What a sensor senses at all

`SensorFilter`, beside the sensor's collider, names two gameplay tags, and either may be
left out. A tag names itself and every tag beneath it.

| Field | What the sensor senses |
|---|---|
| `only` | what carries this tag; none, everything |
| `except` | not what carries this tag, even if `only` names it |

```json
"SensorFilter": { "only": "side", "except": "side.friend" }
```

What the filter keeps out is not inside for any reader of `SensorOverlaps`: it gets no
event, and `trigger.interact` does not find the sensor. Keep a filter off a fluid volume,
which the cook warns of: a body it keeps out does not float, but swimming, the camera and
ripples ask where a point is (`QueryFluidAt`), not who is inside, and pay it no heed. The
entity's own tags are asked, and an entity without a `GameplayTagContainer` carries none.
They are asked at each sample, so an occupant that gains or loses a tag while inside exits
or enters at the next one. A filter naming a tag the content does not declare refuses the
scene, and the cook warns of a filter on something that is no sensor.

**Filter or condition.** A counter or a door that acts on both Enter and Exit wants a
filter. A condition on the Exit about its activator is asked when it leaves, and one that
was destroyed or did not come back carries nothing then: it is counted up and never down.
With a filter whoever entered also exits, so the bindings need no condition. A condition
suits one volume that does different things for different occupants on Enter.

**Filter or collision channel.** A channel (`docs/physics/collision-channels.md`) says what
a body can touch at all, is fixed when the body is built, and is for physical kinds. A tag
is what an entity is or is going through now, and can change.

A save keeps who was inside. Load one from before a filter was added, and whoever the filter
now keeps out exits, so a counter whose conditions the filter replaced goes down once for
someone it never counted.

## Asking who is inside

An event says that something crossed. `sensor.occupants` says how many are inside now, with a
tag or without (`physics/SensorQueries.h`), so a logic graph that starts to listen while the
player already stands in the volume is not left waiting for an Enter that came before.

It answers from the last sample, the one whose events fixed logic hears this tick. It is not
known yet, which is neither yes nor no in a condition, while the volume has no body, as before
its first sample or while its zone sleeps, while an occupant from a save is awaited, and while
one that was inside when its zone slept has not been sampled again. An entity with no trigger
collider has no answer.

## What left while nothing was checking

A sensor that reported something inside reports Exit when that is no longer so, however
it left. A counter that goes up on Enter and down on Exit, or a door a body holds open,
does not get stuck. `SensorOverlaps` keeps what fixed logic takes to be inside (`Heard`):
each sample is heard on the next tick, so that is the sample before the published one.

| What happened | What the sensor publishes |
|---|---|
| The occupant was destroyed, or lost its body or mover | Exit |
| The occupant's own zone unloaded, and nothing is loading | Exit, and Enter when it returns |
| The occupant was relocated, as through a portal | Exit where it left, Enter where it arrived; Stay if both moved together |
| The sensor's or the occupant's zone sleeps | nothing until both are sampled again, then Stay or Exit |
| The occupant's tags stopped matching the sensor's filter | Exit, and Enter when they match again |
| The sensor lost its collider or body | nothing until it senses again, then Stay or Exit |
| The sensor was destroyed | nothing; its pairs are forgotten |

The activator of an Exit can be an entity that is dead, or none after a load that did not
bring it back. A command aimed at the activator is refused then; one aimed elsewhere runs.
A condition about the activator is not met then, so a volume that counts only some
occupants says which with a `SensorFilter`, above.

## While a zone sleeps

A zone nobody is near stays loaded without physics until its linger runs out
(`StreamingLingerSeconds`), and then detaches or wakes. `SensorOverlaps::SuspendIf` keeps
each heard pair of a sleeping zone as a seed, and drops the zone's published occurrences.
A pair whose Enter was in that last sample was not heard, so it enters when the zone
wakes. One whose Exit was in it was heard as inside, so it exits then.

Once a sample can tell whether a seed's pair still holds, `ResumeIf` puts it back among
the occupied pairs, and the sample publishes Stay or Exit for it as for any other.

## Across a load

What is inside a sensor is saved with its zone, so a load does not report
Enter for what was already inside: three crates on three counting plates read
three after a load, and a poison cloud does not apply itself again to whoever
stands in it. In a game that keeps level state (`docs/gameplay/saves.md`), the
zone's capture writes its `occupied` list: each heard pair, seed and awaited seed whose
sensor is one of the zone's identified entities, as the two ids. The body has an id from
its assignment, so a player saved standing on a plate counts. An occupant that is dead or
has no id is written as 0, since nothing would bring it back, and exits after the load.

When the zone imports, its list is handed to `SensorOverlaps::Await` as `SensorSeed`s.
One waits there until both ends are alive and then becomes an entity seed (`Seed`), which
waits while its zone is not yet in the frame's physics. An occupant whose zone unloads
while the sensor's stays is awaited the same way, by the two ids.

An awaited occupant may still be coming while a level change is under way (the body lands
frames after the zone), while a zone is loading, or while what a zone gained is being
spawned. Once none of these holds, one that is not there has left:
`LoadedLevel::SettleMissingOccupants` has `SeedOccupantsThatLeft`
(`zone/ZoneStateMemory.h`) give its sensor a seed with no activator, which the next sample
exits. So a body that a save brings back on its plate publishes Stay, one that comes back
at an arrival point away from it publishes Exit, and an occupant whose zone is not wanted
yet publishes Exit, and Enter when it comes. Every awaited seed is dropped when a level
unloads.

Seeds share the sample's bound: past the capacity `Await` and `SuspendIf` refuse
a seed and count it (`RefusedSeedCount`), and `ResponsesSystem` warns. A refused pair is
forgotten: it enters again if it is still inside, and its Exit is lost if it is not.

The sample is owner-thread only. Jolt's current simulation is single-threaded;
this mechanism adds no workers or contact-listener threading. Sorting removes
backend enumeration order from the published result. The casts use the final
orientation and the straight displacement between samples. They cover fast
linear crossings, including characters; they do not reconstruct rotating,
sliding, stair-stepping or multiple-substep trajectories. This remains a limit
of the observation implementation, not a continuous-path guarantee.

## Bounds and cost

The default capacity is 4,096 observations. Consecutive identical hits are
coalesced during collection; other duplicate subshape/cast hits count toward
capacity until the commit deduplicates them. `Capacity()` reports that
observation bound. A `SensorFilter` is asked afterwards, so what it keeps out counts
toward capacity too. Collection allocates no storage after construction. Pair
and occurrence buffers are reserved at construction. Resumed seeds can double the
active pairs, so the published transitions are bounded by four times capacity.

Overflow rejects the entire sample, publishes no transitions and preserves the
previous occupancy. `OverflowCount()` increments once for that rejected sample.
This avoids false Exit events from a partial query. Consumers must expose this
counter in their diagnostics; overflow can lose a transient crossing and is
never evidence that a volume was empty. A subsequent complete sample resumes
comparison with the last complete one.

For H admitted hits and P prior pairs, pair tracking costs
O(H log H + P), with O(capacity) retained storage. Sampling visits A retained
non-static body candidates and C character movers, including sleeping and
stationary ones. When sensors exist, spatial work is one overlap query per
candidate plus a cast when it moved, with broadphase enumeration and narrow-phase
costs owned by Jolt. Queries use the existing NonMoving broadphase bucket (all
Trigger-layer bodies map there) and the Trigger object-layer filter. Collector
`OnBody` copies identity while Jolt already holds its body lock, without a second
lock per hit. ECS liveness/domain validation costs O(H + P); admitted hit storage
and publications remain bounded. There is no second spatial index.

A scene-owned sensor count is maintained only when bodies are created or removed.
With zero sensors, body/character sweep origins still advance but no overlap or
cast queries are issued, and the static sensor-pose query is skipped. This is
O(A + C) pose sampling, not an O(1) whole-system promise. It avoids stale sweeps
when a sensor appears later, without an activation tracker. `QueryCounts()` on
`SensorOverlaps` reports actual overlap/cast calls for the sample, including an
overflowed sample; `Begin()` resets these counters. Sleeping bodies continue to
query: a sensor can relocate over them without moving or waking them.

The tracking microbenchmark is reproducible from the repository root:

```sh
c++ -std=c++23 -O2 -Iengine/include scripts/bench_sensor_overlaps.cpp engine/src/physics/SensorOverlaps.cpp -o /tmp/sencha_sensor_bench
/tmp/sencha_sensor_bench
```

On the implementation workstation, 200 reverse-order samples averaged about
1.5 microseconds for 100 pairs, 17 for 1,000 and 57 for 4,096. The initial
sorted-insertion implementation measured about 3.1, 88 and 1,865 microseconds
respectively. This measures tracking only, not physics queries or a game tick.
Allocation regressions cover the reserved tracker and warmed cached body/character
shape queries in `SensorOverlapAllocation`. Full-system measurements and review
dispositions are in [sensor-overlap-review.md](sensor-overlap-review.md).

## Movement and relocation contract

`PhysicsWorld::SetBodyTransform` retains its continuous-movement meaning, as does
`MoveKinematicBody`, which the kinematic binding uses: observation still sweeps
between samples, including fast crossings. `TeleportBody` sets the pose and
resets only that body's retained sweep origin to the destination. It preserves a
dynamic body's linear/angular velocity (a kinematic body stops) and active pair
state, so occupancy compares the old sample with the destination and
publishes normal endpoint Enter/Stay/Exit. Physical movement after a teleport
still sweeps from the relocated pose. `DrivenPoseTarget::Teleported` uses that
same operation before the step integrates the supplied target velocity.

No distance threshold classifies a relocation. A caller that applies a
correction or teleport must use `TeleportBody`, rather than continuous
`SetBodyTransform`. For an ECS-driven kinematic body, the authored pose must
also agree with the destination before the next kinematic push. There is no
rigid-body network reconciliation path in this branch: `RigidBody` is not a
replicated component. Pawn reconciliation uses
`CharacterMoverPool::RestorePosition`; partition clamps and explicit character
teleports use `SetPosition`. Both reset character sweep history, while only the
latter requests a presentation snap. Correction displacement is never a cast;
subsequent replay/movement is still observed. These local observations do not
confer gameplay authority.

The last discontinuous relocation establishes the sweep origin for the next
sample. Earlier movements within that unsampled interval are not replayed;
intermediate destinations do not publish occupancy. This matches the existing
character endpoint contract. Moving sensors retain endpoint-only semantics.
Relocation resets history with a linear lookup of the retained body candidates;
ordinary sampling does not perform that lookup. `ObserveBodySensors` is private:
callers cannot inject an arbitrary origin that bypasses the relocation contract.

## Integration boundary and transform ownership

`PhysicsWorld` is the engine facade around the Jolt backend, not a standalone
Jolt library. It already carries entity identity in body user data and character
support results. Sensor queries unpack that same complete identity into plain
observations; they never visit ECS storage. `SensorOverlapSystem` owns ECS
liveness/domain validation and the World owns retained pair state. Gameplay sees
no Jolt types and physics executes no gameplay callbacks. An additional adapter
would move the same packing and collection work without removing a dependency
on ECS traversal, because no such traversal exists in the query code.

The pre-physics propagation in `PhysicsStepSystem` resolves current fixed-logic
local/parent writes before binding bodies. The existing post-physics propagation
in `EngineFramePhases` resolves poses written back by bodies and characters for
post-fixed consumers/history; presentation has its own domain. These are distinct
input/output boundaries, not interchangeable passes. Keeping the input pass at
the physics boundary also covers standalone schedules. Propagation is shared
engine machinery, not a sensor-specific hierarchy walk. Its query objects now
live in World resources and retain their archetype caches across sweeps; the
additional input pass does not add repeated query-construction allocations. A static child sensor
uses its parent's pose at that boundary; a parent's *subsequent* motion during
physics is visible at the next input boundary, not swept during this tick.

A collider's primitive sits at `CollisionShape::Center`, turned by
`Orientation`, in its body's frame; a sensor drawn off its entity's origin
keeps that entity's transform. Colliders persist in scenes (`collider`), which
is how a cooked trigger volume carries its sensor.

A static sensor follows the authored world pose. Kinematic bodies (including
sensors) follow the existing kinematic push contract. Dynamic bodies (including
sensors) own their simulated pose and write it back; authored pose writes must
not override them. Collider configuration is creation-time state, not a live
mutation API: editing `Collider.IsTrigger`, shape, mesh, or body motion does not
reconfigure a resident backend body. A fresh simulation binds the configuration supplied by its ECS
components. Generic runtime collider reconciliation is recorded in
`docs/deferred.md`; trigger-specific recreation would duplicate that owner.
