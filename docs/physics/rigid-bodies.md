# Rigid bodies

An entity with a `Collider` is static world geometry. `RigidBody`
(`physics/components/RigidBody.h`, scene key `RigidBody`) gives its collider a
body that moves:

| Field | Meaning |
|---|---|
| `motion` | `static`, `kinematic` (moved by setting its transform, at the velocity that covers the move; pushes what is dynamic and ignores it) or `dynamic` (falls, collides, is pushed) |
| `mass` | kilograms; zero or less takes the mass from the shape |
| `gravity_scale` | how much of the world's gravity a dynamic body falls with |
| `linear_damping`, `angular_damping` | the fraction of velocity and spin lost each second |
| `linear_velocity`, `angular_velocity` | metres and radians per second in world space; what a dynamic body starts with |
| `asleep` | a dynamic body that does not move until something touches it |
| `motion_quality` | `discrete` (the default) or `swept`; see "Motion quality" |

Every field has a default, so a level authors only what it changes:
`"RigidBody": {"motion": "dynamic"}` is a crate that falls. Kyusu offers the
choice as the collider section's Motion row: anything but Static adds the
component, Static removes it, and the component's own section shows the rest.

`Collider` carries the surface, since a static collider has one too:
`friction` (default 0.2) and `restitution`, shown as Bounce (default 0). See
"Surfaces".

## Crossing the level's seams

