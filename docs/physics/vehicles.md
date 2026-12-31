# Vehicles

`PhysicsWorld::AddWheeledVehicle` and `AddTrackedVehicle` turn a dynamic body, the chassis, into a vehicle.
The wheels are not bodies: each is a cylinder cast down its suspension in every collision step, and the
spring pushes against what it meets and the tyre grips it. What is beside a wheel meets the chassis
("What the wheels meet"). `physics/VehicleTypes.h` has the facade's types.
A level makes one with a component ("Authoring one").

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

There are no anti-roll bars: nothing has needed one. A chassis balances at its shape's centre, which for a box
is higher than a real car's, and the test car on full lock at 70 km/h rolls over. Given a centre of mass 0.4 m
lower (`docs/physics/rigid-bodies.md`, "Centre of mass") it stays on its wheels.

## Authoring one

A `Vehicle` component (`physics/components/Vehicle.h`) on an entity with a `Collider` and a dynamic
`RigidBody` makes that body a chassis. It names a definition, a data asset of type `physics.vehicle`
(`physics/VehicleDefinition.h`), which many vehicles can share:

```json
{
  "type": "physics.vehicle",
  "version": 1,
  "data": {
    "wheeled": {
      "engine": { "max_torque": 500 },
      "axles": [
        { "forward": 1.4, "height": -0.2, "spacing": 1.6, "steer": 30 },
        { "forward": -1.4, "height": -0.2, "spacing": 1.6, "handbrake": 4000, "drive": {} }
      ]
    }
  }
}
```

```json
"Collider": { "shape": { "type": "box", "half_extents": [0.9, 0.3, 2.0] } },
"RigidBody": { "motion": "dynamic", "mass": 1500, "center_of_mass_offset": [0, -0.4, 0] },
"Vehicle": { "definition": "asset://vehicles/car.sdata" }
```

Where an axle or the tracks are (`forward`, `height`, `spacing`) has to be written. Every other number left
out has the default of the facade's description, and angles are in degrees. An axle whose `spacing` is 0 is
one wheel in the middle, and the engine turns the axles that have a `drive`. A tank has
`tracked` in place of `wheeled`:

```json
"tracked": { "tracks": { "height": -0.2, "spacing": 1.6, "wheels": [1.5, 0.5, -0.5, -1.5] } }
```

The wheels are numbered in the order written, the left one of an axle before its right one, and for
tracks all of the left one's first.

Definitions are in metres whatever the entity's scale. One that could be no vehicle does not load.
A `Vehicle` brings two components with it:

| Component | Holds |
|---|---|
| `VehicleControls` | what drives it. Whatever drives it writes it each tick, and a level can author it: a car to be parked wants `"handbrake": 1` |
| `VehicleState` | the facade's `SavedVehicleState` after the last step ("Saving one") |

`VehicleBinding` (`physics/VehicleBinding.h`), which `PhysicsStepSystem` owns, makes the vehicle once its
body is here, gives it its controls before each step and reads it after. When the body is made again, the
component names another definition or the definition is edited, it makes the vehicle again and it goes on as
it was. One made again starts awake, a parked one out of a save too, and soon sleeps again.

The physics log says once of a vehicle that it is not made, and why, and that one `starts afresh` when its
definition no longer fits the state it was left in: a gear that is gone, for example.

`vehicle.speed`, `vehicle.gear` and `vehicle.engine_speed` (`physics/VehicleVerbs.h`) answer
authored data, such as a dashboard.

One that has rolled over stays so. `vehicle.flip_upright {vehicle}` tosses it just high enough to turn over
in the air and land on its wheels, and `vehicle.lean {vehicle}` tells in degrees how far it is from upright,
so that Use on an overturned car can flip it and on any other get in:

```json
"flip": {"on": "interact.use", "cooldown": 1.5, "sequence": {
  "conditions": [{"query": "vehicle.lean", "arguments": {"vehicle": {"port": "self"}},
                  "require": {"min": 60}}],
  "commands": [{"verb": "vehicle.flip_upright", "arguments": {"vehicle": {"port": "self"}}}]}}
```

### Drawing the wheels

A direct child of the vehicle with a `VehicleWheelVisual` is put where the wheel it numbers is after each
step, and drawn between ticks as its chassis is. Its own position and rotation are overwritten, so a mesh
whose axle is not along X goes on a child of its own. A wheel that turns more than half a turn a tick, over
about 56 m/s for one of 0.3 m, is drawn as turning the shorter way round.

```json
"VehicleWheelVisual": { "wheel": 0 }
```

The physics log says once of one whose parent is no vehicle, or has no wheel of its number.

## Driving one

`ApplyVehicleControls` is the only way to drive one. It takes a tick's `VehicleControls`, and they stand
until others are given. The server, a game of one player and a predicting client all call it.

