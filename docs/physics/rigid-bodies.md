# Rigid bodies

An entity with a `Collider` is static world geometry. `RigidBody`
(`physics/components/RigidBody.h`, scene key `RigidBody`) gives its collider a
body that moves:

| Field | Meaning |
|---|---|
| `motion` | `static`, `kinematic` (moved by setting its transform, at the velocity that covers the move; pushes what is dynamic and ignores it) or `dynamic` (falls, collides, is pushed) |
| `mass` | kilograms; zero or less takes the mass from the shape |
| `center_of_mass_offset` | metres from the collider's centre to where a dynamic body balances; see "Centre of mass" |
| `gravity_scale` | how much of the world's gravity a dynamic body falls with ("The world's gravity"), along its own up ("A body's own gravity") |
| `linear_damping`, `angular_damping` | the fraction of velocity and spin lost each second |
| `linear_velocity`, `angular_velocity` | metres and radians per second in world space; what a dynamic body starts with |
| `asleep` | a dynamic body that does not move until something touches it |
| `motion_quality` | `swept` (the default) or `discrete`; see "Motion quality" |
| `max_speed` | metres per second, shown as Speed limit: the fastest a dynamic body goes, whatever threw it or however far it falls. The whole speed is held, so its direction is kept. 500 by default, which is the backend's own limit; a negative value is zero. An edit makes the body again ("Editing a live body") |
| `buoyancy` | how a dynamic body behaves in fluid: above 1 it floats, below 1 it sinks, 0.8 by default (`docs/physics/fluid-volumes.md`, "What it does to a body") |
| `simulated_by` | who moves a dynamic body when several play: `server` (the default), and every player sees it in the same place, or `each_machine`; see "Debris" |

Every field has a default, so a level authors only what it changes:
`"RigidBody": {"motion": "dynamic"}` is a crate that falls. Kyusu offers the
choice as the collider section's Motion row: anything but Static adds the
component, Static removes it, and the component's own section shows the rest.

`Collider` carries how it grips and bounces, since a static collider does too:
`friction` (default 0.2) and `restitution`, shown as Bounce (default 0). See
"Surfaces". Its `surface` names what it is made of ("What it is made of"). Its `profile` says what it collides with (`docs/physics/collision-channels.md`).

## Crossing the level's seams

