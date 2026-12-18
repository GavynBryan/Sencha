# Vehicles

`PhysicsWorld::AddWheeledVehicle` and `AddTrackedVehicle` turn a dynamic body, the chassis, into a vehicle.
The wheels are not bodies: each is a cylinder cast down its suspension in every collision step, and the
spring pushes against what it meets and the tyre grips it. There is no component for one yet; this is
the physics facade alone (`physics/VehicleTypes.h`).

A chassis goes toward its `Vec3d::Forward()` and stands along its `Vec3d::Up()`. A vehicle is named
by a `PhysicsConstraintId`, goes with its chassis, and is taken off it by `RemoveConstraint`.

## What one is made of

`WheeledVehicleDesc` has one to eight wheels, an engine, gears, and differentials that say which wheels
the engine turns. `TrackedVehicleDesc` has two tracks with as many wheels between them, an engine and
gears. The defaults suit a chassis of about 1,500 kg; a wheel needs its place, and a differential its
wheels.

| Part | Worth knowing |
|---|---|
| `VehicleSuspension` | a frequency and a damping ratio, so a heavier chassis needs no other numbers |
| `TyreGrip` | friction over slip, along the wheel and across it. The step takes the square root of it times the ground's friction, and a surface has 0.2 unless it says otherwise, on which any car slides |
| `VehicleGearsDesc` | it changes gear by itself, with no drive for `ShiftSeconds` |
| `VehicleTrackDesc` | turns all its wheels at one rim speed, with the same grip at any slip |
| `MaxLean` | how far it may tip from upright. No limit by default, and then it can roll over |

`FaultOf` (`physics/VehicleFaults.h`) says what makes a description one of no vehicle, and
`CanCarryVehicle` whether a body can have one. Either kind is refused with an assert.

Eight wheels are `kMaxVehicleWheels`. What is saved of a vehicle has a fixed size, as predicted state
may not be a list, and each wheel adds 24 bytes to it. Eight is a lorry of four axles, or a tank with
four wheels a side.

There are no anti-roll bars: nothing has needed one. A chassis's centre of mass is its shape's, which for
a box is higher than a real car's, so the test car on full lock at 70 km/h rolls over.

## Driving one

`ApplyVehicleControls` is the only way to drive one. It takes a tick's `VehicleControls`, and they stand
until others are given. The server, a game of one player and a predicting client all call it.

- Throttle runs from -1, backward, to 1, forward. Against the way the vehicle rolls it brakes until the
  vehicle stands, and then drives. A vehicle in gear that rolls back down a slope goes on pulling.
- Which way it rolls, and `VehicleReading::ForwardSpeed`, are over what its wheels stand on. A car on a
  moving deck stands still.
- Wheels steer by `MaxSteer`. Tracks steer by running the inner one slower, and steered alone below 1 m/s
  they turn on the spot at up to `PivotSpeed`. Their handbrake is their brake.
- A control out of range is held to it, and one that is no number is zero.

A vehicle sleeps once it stands, its engine idles and no throttle is given. Different controls wake it and
the same ones again do not, so one parked on its handbrake sleeps. It also wakes when what it stands on
moves or goes, or something else comes under a wheel.

`ReadVehicle` gives each wheel's pose in the chassis's space and what it stands on, the engine's speed,
the gear and the forward speed, all as the last step left them.

## What the wheels meet

What the chassis meets: the wheel casts ask the chassis's object layer and the same
`BodyPairFilter::CanCollide` the step asks, so channels, excluded pairs and static collision sources
(`docs/physics/rigid-bodies.md`) have one rule each. A change counts from the next step on.

A wheel's touch is not a contact: it makes no `ContactEvent` and the contact predicate is not asked.
The wheels push on what they stand on.

## Gravity

A vehicle falls with the world's gravity times its chassis's gravity scale, and upright, for `MaxLean`, is
against that. In no gravity upright stays as it last was.

## Saving one

`SaveVehicleState` and `RestoreVehicleState` carry all that the next step takes from the last, besides the
chassis's pose and velocities and the controls: 244 bytes. Two worlds given the same of each, on open ground,
stay together to the last bit. `VehicleStateOn.TwoWorldsDrivenAlikeFromItStayTogether` starts from nine
moments of a drive, such as a landing and a gear change, in a world with other bodies in it, and finds
them 0 m apart after ten seconds.

- A world takes its first step without any of the last one's impulses. A vehicle restored into one that
  has never stepped was up to 0.3 mm off after six steps, and up to 0.4 m within ten seconds.
  Step a new world once before restoring into it.
- What the chassis itself was touching is not in it.
- A state with a gear the vehicle has not, or a number that is none, is refused and changes nothing.

## Inside

`DrivenVehicle` (`engine/src/physics/DrivenVehicle.h`) is the backend's vehicle constraint with the rules
above, and `VehicleDrive` the one part that differs between wheels and tracks. The casts run in every
collision step, awake or asleep: the backend would otherwise stagger them by body id, which differs
between two worlds. `VehicleStateStream.cpp` reads and writes the backend's own state stream, since the
impulses and timers have no other way in or out; a debug build asserts if its length no longer fits.

Vehicles are solved before joints and joints before driven poses, each kind in the order made or as
`OrderConstraints` gives.