A character drives one from a seat, and is under its gravity while it sits there (`docs/gameplay/seats.md`, "Whose
gravity"). Anything else that drives writes the
vehicle's `VehicleControls`.

- Throttle runs from -1, backward, to 1, forward. Against the way the vehicle rolls it brakes until the
  vehicle stands, and then drives. A vehicle in gear that rolls back down a slope goes on pulling.
- Which way it rolls, and `VehicleReading::ForwardSpeed`, are over what its wheels stand on. A car on a
  moving deck stands still.
- Wheels steer by `MaxSteer`. Tracks steer by running the inner one slower, and steered alone below 1 m/s
  they turn on the spot at up to `PivotSpeed`. Their handbrake is their brake.
- A control out of range is held to it, and one that is no number is zero.

A vehicle sleeps once it stands, its engine idles and no throttle is given. Different controls wake it and
the same ones again do not, so one parked on its handbrake sleeps. It also wakes when what it stands on
moves, is set elsewhere or goes, or something that moves comes under a wheel. There is no way yet to keep
one awake, which predicting the one a client drives will need (`docs/plans/physics-overhaul.md`, section 12).

`ReadVehicle` gives each wheel's pose in the chassis's space and what it stands on, the engine's speed,
the gear and the forward speed, all as the last step left them.

On a client a vehicle's chassis is followed (`docs/physics/rigid-bodies.md`, "Bodies on a client") and no vehicle is
made of it, so its wheels do not turn there yet.

## What the wheels meet

What the chassis meets: the wheel casts ask the chassis's object layer and the same
`BodyPairFilter::CanCollide` the step asks, so channels, excluded pairs and static collision sources
(`docs/physics/rigid-bodies.md`) have one rule each. A change counts from the next step on.

So the wheels pass through what a joint ties the chassis to, as a joint's ends pass through each other.
That suits a hitch, whose bar and trailer must not lift the car. A car strapped to a trailer it stands on
wants the joint's `EndsCollide`, or its wheels hang through the bed.

A wheel stands on what is within 55 degrees of level to the car, so it climbs a kerb and is not put up by
the side of what it runs into. What the car leans by counts: one that leans 30 degrees still does not stand
on the wall beside it, and one drives round a loop.

What stops a wheel from going through a wall is its chassis. While a body is a vehicle's chassis, its shape has
a solid cylinder for each wheel, where the wheel is with its suspension pushed up as far as it goes and 3 cm
above that. So a wall, a post or another car meets the wheels, rays and characters do too, and
`GetLocalBounds` takes them in. The ground and a kerb lower than what is left of the travel pass under them.
They do not steer, they rub as the chassis does, and they change neither its mass nor its balance.

At an opening a wheel stands on nothing that moves behind the wall, as the chassis meets nothing there
(`BodyPairFilters::AreApartAt`).

What a wheel stands on is not a contact: it makes no `ContactEvent` and the contact predicate is not asked.
The wheels push on what they stand on.

## Gravity

A vehicle falls as its chassis does, by the chassis's gravity scale and along its own up (`docs/physics/rigid-bodies.md`,
"A body's own gravity"). Upright is against that, for `MaxLean`, `vehicle.lean` and `vehicle.flip_upright` alike. Where nothing falls, in a world without gravity or with a scale of 0, nothing is upright and
`MaxLean` holds nothing.

## Saving one

`SaveVehicleState` and `RestoreVehicleState` carry all that the next step takes from the last, besides the
chassis's pose and velocities and the controls: 244 bytes. Two worlds given the same of each, on open ground,
stay together to the last bit while the vehicle is awake in both. Restoring one wakes it. `VehicleStateOn.TwoWorldsDrivenAlikeFromItStayTogether` starts from nine
moments of a drive, such as a landing and a gear change, in a world with other bodies in it, and finds
them 0 m apart after ten seconds. `VehicleState` holds it, so a save and a zone that leaves and returns
drive on the same way (`AuthoredVehicleOf.ASaveMidDriveDrivesOnToTheLastBit`). One asleep keeps what it
fell asleep with.

- A world that has never stepped does as well as any to restore into.
- What the chassis itself was touching is not in it.
- A chassis with its centre of mass off its shape's is saved by its origin, and the two round apart in the
  last bit. Such a car was within 2 mm of the one saved two seconds later.
- A state with a gear the vehicle has not, a number that is none or a lean axis that is no direction is
  refused and changes nothing.

## Cost

`VehicleBench` steps cars and tanks on an uneven mesh floor of 80,000 triangles, circling at 5 m/s or parked
and asleep (the `profile` preset, which the JSON calls `release-codegen` as it does every optimized build;
GCC 15, Core i7-13620H, one pinned CPU). Milliseconds a step, with one `ReadVehicle` for each driving car to
steer it by, the fastest of six runs' medians:

| | none | 1 | 20 |
|---|---|---|---|
| cars, driving | 0.001 | 0.012 | 0.196 |
| cars, parked | 0.001 | 0.007 | 0.104 |
| tanks of eight wheels, driving | 0.001 | 0.019 | 0.367 |
| tanks, parked | 0.001 | 0.011 | 0.184 |

That is some 10 microseconds a car and 18 a tank. What is left of it asleep is the wheel casts, which are
how a parked car notices what comes under it. Saving a car's state takes 0.2 microseconds and restoring it
0.4. One of the runs is `docs/physics/benchmarks/vehicles.json`; `SENCHA_VEHICLE_BENCH_OUT` names the file
`physics_tests --gtest_filter=VehicleBench.Generate` writes.

Those times are from before the wheels were solid. Counted in user instructions with twenty vehicles, solid
wheels add 13% to the step of driving cars and 7% to that of tanks, about a microsecond a vehicle, and under 1%
to parked ones.

## Inside

`DrivenVehicle` (`engine/src/physics/DrivenVehicle.h`) is the backend's vehicle constraint with the rules
above, and `VehicleDrive` the one part that differs between wheels and tracks. The casts run in every
collision step, awake or asleep: the backend would otherwise stagger them by body id, which differs
between two worlds. `VehicleStateStream.cpp` reads and writes the backend's own state stream, since the
impulses and timers have no other way in or out. It does not compile against another version of the backend
until someone has read that stream again, and a debug build asserts if its length no longer fits.

Vehicles are solved before joints and joints before driven poses, whichever was made first, and each kind in
the order made or as `OrderConstraints` gives. What is solved last is what comes true: a hitch holds whatever
the wheels pull.