A zone's cooked collision is one triangle mesh, of what collides rather than what
is drawn: a brush may collide as its box, its hull, or not at all, or collide
unseen (`docs/editor/level-design.md`, "Cleanup and collision"). It is one static
body (`AttachZoneCollision`), and its shape goes when its zone does. The `.scol` it is
cooked to is read only by the version of Jolt that wrote it, so moving to another
means recooking levels, which the cook sees for itself (`docs/assets/pipeline.md`, "The
cooked scene"). A body crosses the flush seam of two brushes as it
does one slab.

That works because a body resting on one triangle also finds the hidden edge of
the next, and the backend knows which edges are hidden only within one mesh: those
two triangles share and that lie flat or bend inward. At such an edge it pushes
along the triangle's face. So the cook keeps shared corners shared: it bakes from
the brushes' own positions, moves them all by one offset, gives corners at the same
position one vertex, and cleans away the buried face between two flush brushes,
whose third triangle would make the edge a real one.

A body that rolls needs one thing more. Its spin presses on the contact ahead of
it, so even a flat push there lifts it, 3 cm for a 15 cm ball at 4 m/s. Balls and
capsules therefore take the backend's `mEnhancedInternalEdgeRemoval`, which drops
the contact. Nothing else does: it also drops an inner corner's second wall for a
body that meets the corner at its very edge. A box does that. A round body meets
the wall about its own radius away from the corner.

Seams that are still felt: brushes about 0.15 mm or more out of line, a floor made
of brushes from different cleanup groups or with Cleanup None, a bend outward of
more than 5 degrees, and the seam between two zones, which are two bodies.

## The world's gravity

A World has one gravity, and everything that falls asks it: rigid bodies,
characters, replayed ticks, projectiles and particles. The World resource
`WorldGravity` (`world/WorldGravity.h`) holds its strength in metres per second
squared, and a World without the resource has the default, so a test, a tool or a
preview that installs nothing falls as a game does.

`WorldGravityOf(world)` answers a `Gravity`: the up direction, the strength, and the
acceleration made from the two. Up is a field of its own because a world at zero
strength still has one, which a character floating in it steers by. A loop asks
once, before it starts. Content never states an acceleration: `gravity_scale` on a
body, a movement profile or a projectile, and `gravity` on an emitter, are
multiples of what the World answers.

The default strength is written in that header and nowhere else in engine, editor,
template or host code (`gravity_single_owner`, `cmake/CheckGravityOwner.cmake`).

**The physics world is told.** `PhysicsStepSystem` gives the answer to
`PhysicsWorld::SetGravity` before each step. The backend keeps the one copy there
is, and nothing reads it back. An acceleration that differs wakes every sleeping
body, one a level authored asleep included, since a crate at rest under one gravity
may not be under another. That costs one pass over the bodies; the same acceleration
does nothing. The step sets it before it creates bodies, so a level whose world
has its own strength still starts with what it authored asleep asleep.
`PhysicsWorldConfig::Gravity` is what a physics world falls with until it is told,
for one used with no World.

No level authors a strength yet (`docs/deferred.md`, "A level's own gravity
strength").

### An entity's own gravity

`GravityFrame` (`world/GravityFrame.h`) is the one record of which way is down for an
entity. It holds a rotation: applied to world up, it gives the entity's up. Every character has
one, owed by `CharacterMovement`. What a character launches, carries, drops or spawns, and a body that a link turns, is given
one when its up is not the World's. A direction
alone would not do, since a turn about up needs a zero and a direction has none on the ceiling
(`docs/plans/spatial-portals/08-orientation-and-gravity.md`, section 2.1).

A character stands, falls, walks, looks, aims and is drawn by it, on a wall as on the floor
(`docs/gameplay/movement.md`, "Standing along one's own up"). A projectile falls the way whoever launched it does
(`docs/gameplay/projectiles.md`, "Which way it falls"), and particles fall the way what gives them off does
(`docs/particles/runtime.md`, "Which way they fall"). A rigid body falls by its root's ("A body's own gravity").
What a character carries is held about its up and falls its way from then on (`docs/gameplay/carrying.md`, "Whose gravity"),
and so does what it drops from its inventory and what is spawned at it. Whoever sits in a vehicle is given the vehicle's
(`docs/gameplay/seats.md`, "Whose gravity").

- **Which to ask.** `WorldGravityOf(world)` for something with no way down of its own, such as water
  or a room. `GravityOf(world, entity)` for anything that falls or stands, and `UpOf(world, entity)` where only
  the up is wanted. `GravityIn(theWorlds, frame)`
  answers the same in a loop that already holds the world's gravity and reads the column. An entity with
  no frame, or whose frame keeps world up, is answered with `WorldGravityOf(world)` bit for bit.
- **Is it the world's.** `FallsAsTheWorldDoes` is the one answer. It asks only about up, since someone
  back on the floor may carry a turn about it.
- **One writer.** `SetGravityFrame(world, entity, rotation, cause)` makes every value. It refuses an entity with
  no frame, and a rotation that is not finite or that a float cannot measure: a length under 1e-19, zero
  included, or over 1e19. Four other paths pass on what it made: `InheritGravityFrame`, to what a character launches, takes
  up or drops;
  replication, on another machine; a prediction's correction, on another tick; and loading, which stores what a scene or
  a save says as `SetGravityFrame` would and fails on a rotation it would refuse.
- **Who is given one.** What a character launches, takes up or drops is given a copy of its frame then
  (`InheritGravityFrame`; a scene spawned at it, in the patch it is built with: `SetSpawnedRootGravity`), turned by any
  link it starts past, and what a
  link that carries gravity turns is given one to turn (`EnsureGravityFrameForTilt`). Neither gives one to something that
  falls as the World does, so where nobody's gravity is turned only characters have one. Both change the archetype.
- **Measured in it.** A look, a wish and the way a body faces are in the entity's own axes, where its up is +Y.
  `FrameToWorld` takes a direction or a rotation out of them and `WorldToFrame` puts one in. `TurnInFrame` says how
  a turn of the world, as a link's is, turns what is measured there. `StandingRotation` is the rotation of a body
  that stands along its up and faces a yaw, and `StandingYaw` reads that yaw back. A frame that is the identity gives
  back the same bits from each. One turned only about up is applied like any other.
- **Through a link.** A link that carries gravity turns the frame by its mapping (`CarriedGravityFrame`,
  `docs/zone/links.md`, "Carrying gravity"). It turns the body too, and a look and a wish need no turning.
- **The body goes with it.** `SetGravityFrame` leaves the body as it lies, and its caller must turn the body itself.
  Call `SetGravityAndTurnBody`, which turns it too, unless something else already does
  (`docs/gameplay/movement.md`, "Which way a body is turned").
- **Who turned it.** The cause names what did it, the entity behind it and the tick. The last one is kept
  with the up before for each living entity ever turned (`LastGravityFrameChange`). It is for looking at:
  this machine's own, never saved, sent or read by the simulation, and absent where nothing is turned. A link
  is named `link`, with its entity.
- **What the source check sees.** `gravity_frame_single_writer` (`cmake/CheckGravityFrameWriter.cmake`)
  fails when a source outside those paths names `GravityFrame` in a World call or a `Write<>` that can
  change it, or as a reference or pointer that is not const. It reads text, so it refuses a `TryGet` that
  only reads, and it does not see an alias, or a component reached by id or as bytes, which is how a
  correction writes it.
- **What the wire can bring.** The decoder refuses a snapshot holding a float that is not finite, in this
  or any component (`docs/plans/networking.md`, section 10.4). A finite rotation that is no unit one can
  still come from a hostile authority, as it can in a pose. `GravityOf` answers an up of length one for
  any of them, and the world's for zero. Code that rotates by a frame calls `UnitRotationOf(frame)` and never
  reads `Rotation`: a hostile authority can send one that is not unit length.
- **From the console.** `query entity.gravity target=@me` prints which way is down, how hard it pulls,
  whether that way is the world's, and who last turned it: `{(0, -1, 0), 9.81, true, (none)}`.
  `verb entity.gravity.set target=@me up=1,0,0` turns it, the body with it, and `up=0,1,0` sets it back. The new frame is
  the shortest turn from world up, so the same up always gives the same frame. `gravity.debug.draw`
  draws a line up from each entity whose gravity is not the World's.

It is 16 bytes on whatever has one. It is saved, authorable, predicted by the machine that
drives the character, and sent at full precision once it is not the identity (`docs/plans/networking.md`, section 7.5).

### A body's own gravity

A dynamic body falls along the up of its `GravityFrame`, by its `gravity_scale` of the World's strength. Only a root carries
a frame, so a body on a child falls as its root does (`GravityFrameOfRoot`). In play: a crate pushed in at a doorway that
carries gravity falls to the wall behind it.

`RigidBodyBinding` compares the up before each step with everything else a body was made from, and gives the others of a
group ("Body groups") their entity's. Another up is set on the
living body and wakes it, and a turn about the same up does neither. A body made again, by an edit, a zone that comes back
or a load, takes it from its entity as it takes everything.

**In the backend.** `PhysicsWorld::SetBodyGravity` gives a body its scale and its up together. The backend pulls every body one
way, by a factor of the body's own. `BodyGravity` (`engine/src/physics/BodyGravity.h`) keeps the bodies whose up is another:
they have a factor of zero there and are pushed their own way right before the step, those awake alone. The others are left
to the backend, so a world where nobody's up is turned steps as it would without any of this.

`GetGravityScale` and `GetUp` answer what was given, never the backend's zero. `GetFallAcceleration` answers what the two come
to, and whatever works out a fall asks it, or `BodyGravity` inside the backend: contacts and blows through a link, buoyancy, a
vehicle's upright, and how far a body reaches in a step at an opening.

**Bounces.** A bounce gives back the speed a body came with, without what gravity added in the step it hits. The backend
leaves out its own gravity but not the push, so each bounce would gain up to `restitution * g * dt`, and a ball of 0.86 or
more would never come to rest. So each contact of a body with an up of its own is given a restitution that comes to the
right bounce (`BodyGravity::RestitutionOf`). It goes by the point that closes fastest, and is exact where a body does not
spin. A body fast enough to be swept gets this too, where the backend leaves gravity in for the others: on a wall it comes
back up to 0.16 m/s slower than off a floor.

**Limits.**

- Each step costs in proportion to the bodies with an up of their own (`PhysicsWorld::OwnUpCount`), one push for each that
  is awake. There is no most.
- With more than one collision step, a body that wakes in the first is not pushed until the next step.
- Debris keeps a frame it was given, and is each machine's own ("Debris"). So whoever gives it one while it plays has to
  do so on every machine.

### A frame's rounding

A frame is stored so that equal frames are equal bytes (`CanonicalGravityFrame`):

- An up within 0.25 degrees of a world axis (`kFrameTiltSnapCosine`) is
  put on it by the shortest turn, and the turn about it is kept. `GravityOf` then answers
  exactly that axis. A link keeps an up within 0.26 degrees, by its own constant
  (`kUprightCosineTolerance`), which has to stay the larger by the rounding between two ways of measuring a tilt, 5e-7 in the
  cosine (`GravityFrame.cpp` asserts it). A body that a link carries with its gravity turns with the snapped frame, so
  with the snap as large as the tolerance some of them counted as tilted and were drawn coming upright by a quarter
  of a degree. A larger tolerance for links changes no stored frame.
- The quaternion has length one, and its sign makes W positive; where W is zero, the
  first of X, Y and Z that is not. Asking W first keeps rounding next to the identity,
  the frame nearly everyone has, from choosing the sign.
- With up on an axis, a turn about it within `kFrameTurnSnapRadians`, 1e-5 radians or
  0.0006 degrees, of a multiple of 45 degrees is that multiple. The turn is judged after up is
  put on the axis, so a frame stored again is the same bytes, on the edge of either tolerance too.

The last is there because links are stored in floats, so the turns around a closed loop do
not quite come to none: without it, all ten test loops came back with other bytes after one
lap, up to 0.00003 degrees off, and were up to 0.03 degrees off after a thousand. With it a frame carried
around a loop comes back as the same bytes, from any room of it. The tolerance has two
sides. Below, it must clear the rounding gathered between two such multiples: 1e-6 radians failed on one
of 500 random five-link loops, while 1e-5 held for all 800 random laps of 100 links at odd angles and failed on
5 of 800 laps of 200 links. Above, it must stay under anything a level or a person put there: it is some 400
times finer than the tilt's, and a turn 0.01 degrees off a multiple is kept. What it takes off someone's frame it also
takes off which way they look in the world. That is far below what can be seen, and nothing makes up for it.

**The limit.** A loop that never passes a multiple of 45 degrees has nothing to be put
back to and keeps its rounding: at most 0.03 degrees over 1000 laps of the test loops. Up is still
exact wherever it is on a world axis. A loop of slopes, or of walls that face
no world axis, keeps its rounding in up as well: 0.013 degrees over 1000 laps between two slopes. `GravityFrameLoopTests` holds both to 0.05
degrees over 1000 laps.

## The component is the round-trip state

`RigidBodyBinding` creates a body from the component, so the velocities and
`asleep` a level authors are what the body starts with: a prop that starts
moving, a stack that starts settled. After every step it pulls each awake
dynamic body's pose, velocities and sleep back into `LocalTransform` and
`RigidBody`, and it captures the same when a body is removed for a zone that
leaves physics. A body built again from the component therefore carries on
where it was.

- **Sleep.** A body the backend puts to sleep has its last pose, zero
  velocities and `asleep` pulled once; while it sleeps the pull leaves its
  row alone, so a room of settled props writes nothing per step. A body
  created from a component that says `asleep` is created asleep
  (`BodyDesc::StartAsleep`) and at rest, so loading a room of sleeping props
  wakes none. A touch wakes it, and the next pull clears `asleep`. A static or
  kinematic solid that is made among bodies that were there before it wakes those
  its bounds meet, so one that appears inside a settled crate pushes it out. A solid body
  that is removed, or set elsewhere by `SetBodyTransform` or `TeleportBody`, wakes
  what is against it, both where it was and where it comes to. When a
  zone leaves physics, every leaving body's state is captured before any is
  removed: removing a floor wakes what rests on it, and a crate captured
  after its floor went would be saved awake.
- **Under a parent.** The backend holds world poses. The pull writes a
  parented body's pose relative to its parent's `WorldTransform`, so its
  `LocalTransform` composes to where the body is, as every other child's does.
- Kinematic and static bodies are pushed from the entity's world transform and
  never pulled ("Kinematic bodies" below).

## Editing a live body

Write the component. `RigidBodyBinding::SyncBodies` keeps what each body was made from and compares it with
the entity's `Collider`, `RigidBody` and world scale before each step, so an edit acts on the next tick. An entity
with no `RigidBody` is looked at only when something was written near it; one with a `RigidBody` is compared every step.

- **Set on the living body:** friction, restitution, collision profile, gravity scale, up and motion quality. A
  different gravity scale, up or profile wakes it.
- **Made again:** for everything else, which is shape, mesh, sensor or solid, surface, motion, mass, centre of
  mass, damping, speed limit and scale. A field added to either component is in this group until `CanKeepBody` and
  `ApplySettings` say otherwise, so a forgotten one costs a rebuild and is never ignored.

A body made again has a new `PhysicsBodyId`, so take the id from `PhysicsBodyLink` each tick. If it moves the
same way as before it goes on from its own pose and velocities. If its motion changed it starts from its entity.
It wakes, and so does what is against it, both as it was and as it is. Joints and vehicles are tied to the new body
in the same tick, and local collision near a static one is built again. A sensor keeps its pairs. Something carried is
let go. A shape the backend refuses leaves the entity without a body until the collider is written again.

The velocities and `asleep` are the body's state and not a setting: writing them on a live dynamic body does nothing.
Push it instead. A static body that is not a sensor does not follow its transform; move it through `PlaceEntity`.

A client replays its pawn as it applies a snapshot, before any tick. `PhysicsStepSystem::SyncBodiesBetweenTicks`
runs first, so the replayed ticks meet the colliders the snapshot brought.

## Drawn between ticks

`RigidBodyBinding` gives each dynamic or kinematic body's entity a
`WorldTransformHistory` as it makes the body, in the same structural change as its
`PhysicsBodyLink`, so it is drawn blended between its last two ticks as the camera
is. Without one it would step against the camera at the tick rate, most visibly up
close. A static body gets none. Nothing needs authoring, and the component stays when
the body goes.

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
  teleported rather than moved. So is one parented under an entity that snaps,
  since it is carried along.

Any other transform write is motion, however far it goes. Move a kinematic body
somewhere discontinuously through `PlaceEntity` or `RelocateEntity`, never by
writing its transform alone.

`RigidBody`'s velocity fields are what a dynamic body starts with. A kinematic
body's velocity belongs to the backend and is derived from its transform; the
component's fields are neither read for it nor written from it.

## Bodies on a client

In a session the host simulates every dynamic body, and the clients follow it. A game of one player simulates
everything. `IsFollowedHere` (`physics/BodyFollowing.h`) is the one rule: a dynamic body that this machine neither has
authority over nor predicts (`IsSimulatedHere`, `world/SimulationTimeline.h`), and that is not debris ("Debris").

**What is sent.** Before each snapshot `SharedMotion` (`app/SharedMotion.h`) marks every dynamic body but debris `NetReplicated`. A
client has to know the entity to have the same one, so the level authored it or it is the root of a prefab. Any other
moves on the host alone, and the host's log names it once. What travels is its pose (`LocalTransform`), and its
`GravityFrame` when it has one. A body at rest costs nothing, and one that moves and turns costs about 600 bytes a
second for each client.

**On the client** the body is kinematic from its first step and goes to the pose playback shows
(`docs/plans/networking.md`, section 6.5), a little behind the host:

- It moves there, so whoever stands on it is carried at its real speed. Its first pose, a crossing and a teleport are
  places it is put, with no speed ("Kinematic bodies").
- `SyncFromPhysics` writes nothing for it, so its pose is what was told. Gravity, water and impulses do nothing to it.
- Joints to it and the vehicle it is the chassis of are the host's. This machine makes neither, and does not complain.
- It stops a character that walks into it. It does not shove one: the host settles the blow by mass ("Blows on a
  character"), and what it did arrives with the character's own state. A platform, which is kinematic on every machine,
  does shove.
- At an opening it shows at the far end ("Images through a link"). The host carries it across, holds it in front of a
  closed one, and says so.
- What a character carries passes through them, as on the host (`docs/gameplay/carrying.md`).

A game that others can join registers playback and the rest with `RegisterNetSystems` (`net/PeerCommandRuntime.h`). Without
it a client hears where a body is and never shows it, so its crates stand where the level put them, as its players do.

When a machine starts or stops simulating a body, as when a session ends, the body is made again and goes on at the
speed it was shown at ("Editing a live body").

**Limits.** A machine that joins has each body where the level was authored to have it until the host's first poses
arrive, and then puts it where it is. A player who pushes a crate is stopped by it until the host's answer arrives, and is
then pulled forward. Predicting that is a later step (`docs/plans/physics-overhaul.md`, section 8). The wheels of a
followed vehicle stay as the prefab has them. A part with a body of its own, in a prefab that was spawned and not placed
in a level, moves on the host alone. A followed body makes no contact events here.

## Debris

Rubble, shells and splinters decide nothing, and there are many. `simulated_by: each_machine` has every machine move
its own, so they cost nothing to send, and lie in a different place for each player. `IsDebris`
(`physics/BodyFollowing.h`) is the one question. A game of one player has the same rules, so what is built alone works
in a session.

What machines do not agree about must not touch what they have to agree about. That follows from the channels
(`docs/physics/collision-channels.md`), and holds on the host as well:

- It lies on the level and on platforms, and on other debris.
- It passes through characters and shared bodies, and neither is moved or stopped by it.
- No sensor tells of it, except a fluid, in which it floats or sinks as any body does.
- No query strikes it unless its filter asks for it, so nothing shoots it, sees it, uses it or is kept from standing
  up by it. The filter that does is `kDebrisCollision`.
- It cannot be carried (`carry.take` refuses with `is_debris`).
- A joint holds it to the level, to a platform or to other debris, and each machine makes that joint. One to a shared
  body is not made, and the log says why.
- It goes through a portal on each machine.

A collider that names a profile has that one instead. One on Debris that meets Prop as well lies on crates, and the
host's then pushes them; one that meets Shot can be shot.

**Limits.** Do not replicate one (`MarkReplicated`): the pose that is sent and the machine's own would take turns. A machine that
joins late has its debris where the level put it. Each needs a pair filter, as it refuses some of what its layer pairs with
("Collision channels").

## Body groups

An entity has the one body its `PhysicsBodyLink` names. It may have more, such as the limbs of a character gone limp,
which whoever made them owns. Those are told to the world as a group (`PhysicsWorld::GroupBodies`,
`physics/BodyGroup.h`): the linked body leads and the others go with it. `GroupOfBody` answers the group of any body, the
leader first and the others in the order they were given in. A body nobody grouped is a group of one, so what follows
asks the same of a crate and of eighteen limbs.

What the engine does to an entity's body it does to all of its group:

| Where | What |
|---|---|
| At an opening | It crosses when the leader's centre of mass does, and stands in the opening until all of it is out (`docs/zone/links.md`, "Bodies") |
| Relocated or placed | The others keep their places and how they move as seen from the leader (`PhysicsWorld::TeleportGroup`) |
| In fluid | Each that is in the volume is lifted and slowed (`docs/physics/fluid-volumes.md`, "What it does to a body") |
| Which way it falls | All of it along the up of its entity's `GravityFrame`, from the same tick, each by its own scale (`RigidBodyBinding::SyncToPhysics`) |

- **The entity needs no `RigidBody`.** Without one the group's own `Buoyancy` counts, and its velocities are turned where the
  simulation holds them. Writing the entity's transform after each step is then up to whoever made the bodies.
- **Joints.** A joint between two of a group does not hold it in place. One to anything else does, as it would one body, and
  makes an opening a wall to all of it (`PhysicsWorld::IsHeld`). A group put elsewhere starts its own joints with none of
  the push they had, as they keep that along the world's axes.
- **Lifetime.** The world forgets a body of a group as it removes it, so a group never names one that is gone. Without its
  leader a group is no more and the others are each on their own; removing them is up to whoever made them. The binding
  removes the leader when its zone leaves the simulation, when its entity dies, and when an edit makes it again. In the
  last case its joints go too, and its maker makes them and the group again.
- **Who may be in one.** Live dynamic bodies with the same `UserData`, in no other group. Anything else is an assert and no
  group. So there is none where the leader is followed ("Bodies on a client"), and debris has one on each machine.
- **Limit.** `BodyGroup::MaxBodies`, 32: the parts an anatomy may have, where a skeleton needs about 18. A larger one is
  refused whole, `GetCapacityFailures` counts it and `PhysicsStepSystem` logs it once. Its bodies then each stand for
  themselves, so their joints hold them out of openings.
- **Cost.** A world with no group looks nothing up. In one that has any, each question is one look in a hash table.

Chains, trailers and hinged props are several entities and not a group: each link of a chain is held by the next.

## A body made of parts

`PhysicsWorld::AddBodyOfParts` makes one kinematic body of several shapes (`BodyPart`, `physics/BodyParts.h`),
each with a place in the body's space and a region. It is there for queries. The step does not collide it, it
senses nothing and no sensor senses it, and a query that leaves characters out leaves it out. Characters walk through it
as well on its default channels (`kShotTargetCollision`). Channels that meet a character's stop that
character, the one it belongs to included.

Making one does not change the character's capsule, which is around the parts and is struck first. `PosedHitBodySystem`
takes Shot off the capsule of a character that has an anatomy, so that it is struck where its limbs are
(`docs/gameplay/anatomy.md`).

- **A hit** names the region of the part struck (`RaycastHit::Region`, `ShapeSweepHit::Region`), through a
  link too. An overlap names the entity once however many parts it touches.
- **Moving it.** `PlaceBodyOfParts` sets the body and every part at once, for queries from then on. It wakes
  nothing near where it was or where it goes. Call it on the owner thread, while no query runs elsewhere, as for any
  change of a body.
- **Scale.** A part's scale scales its shape, as a `Collider`'s does: a sphere by the largest
  axis, a capsule's radius by the larger of the two across it. A
  part scaled to nothing is struck by nothing and comes back with its scale. The backend's shape is made
  again only when a scale changes by more than a thousandth.
- **Limit.** 1 to 64 parts (`kMostBodyParts`), several times a skeleton's need of about 18, because a query that
  reaches a body looks at the bounds of every part. More, none, or a part with no size is refused: an
  assert, and no body. Call `FaultOf` beforehand to find out, and `DescribeBodyPartsFault` for the reason in words.
  Each counts toward the world's `MaxBodies`. In a full world none is made, with no assert, and
  `GetCapacityFailures` counts it.
- **Links.** It has no image: only dynamic and followed bodies are given openings. Half through a doorway it is struck where
  its body stands, on the near side, as a character's capsule is.

**Cost.** `BodyOfPartsBench` poses 256 bodies of 18 capsules, every body and part moved each tick: 0.18 ms for the moves
(the gate is 1 ms), 0.17 ms for 256 shots at them from in front of all of them, and 0.018 ms for the step after. Those
are medians of 3000 ticks, optimized (profile preset), on one pinned core of a machine busy with other work; seven runs
gave 0.179 to 0.187 ms for the moves. `docs/physics/benchmarks/body-of-parts.json` is the fastest.

## Seeing bodies

`physics.debug.draw 1` draws every sphere, box and capsule of every body, over the scene and where it is this moment.

| Colour | A body |
|---|---|
| grey | static |
| blue | kinematic |
| green | dynamic, dark while it sleeps |
| magenta | a sensor |
| orange | a character's capsule or its parts, dark while shots pass it |

The shapes nearest the eye are drawn first, until 12,288 lines are used: 1,024 boxes, or 236 capsules. The rest are counted
(`PhysicsBodyLinesSystem::LeftOut`) and said once in the log, when it starts and when it ends.

Triangle meshes are left out, being most of a level, and so are the copies kept at links of bodies already drawn.
`CollectBodyPrimitives` (`physics/BodyPrimitives.h`) gives the same primitives to any tool, for the bodies in a box. It takes
no lock on the world, so call it on the owner thread and not during a step.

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

## Centre of mass

A body balances at its shape's own centre unless it is given an offset from there
(`BodyDesc::CenterOfMassOffset`, `RigidBody`'s `center_of_mass_offset`), in the body's space. A negative Y lowers
it, which keeps a car on its wheels in a turn and a tall crate from tipping. Only a dynamic body has one. It is
read when the body is made, and the authored one takes the entity's scale as the shape does.

Nothing else moves: the body's position, its bounds, what it rests on, where a joint is tied and where a carrier
holds it are all as without one. Its inertia grows by the parallel axis theorem. `GetLinearVelocity` is the
centre of mass's, for every body.

The backend keeps the centre of mass, and the position is worked out from it. Where the two differ, a body put
back on the pose it was saved with may be off in the last bit.

## Motion quality

A `swept` body, the default, is cast along its step and stopped at the first thing
in its path. A `discrete` body is tested where each step leaves it, so one that
covers more than its own size in a step can pass through a wall. The level is a
shell of triangles, so the wall's thickness does not help: a 30 cm crate is
through at 18 m/s.

The cast is made only in a step that takes the body further than three quarters of
its inner radius, so a swept body at ordinary speed costs what a discrete one does.
Measured with 30 cm crates: 600 at 5 m/s step in 0.28 ms either way. With all 600 at
25 m/s a step takes 0.38 ms against 0.27, and the worst one 4.4 ms against 1.7.
Author `discrete` for small debris thrown in numbers, where one lost through a wall
is not missed. Only a dynamic body that is not a sensor is swept; the backend cannot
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
dead floor. A character's motor has no such contact: it reports the ground's own friction and its movement profile
answers it (`docs/gameplay/movement.md`, "Slippery ground"). A negative friction counts as 0. Restitution has no effect below an impact speed of 1 m/s, which
keeps resting contacts from jittering.

A mesh built with `CollisionShapeCache::BuildMesh` can have a surface of its own for each triangle
(`TriangleSource::Surface`), which then counts in place of its body's. A mesh holds at most 32
different ones; a further triangle takes the nearest of those by friction, among the ones made of the
same thing when there are any.

### What it is made of

A surface may also have a kind: a gameplay tag the game declares, such as `surface.metal`. Physics
does nothing with it. It is reported to whatever chooses a sound or an effect by it.

| Said by | For |
|---|---|
| `surface` in a material (`.smat`) | the level's brushes, triangle by triangle. A brush that collides as a box or a hull has one kind on every side, from the material that covers most of it |
| `Collider`'s `surface` | that collider's body |
| `BodyDesc::SurfaceKind` | a body made in code |

| Read from | |
|---|---|
| `RaycastHit::SurfaceKind`, `ShapeSweepHit::SurfaceKind` | what was struck, through a link too |
| `BodyContact::FirstSurfaceKind`, `SecondSurfaceKind` | each body of a contact |
| `projectile.hit`'s `surface`, `physics.trace`'s `surface` | the same, for content |

A triangle's own kind counts before its body's. Where nothing says, the answer is none. A character's
body has none, so a shot that strikes one reports none.

The level cook reads the materials. The `.smap` holds the list of tag names, and the cooked mesh holds,
for each triangle, an index into it. So changing a material's `surface` cooks again the levels it is
painted in. The names become tags as the zone loads; one that nothing declares is warned about and
reads as none.

One zone's collision can hold 31 kinds besides none. Past that, triangles of the kinds met last
read as none, and the cook warns with their names (`collision.surfaces.too_many`).

## Contact events

A body created with `BodyDesc::ReportsContacts`, or given
`PhysicsWorld::SetReportsContacts`, has the solid bodies it touches reported:
after `Step`, `PhysicsWorld::ContactEvents` (`physics/PhysicsContacts.h`) holds
one `ContactEvent` for every pair in which either body reports. A pair in which
neither does costs two array reads per contact and is never reported.

No component carries the flag, so nothing authored reaches it yet: game code sets
it on the body in an entity's `PhysicsBodyLink`. The flag is the body's, not the
entity's, and a body built again when its zone returns starts without it
(`docs/deferred.md`, "Authored contact reporting").

**One event per pair.** A box on a triangle-mesh floor may touch several triangles,
and one in a corner several surfaces; it landed once. The event is the pair's
strongest contact of the step, by estimated impulse: its point is the centre of
that contact's patch, and its normal is unit length from the first body to the
second. The first body is the one with the lower entity, then the lower body id. A
triangle given its own source (`BodyDesc::TriangleSources`) is reported as that
entity, as a query hit on it is. Events are sorted by first entity, second entity,
point, then body ids, so neither the backend's order nor the order bodies were made
in shows through.

| Transition | When |
|---|---|
| `Began` | the first step the pair touches |
| `Persisted` | each later step it is still in contact |
| `Ended` | the first step it is not, with the place last reported and no impulse |

- **Touching.** The backend finds contacts up to 2 cm before bodies meet. A pair
  begins only when it overlaps or will close the gap within the step, so a body
  passing a centimetre from a wall touches nothing. Once begun it ends when the
  backend finds no contact, more than 2 cm apart, so a body settling does not
  begin over and over.
- **Sleep is silent.** While both bodies are asleep or static the backend looks for
  no contacts, and the pair reports nothing: no `Ended` when it falls asleep, and
  `Persisted` again once it wakes. Keep what a `Began` said until its `Ended`
  rather than reading each step's events as everything that touches.
- **Removal ends.** A body removed, by destruction or because its zone left physics,
  ends its contacts in the next step, asleep or not. The event still names its
  entity, which may no longer be alive. A zone that returns begins them again.
- **A teleport** ends a contact only by taking the bodies apart: a crate placed
  elsewhere on the floor it stood on persists.
- **Turning reporting off** ends, in the next step, what only that body reported.
- **More than one collision step.** The events are the whole tick's, at the strongest
  contact of any of its steps. A pair that touched and parted within one tick is
  reported as touching, and ends in the next.
- **Nothing else pairs.** Sensors keep their own path
  (`docs/physics/sensor-overlaps.md`). A character is not a body the solver meets, so
  it is in no event, and neither are two bodies of which none is dynamic.
- **Limits.** There is at most one event per contact the backend solves, one per swept
  body and one per pair that ended, so `PhysicsWorldConfig::MaxContactConstraints`
  bounds them. A step that overflows it drops contacts, which end here as if the bodies had parted; it is
  counted and reported as any overflow is. Two swept bodies that meet others first
  can, rarely, be reported touching in a step where they did not.

### Cost

Measured on the same pinned CPU and preset as "Determinism", before and after the
listener, as medians of three or four alternating runs. With nothing reporting,
`scripts/bench_sensors.sh` sums to 6.94 ms either way over its cases but `dense_moving`,
whose 8,192 sensor pairs each call the listener: 6.38 ms went to 6.60 ms at 60 Hz, 6.55
to 6.61 at 120 Hz. `BodyContactBench` steps 600 awake crates in stacks of three (run
`core_tests --gtest_filter=BodyContactBench.Generate` with `SENCHA_CONTACT_BENCH_OUT`
naming a file):

| Crates | Before | Nothing reports | A predicate accepts all | Every crate reports |
|---|---|---|---|---|
| Still | 0.79 ms | 0.79 ms | 0.80 ms | 1.56 ms |
| Sliding | 1.45 ms | 1.44 ms | 1.50 ms | 2.47 ms |

A reported pair costs about 1.3 to 1.7 microseconds a step, so flag the bodies something
listens to rather than every prop.

### The impulse is an estimate

`EstimatedImpulse` is worked out when the contact is found, before the solver runs.
The backend offers the solved value through no public call: it is private to the
contact cache and leaves it only inside a saved-state stream. The estimate solves the
one pair as if nothing else touched either body. Measured against mass times the
change in velocity gravity does not explain (`ContactImpulseEstimate` in
`test/physics/`):

| Case | Estimated | Applied |
|---|---|---|
| A 2 kg box landing flat at 5 m/s | 10.33 N s | 10.33 N s |
| The same box dropped from 1 m | 9.16 | 9.16 |
| A ball at 6 m/s, restitution 0.5 | 18.49 | 18.33 |
| A 2 kg ball, swept, striking a wall at 45 degrees at 212 m/s | 300.0 | 300.0 |
| A landing found 1.5 cm early, first step | 10.33 | 8.53, and the rest in the next |
| The ground under a resting stack of four such boxes | 0.33 | 1.31 |
| Between the boxes of that stack | 0 | the weight above each |

A contact through a link has no estimate and reports what the solver applied ("Contacts through a link").

So one body striking another is right, and anything carrying a load is not: the ground
is estimated to hold the lowest box alone, and boxes that fall together are not seen to
press on each other. A body swept along its step is estimated as struck through its
centre, since it still stands where the step began and its lever arm is unknown: exact
for a ball, too high for a box catching an edge.

It answers how hard one thing hit another, for a sound, damage or an effect. It does
not answer how much a body is carrying. For the whole solved impulse on a dynamic
body, compare its velocity with the one it had before the step, less gravity and
damping; that has no share per contact.

## Contact predicate

`PhysicsWorld::SetContactPredicate` takes one function that accepts or rejects a
contact before it is solved. It is given a `BodyContact`: both entities, both bodies,
the point and the normal, in the same order as an event. Where it returns false the
bodies pass through each other and no event is reported. It is asked about each
contact, so a body can stand on a mesh's floor while passing through its wall. A
triangle it rejects still hides its edges from its neighbours ("Crossing the level's
seams"), so reject whole surfaces, not one triangle of a flat one.

It runs inside the step, on the thread that steps. It must depend only on its
arguments and on what does not change during the step, and it must call nothing on
the world, whose bodies are locked.

**When it is asked.** The backend keeps its answer for as long as two bodies stay
where they are against each other, within 1 mm and 2 degrees, whether the answer was
yes or no:

| Pair | Asked |
|---|---|
| Moving against each other | every step, from the one after they start |
| Still, accepted | no: it stays solid even if the answer would now be no |
| Still, rejected | no: it stays passable even if the answer would now be yes |
| Asleep | no; again when either wakes |
| Excluded (`ExcludePair`) | never |

So a predicate whose answer changes with time acts when the bodies next move or wake,
and setting or clearing the predicate does not disturb what is at rest.

**What the point is.** Midway between the two surfaces, from the poses the step began
with; the surfaces may still be up to 2 cm apart, or overlap. For a body that is swept
this step it is where the sweep meets the other body, taken as standing still. It says
nothing of where the bodies were before or will be after. Sensors are not asked about.

## Pairs that pass through each other

`PhysicsWorld::ExcludePair(a, b)` makes two bodies pass through each other until
`IncludePair` undoes it; `IsPairExcluded` asks. The order the two are named in does not
matter. It is a property of the pair: both still meet everything else.

- **At once.** The change acts in the next step, whether the pair is moving, at rest
  or asleep, because it wakes both. A crate resting on another falls through it; an
  overlapping pair that is included again is pushed apart. Asking for what already
  holds wakes nothing.
- **Contacts.** An excluded pair has no contact events and the contact predicate is not
  asked about it. If it was being reported as touching, its contact ends.
- **Life.** Removing either body ends the pair, by destruction or because its zone left
  physics, and a body built again when its zone returns is excluded from nothing. Code
  that excluded the pair does it again. A body given twice, or one no longer in the
  world, is ignored.
- **Who asked.** A pair may be excluded for three reasons (`PairExclusion`): `Asked`, the
  default, by a game; `Joined`, by an authored joint; and `Carried`, by what carries one of
  them (`docs/gameplay/carrying.md`). Each undoes only its own, and the pair meets again when
  none is left.
- **Sensors, queries and characters.** Exclusion governs only what the step solves. A
  sensor still observes a body it is excluded from, a ray or sweep still strikes both,
  and a character mover meets a body whatever that body is excluded from, unless it is from
  the mover's own (`CharacterMover::Body`, `CharacterMoverPool::BodyOf`). A mover passes
  through that one and cannot stand on it.

**Where it is decided.** Each body in an excluded pair carries a Jolt `GroupFilter`
holding the ids it is excluded from (`BodyPairFilter`). The backend asks it of every
candidate pair each step, and of every body a swept one may strike, before it reads the
contacts kept from the last step and before any contact is worked out. So an answer is
never stale, unlike the predicate's. A body with no such pair, at the
level's static geometry and with its motion's default channels, kept or come back to,
carries no filter and costs nothing beyond the null check the backend already made; one
that has partners costs a search of them per candidate pair. There is no limit on pairs but memory.
`BodyContactBench`, whose 600 crates are excluded from nothing, steps in the same time as
before exclusions existed: 0.754 ms then and 0.753 ms now still, 1.358 and 1.357 ms
sliding (medians of six alternating runs, measured as in "Cost" above).

## Static collision

`PhysicsWorld::SetBodyStaticCollision(body, source)` chooses the static geometry a moving
body meets: the level's static bodies, which is the default, or one local collision set in
their place (`docs/physics/local-collision.md`). `GetBodyStaticCollision` reads it back. It is
the same `StaticCollisionSource` a character's move and a query name.

- **At a set** a body meets that set, and neither the level's static bodies nor any other
  set. A source that names no set, or a body that is not one, meets no static geometry at
  all. Moving bodies, characters, queries and sensors meet the body as before, but for the
  part of it behind the set's `BodyDesc::Opening`, which only a sensor meets.
- **At once.** A change acts in the next step, whether the body is moving, at rest or
  asleep, because it wakes the body. Asking for what already holds wakes nothing. The
  contact with what it stood on ends and one with what it now stands on begins.
- **A set's removal**, which every rebuild of a link's sets includes, wakes the bodies that
  named it and leaves them meeting no static geometry, rather than the level's, which may
  be solid where they stand. Whoever chose the set chooses again before the next step.
- **Which bodies.** Those of the Moving layer. Static bodies, triggers and bodies no longer
  in the world are ignored. Removing a body ends its choice, and a returning zone does not
  make it again.
- **Surface.** Each part of a set has the friction, restitution and kind of the body it was cut from, as they
  were when the set was built.

**Where it is decided.** A body at a set has an object layer of its own, which pairs with
sets and not with the level's static bodies. Which set it meets is its `BodyPairFilter`'s
to say, as exclusions are. The backend asks both every step before it reads kept contacts, so
an answer is never stale. A body that meets the level is told apart from sets by its layer
alone.

`BodyContactBench` steps 600 crates that meet the level, the level with a set they do not
name lying in it, and that set. The fastest of six runs' medians, on a machine busy with
other work: 0.815, 0.827 and 0.876 ms still, and 1.555, 1.551 and 1.551 ms sliding. Runs
differed by more than any of these do, so they show no large cost and no more than that.

## Contacts through a link

A body halfway through an opening is in one room, and what sticks out is in the other. Static geometry on both sides
is in its local collision set. What moves on the far side it meets through a `LinkContact`
(`engine/src/physics/LinkContact.h`): one constraint between the two real bodies, solved with everything else that
touches either, so a stack across a link settles, sleeps and wakes as one in a room does. There is no copy of the body
on the far side for the solver. A copy would pass its impulses on a step late, and a stack gains energy from that.
Characters and queries, which the solver does not move, meet an image ("Images through a link").

**The constraint.** The first body is carried through the link's mapping to where the second is, and the two are held
apart there. An impulse along the normal on the second is the opposite one, turned back through the link, on the
first. So momentum is kept as it is between two bodies in one space.

- It has up to four points, each kept in both bodies' own spaces, and one normal. Bodies that touch with several faces
  have a `LinkContact` for each.
- Friction acts at each point, held within the friction times the load on that point, as the backend's own contacts have
  it (Jolt 5.5.0). So a crate that spins flat on another through a link slows as it does in a room.
- Overlap past the backend's 2 cm is taken out by the position solve, from where the bodies are then.
- A point starts with the impulse of the last step's point within 1 cm of it on the first body.
- It is solved after every joint and driven pose (`kFirstLinkContactPriority`), and before the backend's own contacts.

**Finding them.** `LinkContactFinder` runs at the head of `PhysicsWorld::Step` and keeps the contacts from step to step;
`DetectLinkContacts` (`LinkContactDetection.h`) says where two bodies touch. It works on the bodies
`BodiesAtApertures::BeforeStep` gave to `SetBodiesInOpenings`. Those hold for one step.

1. A body whose bounds over the step come within 2 cm of its opening's plane has those bounds carried through the
   link. That includes one still in front that will be through by the end of the step.
2. Everything moving whose own bounds over the step meet them is a candidate, so a still crate is met by what flies at
   it. The search is as wide as the fastest thing awake goes in the step.
3. The backend's own shape test finds the faces that touch, from where the bodies stand.
4. Where it finds nothing and they close by more than those 2 cm, the first is cast at the second, which gives one
   point where they will meet, the middle of the faces when they meet flat. They may come together by the gap in that
   step and no further. What they would have bounced by waits for the next step, when they touch.

A cast goes straight, so the tip of a long body that spins fast may be inside another before it is found, as in a
room.

| The two | Contacts through the link |
|---|---|
| One in an opening, the other in none | Where the other is in front of the far end |
| Both in one end | None: the backend's own hold them apart behind the plane as in front |
| One in each end | One set, from side A to side B, on both sides of the plane |
| In openings of two links | Each through its own link, against the part of the other in front |

What touches at the far plane has to be inside the opening. Two crates that rest against the wall beside an opening,
one at each end, are in one place as the link sees it, and the wall is between them. A resting body may sink 2 cm into
a wall, so "at the plane" is within 2 cm of it.

**The step after a crossing.** When a body crosses, its contacts change from one kind to the other, and the backend's
cannot be told what the last ones carried. Whatever is solved with a body that has just crossed gets 30 passes over
the velocities in that step, not 10, and 4 over the positions, not 2.

**The rest is as for any contact.** Channels, excluded pairs and the contact predicate decide what meets. A pair
begins, persists and ends once, also while it changes kind. `EstimatedImpulse` is here the impulse the solver applied,
since the backend's estimate takes both bodies to be in one space. The place and the normal are where they touch: past
the far end, or for two in the two ends that touch before the near one, there. `PhysicsWorld::LinkContactCount` counts
the patches, and `world.links.traversal` prints it.

**Capacity.** There is no limit but memory on contacts through links. They are not among the backend's
`MaxContactConstraints`.

What it leaves out is in `docs/deferred.md`, "Contacts a link does not make".

**Cost.** With nothing in an opening it is two empty checks: no search and no allocation. Otherwise it is one box
query for each body that reaches a plane, one pass over the awake bodies for the fastest, and a shape test for each
candidate. The whole of `PhysicsWorld::Step`, optimized, for crates that reach through one door, each pressed against
a crate of its own at the far end or with that one 0.8 m clear:

| Pairs | Clear, ms | Touching, ms |
|---|---|---|
| none | 0.0011 | 0.0011 |
| 1 | 0.0031 | 0.0056 |
| 20 | 0.015 | 0.065 |

So a contact through a link costs about 2.5 microseconds a step. Each figure is the fastest median of five runs on one
pinned core, on a machine busy with builds; the slowest were 1.8 times as long.
`docs/physics/benchmarks/link-contacts.json` is one run of `BodyCrossingBench.Generate` (`docs/zone/links.md`,
"Bodies").

## Blows on a character

A body that moves into a character and the character exchange momentum as two objects of their masses do, without bounce
(`engine/src/physics/CharacterBlows.h`). A thrown can hardly moves anyone and stops; a car takes them along.

`CharacterMover::Move` looks before it moves for each body near the capsule that reaches it within the tick, and settles
the blow there and then. The body is slowed, and the character sets off with the rest as part of its own velocity. So
the move that follows meets a body that already has the speed the two share, and locomotion wears the knock off as it
does any speed.

- **Only what the body brings.** What a character walks into is a push, as before, within
  `CharacterController::PushStrength`. Both are measured from what the character stands on, so a lift or a cart drives
  it into a crate with more than its own strength.
- **What the character stands on** carries it and strikes no blow. Anything else that meets its feet does.
- **One that cannot give way** takes the part of the blow that it can. The ground under it and a wall behind it hold it,
  by the contacts of its last move, and `SlideAlongPlanes` gives what they leave. So a crate that lands on a head stops
  there. The blow takes in what gravity adds in the next step, so a crate that rests on a head does not sink in, and a
  lift can take both up.
- **Overlap.** A body can be some way inside the capsule when the character looks, as a step does not stop bodies at
  characters. The two are moved apart by mass as well, or the body alone where another is on the character's far side.
  It goes back the way it came in the last step, so it is not put into anything. Its entity's transform shows that after
  the next step.
- **Through a link** it is the same blow. `BodyAsMet` turns what is asked of an image, and what is done to it, to the
  body.
- **A character with a time of its own** is struck in the world's time (`CharacterMoveRequest::TimeScale`). What goes on
  pushing it after the blow does so at the wrong speed (`docs/deferred.md`, "Bodies that go on pushing a dilated
  character").

`PhysicsWorld::CharacterBlows` lists who was struck, by what, where and with what impulse, until the next step. One that
rests or leans on a character gives a small one each tick. The engine makes no damage of it.

**Cost.** A character looks for moving bodies once more in a move, which adds 0.03 microseconds with none near and about
0.55 with one against it; a move costs 0.5 to 0.9 without. With every body asleep it does not look. Medians of 200
characters, optimized, on one pinned core.

**Limits.** A blow is settled in the tick in which the two would meet, so a fast body stops up to 10 cm short of one who
cannot give way, and falls from there. A body faster than about 40 m/s can pass a character between two ticks, as it is
looked for once a tick.

## Characters and characters

Characters are in each other's way. Two who meet stop or slide along each other, and neither moves the other. A
character's move meets the body another carries for queries (`CharacterMover::Body`), as the channels of the two allow, so
a pair that is excluded and an opening between them hold here too. `CharacterBodies` knows whose body it is.

- **Letting some through.** A collision profile on the `Character` channel that does not meet it passes through every
  character. A game with teams gives each a channel of its own, and one with crowds that find their own way
  gives them one too, as nothing steers them around each other (`docs/physics/collision-channels.md`).
- **On a head.** One can stand on another as on any ground, no steeper than its slope limit. It goes where that one goes,
  a tick or two later. A round head is no floor: what stands near its edge slides off.
- **Under one.** Whoever stands on a character does not hold it down, so it can jump, stand up or ride a lift with them.
- **In one place.** Two who overlap, after a teleport or standing up, are moved apart by the first of them to move.
- **Seated.** One that sits (`CharacterMoverSuspended`) is in nobody's way until it gets up.
- **Order.** Each moves in turn against the others where they then stand. Of two who reach one spot in the same tick, the
  first to move has it.
- **Times of their own.** Each goes in its own time against the other where it stands, and carries what is on its head at
  the speed it crosses the world.

**On a client** the authority moves everyone but the pawn this machine predicts (`IsSimulatedHere`,
`world/SimulationTimeline.h`), and `CharacterMoverPool::Drive` puts their movers where their transforms are. The player meets them there, which is where the authority had
them a little ago, so two who run into each other are both corrected. There a player is not taken along on another's head,
and is held down by one on their own, until the authority says otherwise.

**Through a link.** One who stands at an opening has an image at the far end ("Images through a link"), so whoever comes
through stops there, before the two are in one place. `CharacterMoverPool` finds the opening each stands at before any
moves, and again after each move.

**Limits.** A blow counts another character behind the one it strikes as a wall. Whoever stands on a head that sticks out
of an opening in a floor is held up by it, but does not go where it goes. The half of a character that is behind an
opening still meets one behind that wall. Between two openings a character has an image through the nearer only.

## Images through a link

A character and a query look for bodies in one place, so a body at an opening has an image where the
link puts it (`engine/src/physics/LinkImages.h`): a kinematic body with the same shape, channels and entity. It is in an
object layer of its own, `LinkImage`, that nothing but characters and queries meets. The solver, sensors and the wheels
of vehicles do not see it, and `PhysicsWorld::BodyCount` leaves it out. A character has one too, in the layer
`CharacterImage`, which only other characters meet: queries pass over it (`docs/deferred.md`, "Shots at the half of a
character past a link").

**When there is one.** While its body may be met through the opening (`MayBeMetThrough`, `physics/BodyInOpening.h`): it
reaches in, or stands so near in front that one who comes from the far end would touch it before their middle is through.
For the bodies of `SetBodiesInOpenings` that is settled at the end of each step, and for a character when it moves. An
image is moved whenever its body is, and removed when the body leaves the opening or goes. A body that
crosses gets a new image on the side it left (`PhysicsWorld::BodyCameThrough`), before anything moves or looks again.

**What is there.** The half of a body behind its own opening is on the other side of the link, and so is the half of an
image behind the far end. `OpeningThatCuts` (`StaticCollisionFilter.h`) gives the plane, and each asks in its own way:

- **A character** meets a body or an image unless its own centre is behind that plane. So it never meets both halves
  from one side, and one behind a wall walks where the half would be.
- **A ray** passes over a hit behind the plane, before it can hide what is farther on. One that comes from behind the
  plane is cast on from where it passes the plane, and may strike the half in front there.
- **A sweep** that first touches a body behind the plane is cast again at a box around the part in front, so a wide one
  still meets that part. The box is square to the opening, so a tilted body may be met a little early.
- **An overlap** that touches a body behind the plane also counts when the two overlap in front of it. That is judged
  by the same kind of box around the part of each in front.
- A query that stands in the same opening, because its source names the same set, meets the body on both sides.

A hit on an image names the body's entity and surface. The place and the normal are where it was struck.
`RaycastHit::SticksOutOf` names the end of the link it sticks out of, for whoever then has to find the body.

**Pushing it.** An image has no velocity and never wakes. `CharacterContacts`, a listener on the character, answers for
it: the character feels the body's velocity turned through the link, so it rides the body, and its push and its weight
go to the body turned back. The push is the backend's own, nine tenths of the difference in speed
within the character's strength, once for each part it touches in a move.

**Capacity.** An image is one of the backend's `MaxBodies`. With none left the body has no image, so characters and
queries pass its far half, and each step that lacks one counts in `GetCapacityFailures`.

**Cost.** With nothing at an opening there is no image, no search and no listener. Otherwise a step moves each image,
which adds about a quarter of a microsecond for each. The table is from when a body had one only while it reached through,
so one that waits in front of its opening now costs that quarter too; the images of characters were not measured. The whole of `PhysicsWorld::Step`, optimized, for the crates of the
table above, with images and with them taken out:

| Pairs | Clear, without | Clear, with | Touching, without | Touching, with |
|---|---|---|---|---|
| none | 0.0010 | 0.0010 | 0.0010 | 0.0010 |
| 1 | 0.0028 | 0.0030 | 0.0060 | 0.0062 |
| 20 | 0.013 | 0.018 | 0.075 | 0.080 |

Each figure is in ms, the fastest median of five runs on one pinned core; the slowest were within 3%. They were taken in
one sitting, so they compare with each other and not with the table above. `docs/physics/benchmarks/link-images.json` is
one of the runs with images. A query pays more while any body has an image: a ray then takes the backend's collector and
not its single-hit cast, which was not measured.

## Collision channels

What a body is and what it meets is its `profile`, or its motion's default
(`docs/physics/collision-channels.md`). The step asks nothing more of bodies on the
defaults. Queries, character moves and sensors ask each candidate body.

Measured before and after channels (profile preset, GCC 15, one pinned core) on a machine
busy with other builds, whose load moves the times by more than the change does.
Instructions executed do not depend on load:

| Benchmark | Instructions before | After | |
|---|---|---|---|
| `BodyContactBench`, 600 crates | 157.44 billion | 157.45 billion | +0.01% |
| `scripts/bench_sensors.sh` | 832.8 billion | 833.4 billion | +0.07% |

In alternating runs the fastest of four medians for the crates went from 0.767 to 0.787 ms
still and from 1.379 to 1.400 ms sliding. The sensor benchmark's 26 observation medians
summed to 64.9 then 65.8 ms, and 69.5 then 70.4 ms, in the two pairs run under like load.
The fastest crate run of each build, and the first of those sensor pairs, are in
`docs/physics/benchmarks/collision-channels-*.json`.

Four alternating pairs of this stage against the channels build, medians of the four: the 600 crates went
from 0.760 to 0.759 ms still and from 1.376 to 1.371 ms sliding, and 16 carried crates (driven poses
held where they began) cost 0.776 and 1.395 ms against 0.755 and 1.384 ms for none, about 1.3 microseconds
a carry. The fastest crate run is `docs/physics/benchmarks/physics-joints-bodies-after.json`.

## Driven poses

`AddDrivenPoseConstraint` makes a dynamic body, the follower, follow a place given to it each step
with `SetDrivenPoseTarget`, while it goes on colliding. What it follows feels nothing. Carrying is
made of one (`docs/gameplay/carrying.md`).

Position and turn are each held in one of two ways (`PoseDriveResponse`):

- **Locked.** On the target by the end of the step, unless the limit or something solid is in the
  way. It does not fight what is in the way: past what the step needs it has 300 m/s² to spare, and
  60 rad/s² in turning. So a follower sent into the floor lies on it, and one that carries more than
  some thirty times its own weight sags.
- **Spring.** Pulled by a spring of `FrequencyHz` and `DampingRatio`, which do not depend on the
  mass. A ratio of 1 does not overshoot; the step adds a little damping of its own, about π times
  the frequency times the length of a collision step. It rests below its target by gravity over the
  square of 2π times the frequency: 1 cm at 5 Hz.

`MaxForce` bounds both, along each of three axes: the World's, or those its target turns them to
(`DrivenPoseTarget::LimitAxes`), as a carry does for a carrier with a gravity of its own. `MaxTorque`
bounds both about each axis of the follower's inertia. So along a diagonal they come to as much as
1.7 times the number.

The target is a frame and how fast it moves, so a follower does not trail one that moves steadily. A
target not given again before a step drives nothing in it. `Teleported` puts the follower on the
target at once.

**Through a link.** A driven pose holds its follower to a place in the world, so the follower meets an
aperture as a wall (`docs/physics/local-collision.md`, "Who meets a set"). One made with
`TargetFollowsThroughLinks` does not: whoever sets its target gives it in the space the follower is in, on
either side of a link, and `IsHeld` does not count it. The motors push along the axes of the limit, which do
not turn with the follower, so `TeleportBody`, which a crossing moves the follower by, starts the next step
with none of the push left from the old place.
Axes that turn with nobody going through a link need no such start: the three pushes disturb neither each other
nor the turning, so what is left over from the old axes is taken back within the step, to under 1e-5 m/s
(`PoseDrive.TurningTheAxesOfItsLimitPushesNothingAside`).

`GetConstraintTelemetry` gives the force and torque over the last step, and how far off the follower was as it
began. The force of one that hangs still is the weight it holds.

**What it is made of.** A `SixDOFConstraint` whose six axes are all motors, between the follower and
a kinematic anchor (`PoseDriver`, `engine/src/physics/PoseDriver.h`). The anchor is never given to
the simulation, so no query, contact, sensor, body count or capacity meets it, and it goes with the
constraint. It is set on the follower as each step begins and moved as the target does. Locked axes
are velocity motors: the constraint's own position correction closes only part of an error a step.
Driven poses are solved after every joint, in the order they were made or `OrderConstraints` gives.
`OrderConstraints` orders each kind among itself, so listing both together cannot move a pose before a joint.

**A far target.** `PhysicsWorldConfig::MaxDriveClosingSpeed` and `MaxDriveClosingAngularSpeed`
(50 m/s and 30 rad/s) cap how fast a driven pose closes on its target, past the target's own motion,
so a target taken far away does not ask a body to tunnel. A locked response closes no faster than the
cap. A spring is told no more error than it closes on at the cap: the cap over 2 pi times its
frequency, times twice its damping ratio when that is over a half. At 5 Hz and a ratio of 1 that is
3.2 m and 1.9 rad. A target further off is closed on at the cap, then at the spring's own rate. A spring with a limit on its force goes no faster than that allows, whatever the
cap says. The carrying defaults stay inside these, so what they measure is as it was
(`PoseDrive.TheCapLeavesWhatACarryDoesAsItWas`).

**Awake.** Adding a driven pose wakes the follower, and each step it is given a target for wakes it
again before it begins, so a follower held still does not fall asleep or flicker. A step it is given
none for leaves it as any body is. Removing the constraint wakes it once more.

## Joints

A joint ties two bodies, `A` and `B`, together. `PhysicsWorld` makes each kind from its own
description (`physics/PhysicsConstraintTypes.h`) and returns a `PhysicsConstraintId`, which
`RemoveConstraint` and `IsConstraintValid` take as they do a driven pose's; a driven pose
target given to it is ignored.

| Call | What it does |
|---|---|
| `AddFixedConstraint` | holds `B` at the pose `BInA`, so `B`'s position is `A.Position + A.Rotation * BInA.Position` and its rotation `A.Rotation * BInA.Rotation` |
| `AddBallConstraint` | holds two anchors together and leaves every turn free; can grip |
| `AddHingeConstraint` | holds two anchors together and leaves the turn about one axis, within `MinAngle` and `MaxAngle`; has a motor; can grip |
| `AddDistanceConstraint` | keeps two anchors between `MinDistance` and `MaxDistance` apart |
| `AddSliderConstraint` | leaves the move along one axis, within `MinPosition` and `MaxPosition`, and holds every turn; has a motor; can grip |
| `AddSwingTwistConstraint` | holds two anchors together; `B`'s axis leans from `A`'s at most `MaxSwing` toward `A`'s normal and `MaxSwingAcross` square to it, and `B` turns about it between `MinTwist` and `MaxTwist`; can grip |
| `AddPulleyConstraint` | a rope from `A` over two points fixed in the world to `B`: one length plus `Ratio` times the other is at most `Length`. It pulls and never pushes |

- **Spaces.** Anchors, axes and poses are given per end, in that body's space as
  `GetBodyTransform` gives it, not the centre of mass's. Angles are in radians. Limits are
  hard.
- **Where zero is.** A hinge, a slider and a twist read zero where both ends' frames agree: the
  anchors meet and the axes and normals point the same way. It is not the pose the bodies
  were in when joined, so a door made again standing open still knows where shut is. Zero lies
  within the limits. A positive angle turns `B` right-handed about the axis, and a positive
  position is along `A`'s axis.
- **Which bodies.** Two different ends, of which one is a dynamic body; the other may be a
  dynamic, kinematic or static body, or the world, in either place. Anything else is refused,
  and so is a description of no joint: an axis that is zero or not finite or along its normal,
  a minimum over its maximum, a hinge or slider with no room between its limits (use a fixed
  joint), a negative distance, friction or break limit. A debug build asserts, a release build returns
  an invalid id.
- **The world as an end.** `JointEnd::World()` is the world, and what is given in that end's
  space is in world space. An end with no body, as a failed `AddBody` returns, or with a body
  that has been removed is refused.
- **Bodies that start elsewhere** are moved to the pose over the next steps, the lighter
  one further, closing about a third of the gap each step and gaining no speed from it. The
  backend corrects their poses without sweeping them, so a wide gap can take them through
  a wall: put bodies in place before joining them. The same goes for teleporting one of a
  joined pair.
- **Waking.** Adding a joint wakes both bodies, and so does removing it: what hung from it
  falls. Joined bodies sleep and wake together.
- **Collision.** Bodies joined through the facade still collide; an authored joint parts them. Two that overlap or touch at the pose need
  `ExcludePair` too, or the contact holds them off the pose while the joint pulls them in.
- **Removing a body** ends its joints, by destruction or because its zone left physics, and
  wakes the body at the other end. A returning zone does not make them again; an authored joint
  is made again.
- **Order.** Joints are solved in the order they were made, so removing one does not change
  how the others are solved. `OrderConstraints` sets the order of some among themselves: each
  takes a place one of them held, and the joints not listed keep theirs. It wakes nothing.

### Grip

`Friction` on a hinge, a ball and a swing and twist joint is the torque, in newton metres, with which the
joint resists turning. On a slider it is a force in newtons. It is zero unless set, and what hangs from a joint
without it swings for a long time. A joint with it slows evenly, stops, and lets its bodies sleep.

- It holds as well as slows: what turns the joint with less than the friction does not move it. A
  pendulum therefore stops a little off straight, by at most the angle at which its weight turns the joint as
  hard as the friction does.
- How much is enough goes with the weight and with how far it hangs below the joint. **Start with half the
  kilograms times the metres.** Let go at 30 degrees, what hangs so is still and asleep in 2.6 to 5.3 seconds and within 3 degrees
  of straight: 3.8 seconds for 5 kg half a metre down with 1.25. A tenth of it takes 10 to 21 seconds. Twice as much takes about
  2 and rests 4 to 5 degrees off. With none and the damping a body has by default it swings for a minute.
- It is the most that is resisted about each of the joint's own axes, so a turn between axes meets up to 1.7 times it,
  and the torque that counts toward breaking goes that high too: give `BreakTorque` that much room.
- It rests while a motor drives the joint and is back when the motor is off.
- It passes from one body to the other, so it is part of the joint's load ("Breaking").
- A pulley, a distance joint and a fixed joint have none.

### Cones

A swing and twist joint's cone is an oval. `MaxSwing` is as far as the axis leans toward the normal and
away from it, `MaxSwingAcross` as far as it leans square to that, and equal they are a round cone.
Between the two the oval is an ellipse in the sine of half the lean, which is how the backend holds it.
`SwingLimit` (`math/geometry/3d/SwingTwist.h`) is the one place that says so: `LeanOf` gives how far a
turn leans the axis and which way, and `MostLean` how far a limit lets it lean that way. What draws, fits or
judges a cone asks it.

### Motors

A hinge and a slider carry a `JointMotor`: off, driven at a velocity or driven to a position,
with the most torque or force it may use. `SetJointMotor` changes it on a live joint and wakes
both bodies; setting the motor it already has does nothing, so a game may set it every tick.
`GetJointPosition` reads a hinge's angle or a slider's position.

- The limits hold against the motor, and a position past one is taken as the limit.
- A position is closed on as a spring of 5 Hz that does not overshoot, so a free part is there
  in about a third of a second and one holding a load against gravity rests a centimetre off.
  The maximum slows it, and a motor held to a low one may overshoot.
- A motor at zero velocity is a brake as strong as its maximum.
- Driven at a velocity, a motor changes it by no more than `Acceleration` a second, starting,
  stopping and turning round, and slows in time to stop at a limit. It then holds there, so a
  lift left at its stop by a motor of any strength comes back the moment it is told to.
- `Acceleration` is without end in a `JointMotor` unless set. An authored joint's
  `motor_acceleration` is 5 unless set, and zero is without end. Keep a lift's under gravity's
  9.8 m/s², or it throws what stands on it when it stops.

### Breaking

`Break` on any description gives a force limit and a torque limit, both without end unless
set. After a step, a joint that carried more than either is removed, as `RemoveConstraint`
removes it, and is in `BrokenConstraints()` until the next step. Each joint is there once, in
the order they are solved, with its id, which is valid no longer and never given again, and
the description's `UserData`.

- The load is what the joint passes from one body to the other. A motor pushing against its
  own joint's limit passes nothing. A ball, a distance joint and a pulley carry no torque, and
  a pulley's force is the pull on `A`'s side of the rope. A ball that grips carries the torque of
  its friction.
- Friction counts, up to all there is of it. The load of a hinge, a slider and a gripping ball is exact, and so
  is a swing and twist joint's while its friction or its limits act alone. Where both act the backend tells each
  about axes of its own, so they are added as if they pushed the same way: the torque read is what the joint
  carried or more, never less.
- A fixed joint's torque is taken about the point where the two centres of mass balance, or
  about the centre of the one that moves.
- With several collision steps each one's load counts, over its own length. A blow is taken
  within one, so the force it comes to is its impulse divided by that length: a limit meant
  for blows depends on the step rate.
- Joints the step does not solve keep their last load in the backend and are not read, so a
  sleeping joint never breaks.

## Authored joints

`PhysicsJoint` (`physics/components/PhysicsJoint.h`) is a joint a level places, on an entity
of its own. The component is the state and the backend's joint is derived from it, by
`JointBinding`, after the bodies are synced and before the step. An entity without one pays
nothing. A level without one holds a small query and looks for the component only when
something structural changes or a body is made or removed. It examines nothing.

**Where it stands.** The entity's place and turn are the joint's. Its **up** is the axis: what a
hinge turns about, a slider moves along and a swing and twist joint leans from. Its **right** is
where an angle reads zero and the way `max_swing` leans; `max_swing_across` leans along its forward. A positive angle turns End B right-handed about up, so seen from
above a door opens anticlockwise.

**Grip.** `friction` is the backend joint's ("Grip" above), for a ball, a hinge, a slider and a swing and
twist joint. Written while the joint lives it makes the joint again, as any setting but the motor does.

**Its ends.** `A` and `B` are each a `PersistableRef`.

- An empty one is the world.
- One that names an entity is never the world. While that entity is not loaded, is dead or has
  no body, the joint waits, and nothing holds the other end.
- Brushes become part of the level and are not entities in a game: use the world for them.
- At run time, name an end with `PersistableRefOf` or `MakePersistableRef`. An end given only as
  an `EntityId` that has no persistent id would save as empty, and so come back as the world, so
  the binding gives that entity an id when it first examines the joint. Only the authority can
  mint one. A dead entity, or one whose index has been reused, is not the end: the joint waits.

**What is kept.** Limits mean nothing without where zero is, and after a door has opened its
pose no longer says. So the joint keeps where it was placed (`Placed`) and where that is in each
end's space (`InA`, `InB`). Each is worked out once, when the joint or that end is first here,
and saved. Each end is worked out on its own, so a door in a zone that loads later is right even
if its frame has moved by then. This is done at run time rather than in the cook so that a joint
made by code and one between two zones work the same way. What it gets wrong:

- An end that had already moved when the joint first saw it. That takes an end in a zone that
  loaded and moved while the joint's own zone had never been loaded, or game code that moves the
  end before the first physics step. Keep a joint in the zone of the end that moves.
- A level changed after a save was made. The save keeps the frames it was made with, so a joint
  moved since is still where it was in that save.
- Naming another entity as an end measures that end afresh, from where it and `Placed` are then.

**Distance and pulley** tie two points, not one: `OffsetA` and `OffsetB`, each in its end's own
space, or in the joint's when the end is the world. A pulley's first wheel is where the joint
stands and its second is `SecondWheel`, in the joint's space. `MaxDistance` and
`RopeLength` at zero are as placed. `MinDistance` at zero is no shortest distance, so a distance
joint left alone is a rope that goes slack. For a rod, set both to one length. Offsets and the
second wheel follow their entity's scale. Limits and lengths are metres and do not.

**When it is made.** While its own zone steps, both ends have bodies and it is not broken. It is
made again when a zone returns, when an end's body is rebuilt, when a load brings it back and when
the component is edited. A change of the motor alone drives the live joint. One the facade would
refuse is not made, and the log says why once.

**What is looked at.** A structural change refreshes which joints are here. It examines only the
joints that are new, that wait for an end or that were written, and all of them when a body was
made or removed (`RigidBodyBinding::BodySetVersion`). Spawning something with no body examines no
settled joint.

**The order it is solved in** is that of the joints' persistent ids, and then of their entities for
any with none, however often one was made again. A joint made again takes a place the joints hold
among themselves, so a chain solves as it does on a fresh load. Each sync that made a joint
orders them again. Joints a game made through the facade keep their own places.

**Its ends pass through each other** unless `EndsCollide` is set. Two joints on one pair hold
them apart until both are gone, and neither undoes a game's own `ExcludePair`.

**Breaking.** `BreakForce` and `BreakTorque` at zero never break. One that breaks sets `Broken`,
which is saved, delivers `joint.broken` to its own entity's responses, and is not made again until
`Broken` is cleared. Its ends collide again. `BreakTold` is saved beside it and set once the event
has gone out, and cleared with `Broken`. So a break made where its zone did not step, such as one
a portal made, is told when the zone next steps, and a save restored onto a joint that told it
tells it no second time.

**From a level's logic.** `joint.set_motor` drives a hinge or a slider, in degrees or metres, and
`joint.position` reads one (`docs/reference/vocabulary.md`). Game code writes the component.

`joint.set_motor` writes the component, so a save keeps it. `joint.motor_hold` drives the joint only
while it is held: the binding keeps who holds it and never writes the component, so a save made
meanwhile keeps the joint's own motor. Several may hold one joint. The latest drives it, and when
that lets go the one before it does. A joint made again while held is driven as it is held. One whose
zone unloads is another entity when it comes back, and is driven by its own motor until it is held again.

**Portals.** A joint does not pass through a portal. When a relocation carries some of what a
joint ties and not the rest, the joint breaks. Both ends of one crossing together stay joined,
unless it has a place of its own: an end that is the world, or a pulley's wheels. Placing one end
somewhere else without a portal does not break it: the joint pulls the two together.

**Over a network** nothing of a joint travels, and the bodies it holds do ("Bodies on a client"). The
joint is made on the host alone, so a door that a lever drives there opens on every client.

Kyusu's side is in `docs/editor/level-design.md`, "Joints".

## Chains and ropes

A chain is bodies and joints and nothing else: each link a body, a ball joint between neighbours,
and a distance joint, the **tie**, from what holds the chain to what hangs on it. The engine has no
chain component. Kyusu's Chain tool places one (`docs/editor/level-design.md`, "Chains and ropes").

**Use at most 20 links, with the tie.** That holds a weight of 10 to 500 times a link's mass, still
or swinging. For a longer chain make the links longer, not more of them.

A joint solver passes the weight along one joint at a time, so a long chain under a heavy weight
does not finish in one step, and the joints stand open. The tie carries the weight in one joint.

Measured at 60 Hz and one collision step, with links of 0.2 m and 1 kg. "Still" is two seconds
after five to settle. "Swinging" is ten seconds after letting go at 60 degrees. Each figure is the
worst seen.

| Links | Tie | Weight to link | Still: stretch | Still: joint gap | Still: movement a tick | Swinging: stretch | Swinging: joint gap |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10 | yes | 100 | 0.00% | 0.01 mm | under 0.01 mm | 0.13% | 12 mm |
| 20 | yes | 10 | 0.00% | 0.4 mm | 0.01 mm | 0.11% | 17 mm |
| 20 | yes | 100 | 0.00% | 0.4 mm | 0.01 mm | 0.07% | 17 mm |
| 20 | yes | 500 | 0.00% | 0.4 mm | 0.01 mm | 0.06% | 17 mm |
| 30 | yes | 100 | 0.00% | 1.7 mm | 0.04 mm | 0.04% | 24 mm |
| 40 | yes | 100 | 0.00% | 3.2 mm | 0.05 mm | 0.04% | 63 mm |
| 60 | yes | 100 | 0.00% | 6.2 mm | 0.25 mm | 0.02% | 132 mm |
| 10 | no | 10 | 1.2% | 3 mm | 0.04 mm | 11% | 26 mm |
| 20 | no | 10 | 2.3% | 6 mm | 0.2 mm | 15% | 41 mm |
| 20 | no | 100 | 21% | 48 mm | 18 mm | comes apart | comes apart |

A fault counts as visible past these limits. At 2 m, in a 1080p view 90 degrees wide, a pixel is
about 2 mm.

- **Stretch:** 1% of the length.
- **Movement once settled:** 0.5 mm a tick, a quarter of a pixel.
- **Change of length while swinging:** about a pixel a tick. With the tie it is at most
  2.2 mm for a weight of 10 links or more.
- **Joint gap:** a tenth of a link, 20 mm here. Round ends 60 mm wide still overlap at that.

The joint gap while swinging is what sets the limit. It is 18 to 19 mm at 25 links and over 20 at
30, so 20 links leaves a little room.

- **Without the tie** even five links under ten times their mass stretch 11% when they swing.
- **A weight no heavier than a link** flicks about at the end, by up to 19 mm a tick at 20 links.
  It is not held badly. It is light.
- **The order the joints are solved in** makes no real difference.

**Grip on a chain** does less than on a single joint ("Grip"), since the solver passes friction along one joint at a time too.
Measured on ten links of 0.5 kg over 2 m with the tie, let go at 30 degrees, until they sleep:

| Grip | With nothing at the end | With 20 kg |
| --- | --- | --- |
| 0 | 94 s | 92 s |
| 0.5 | 20 s | 63 s |
| 1 | 16 s | 55 s |
| 2 | 22 s | 51 s |
| 5 | 29 s | 57 s |

So a tenth of the chain's kilograms times its metres is enough, and more is no better. A light chain with grip rests with
its links up to 17 degrees off straight. `docs/deferred.md`, "Grip on a chain", says what would do better.

`ChainLength.*` in `physics_tests` pins the 20-link case. `SENCHA_CHAIN_SWEEP_OUT=<file>` with
`--gtest_filter='ChainLengthSweep.*'` writes the whole sweep, in about two minutes.

## Bodies without an entity

A body made through `PhysicsWorld::AddBody` with no `UserData` belongs to no entity:
`UnpackEntity` reads the default, as it does anything with generation 0, as no entity.
Queries strike such a body and report `Hit` with an invalid entity; an overlap lists one
invalid entity for all of them; a character stands on it with no `Surface`; its contact
events name it by body id; and sensors pass it over, since an occurrence needs two
entities. `PhysicsQueryFilter::IgnoreEntities` never ignores it, even when a caller lists
an invalid entity.

Any number of bodies may be made from one `CollisionShapeHandle`. Each holds the shape
until it is removed, whatever happens to the others or to the handle.

## Saves

`RigidBody` is `Saved` (`docs/gameplay/saves.md`, "What a save holds of an
entity"): a level entity's patch keeps how its body differs from what the
level authored, its velocities and sleep included. A body code adds at its
defaults writes nothing. A dynamic body also holds its entity's placement, so
the patch keeps where it went (`docs/gameplay/saves.md`, "Placement"); a
kinematic body's transform is derived from whatever moves it and is not kept.

`PhysicsJoint` is `Saved` too: its motor, whether it is broken and told, and the poses of "Authored
joints" above. The poses are always new to the level, so every joint that has been stepped
writes a patch.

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

The contact listener is always installed and changes nothing the step computes: the
trace hash is the same with it as without.

`PhysicsWorld.TraceHashIsStable` runs a scripted scene for 600 ticks and hashes
every body's pose and velocities by their exact bits against one constant for every
platform. `JointTrace.HashIsStable` does the same for a scene with every kind of joint and
`VehicleTrace.HashIsStable` and `TrackedVehicleTrace.HashIsStable` for cars and a tank
(`docs/physics/vehicles.md`), and
`JointedDevice` stops a door, a lever, a pendulum, a pulley and a chain half way, by a save and by their
zone leaving, and finds each on its course again. Measured with `scripts/bench_sensors.sh` (profile preset, GCC 15, Core
i7-13620H, one pinned CPU), the switch costs nothing measurable here: the summed
`physics_and_sync_median` of all 26 cases went from 20.00 ms to 19.83 ms, and 2,048
moving bodies from 0.669 ms to 0.668 ms a tick. GCC already built Jolt without
contraction, so only Jolt's explicit fused instructions went. Jolt puts the cost at
about 8%, most of it MSVC leaving `/fp:fast`; the Windows cost is not yet measured.