A level's cooked collision is a triangle mesh per cook cell, of what collides
rather than what is drawn: a brush may collide as its box, its hull, or not at
all, or collide unseen (`docs/editor/level-design.md`, "Cleanup and
collision"). Everything a zone loads is joined into one static body
(`LoadZoneCollision`). Dynamic bodies
are created with the backend's internal edge removal, which works within one
body: a ball rolls over the flush seam of two brushes, and of two cells, as it
does over one slab. The bake gives corners at the same position one vertex and
moves none.

A lip is still a lip: brushes about 0.15 mm or more out of line bump what rolls
over them, and so does the seam between two zones, which are two bodies.

## The component is the round-trip state

`RigidBodyBinding` creates a body from the component, so the velocities and
`asleep` a level authors are what the body starts with: a prop that starts
moving, a stack that starts settled. After every step it pulls each awake
dynamic body's pose, velocities and sleep back into `LocalTransform` and
`RigidBody`, and it captures the same when a body is removed for a zone that
leaves physics. A body built again from the component therefore carries on
where it was. Damping, motion quality, friction and restitution are read when
the body is created; gravity scale is pushed every step, so a run-time edit
acts on the next tick.

- **Sleep.** A body the backend puts to sleep has its last pose, zero
  velocities and `asleep` pulled once; while it sleeps the pull leaves its
  row alone, so a room of settled props writes nothing per step. A body
  created from a component that says `asleep` is created asleep
  (`BodyDesc::StartAsleep`) and at rest, so loading a room of sleeping props
  wakes none. A touch wakes it, and the next pull clears `asleep`. When a
  zone leaves physics, every leaving body's state is captured before any is
  removed: removing a floor wakes what rests on it, and a crate captured
  after its floor went would be saved awake.
- **Under a parent.** The backend holds world poses. The pull writes a
  parented body's pose relative to its parent's `WorldTransform`, so its
  `LocalTransform` composes to where the body is, as every other child's does.
- Kinematic and static bodies are pushed from the entity's world transform and
  never pulled ("Kinematic bodies" below).

## Kinematic bodies

Game code moves a kinematic body by writing its entity's transform during fixed
logic. Each tick `RigidBodyBinding::SyncToPhysics` hands the body that pose with
the tick's length (`PhysicsWorld::MoveKinematicBody`), and the step moves it
there at the velocity that covers the distance: a body that went 0.1 m in a
sixtieth of a second moves at 6 m/s through the step and ends it on the pose.
Its spin comes from the turn the same way. That velocity is the body's until
the next push, so what touches it after the step reads it: a character standing
on the body takes the velocity of the point it stands on as its ground velocity
and is carried at the body's speed, round a turntable as well as along a line
(`KinematicPlatformCarry` in `test/physics/`). A turntable carries a rider's
position, not its facing. A body held still has no velocity.

Some poses are not moved to, and a body put on one is set there with no
velocity, so it neither sweeps the world between nor flings what it meets:

- **A new body** is created on its entity's pose, so its first push covers no
  distance.
- **A placement or a relocation through a link** (`PlaceEntity`,
  `RelocateEntity`) teleports the body through its mirror rule
  (`PhysicsRelocation.cpp`); `PhysicsWorld::TeleportBody` stops a kinematic body
  and leaves a dynamic one its velocity.
- **A snap.** An entity whose `WorldTransformHistory` is snapping this tick
  (`RequestTransformHistorySnap`, as a replicated snap or a spawn asks) is
  teleported rather than moved.

Any other transform write is motion, however far it goes. Move a kinematic body
somewhere discontinuously through `PlaceEntity` or `RelocateEntity`, never by
writing its transform alone.

`RigidBody`'s velocity fields are what a dynamic body starts with. A kinematic
body's velocity belongs to the backend and is derived from its transform; the
component's fields are neither read for it nor written from it.

## Impulses and mass

`PhysicsWorld::ApplyImpulse` changes a body's velocity by the impulse over its
mass at once, before the next step; `ApplyImpulseAt` takes a world point and also
spins the body by the impulse's moment about its centre of mass;
`ApplyAngularImpulse` spins it alone. Each wakes a dynamic body and does
nothing to a static or kinematic one, whose motion is not the solver's.

`GetMassProperties` reports what an impulse meets: the mass and its inverse,
the centre of mass in world space, and the inverse inertia tensor in world
space at the body's current pose (`Mat3d`, row-major). A shape off its body's
origin moves the centre of mass with it, so a body's position and its centre
of mass differ. A static or kinematic body reports zero mass, inverse mass and
inverse inertia, the inverse values an impulse calculation needs for a body
that does not move; its centre of mass is still reported.

## Motion quality

A `discrete` body is tested where each step leaves it: a body small and fast
enough to cross a wall within one step passes through it. A `swept` body is
cast along its step and stopped at the first thing in its path, for a
projectile-sized prop or anything thrown hard. It costs a cast per step for
each such body moving more than a fraction of its own size, so it is not the
default. Only a dynamic body that is not a sensor is swept; the backend cannot
stop a kinematic one, and a static body has no motion quality to set.
`BodyDesc::MotionQuality` sets it at creation and
`PhysicsWorld::SetMotionQuality` at any time outside the step.

## Surfaces

Every body has a friction and a restitution (`BodyDesc::Friction`,
`BodyDesc::Restitution`, and `SetFriction`, `SetRestitution` on a live body).
Their defaults, 0.2 and 0 (`kDefaultBodyFriction`, `kDefaultBodyRestitution`),
are Jolt's own. The binding takes them from the collider, so the level's static
collision, whose colliders author nothing, has the defaults.

A contact combines the two bodies' values with the backend's default rule,
which Sencha does not change: friction is the square root of the product of
the two, and restitution is the larger of the two. So a surface of friction 0
makes every contact with it frictionless, and one bouncy body bounces off a
dead floor. A negative friction counts as 0. Restitution has no effect below an impact speed of 1 m/s, which
keeps resting contacts from jittering.

## Saves

`RigidBody` is `Saved` (`docs/gameplay/saves.md`, "What a save holds of an
entity"): a level entity's patch keeps how its body differs from what the
level authored, its velocities and sleep included. A body code adds at its
defaults writes nothing. A dynamic body also holds its entity's placement, so
the patch keeps where it went (`docs/gameplay/saves.md`, "Placement"); a
kinematic body's transform is derived from whatever moves it and is not kept.

## Determinism

Jolt is built with `CROSS_PLATFORM_DETERMINISTIC` (`engine/CMakeLists.txt`): the
body step gives bit-identical results for identical inputs on every supported
platform, compiler and build configuration. The claim covers the step, not the
game; movement, abilities and other game code have floating-point maths of their
own. Inputs must reach the step in the same order and with the same bits, so code
that feeds it never iterates an unordered container and, inside
`engine/src/physics/`, uses Jolt's trigonometry rather than the C library's.

Every instruction-set option is set, so no machine or compiler picks its own: SSE4.1,
SSE4.2, AVX, AVX2, LZCNT, TZCNT and F16C on, the floor Jolt's defaults already
required of every machine that ran Sencha; AVX-512 off, since most desktop CPUs lack
it; FMADD off, since a fused multiply-add rounds once where a multiply and an add
round twice. Jolt's results match across x86 instruction sets and ARM, so the set
trades only hardware reach against speed. The engine is also built with
`-ffp-contract=off`, so the compiler never fuses its own maths that feeds the step.

`PhysicsWorld.TraceHashIsStable` runs a scripted scene for 600 ticks and hashes
every body's pose and velocities by their exact bits against one constant for every
platform. Measured with `scripts/bench_sensors.sh` (profile preset, GCC 15, Core
i7-13620H, one pinned CPU), the switch costs nothing measurable here: the summed
`physics_and_sync_median` of all 26 cases went from 20.00 ms to 19.83 ms, and 2,048
moving bodies from 0.669 ms to 0.668 ms a tick. GCC already built Jolt without
contraction, so only Jolt's explicit fused instructions went. Jolt puts the cost at
about 8%, most of it MSVC leaving `/fp:fast`; the Windows cost is not yet measured.
