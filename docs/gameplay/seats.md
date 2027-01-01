# Seats

A character sits down in a vehicle, drives it from the driving seat, and gets out beside it. The
engine keeps whoever sits in place and passes the driver's input on. A game says which key gets in
and out, which actions drive, and what the camera does.

Whoever sits is still in control of their own body: it keeps its health, weapons, look and abilities,
and the vehicle belongs to no one. Nothing of this is on a character until it first sits.

## A seat

`Seat` (`seat/Seat.h`) goes on a child of the vehicle, placed where the middle of whoever sits should
be and turned the way they should face. It need not be a vehicle: a seat with no parent is a chair.

| Field | Holds |
|---|---|
| `drives` | whether whoever sits here drives the vehicle |
| `exit` | where they get out, from the seat and turned with it; 1.5 m to the left by default |

A seat belongs to the nearest entity from itself up that has a solid collider (`HostOf`,
`seat/SeatRelations.h`). That is what `seat.enter` finds its seats by, what is driven, and what they
get out beside.

## Getting in and out

| Name | Kind | Does |
|---|---|---|
| `seat.enter {occupant, seat}` | verb, authority only | sits a character down, facing as the seat does by the end of the tick |
| `seat.leave {occupant}` | verb, authority only | puts them beside the vehicle, at the speed it goes |
| `seat.seated {occupant}` | query | whether it sits |

`seat` is a seat, or the vehicle it is in. Then it is a free seat of the vehicle, one that drives
first and then the one nearest to the character.

- `seat.enter` refuses `not_character` (it has no `CharacterMovement` and `CharacterController`),
  `already_seated`, `no_seat` and `taken`.
- `seat.leave` refuses `not_seated` and `no_room`.

Getting out tries the seat's `exit`, then beside each side of the vehicle, the nearest first, and then
on top of it, by their own up. It takes the first that has room for the whole character, and to which nothing but the
vehicle is in the way, so no one gets out through a thin wall. Where a slope or a kerb would be at
their feet they stand as much higher. Where nothing has room, they stay in. The sides are the vehicle's own: one that
lies on its side has one of them under it.

The same key gets in and out: on the pawn, an ability that leaves when `seat.seated` and otherwise
uses what is looked at, and on the vehicle a response.

```json
{"key": "leave", "op": "invoke", "verb": "seat.leave",
 "when": {"key": "sitting", "query":
   {"name": "seat.seated", "arguments": {"occupant": {"port": "actor"}}}},
 "arguments": {"occupant": {"port": "actor"}}}
```

```json
{
  "get_in": {"on": "interact.use", "sequence": {"conditions": [], "commands": [
    {"verb": "seat.enter",
     "arguments": {"occupant": {"port": "activator"}, "seat": {"port": "self"}}}]}}
}
```

Put the branch that uses before the one that leaves, or the press that leaves gets back in.

## While seated

`SeatOccupancy` is on the character, and is the only record of who sits where. `SeatSystem`
(`seat/SeatSystem.h`) reads it each tick:

- The character is in the `movement.mode.seated` locomotion mode. Its tag is how abilities, animation
  and movement profiles know (`docs/gameplay/movement.md`, "Modes").
- `CharacterMoverSuspended` keeps its mover from walking, falling or pushing. Its body still goes with
  it, so shots and triggers find it there, and other characters pass through it.
- After the physics step its middle is put at the seat, and its velocity is the seat's. A body without
  `AimFacing` faces the way the seat does.
- As it sits down its look is turned to the way the seat faces, level. One that a save had in the seat looks as it did.
- Its look turns as the seat turns about its own up. Pitch and roll are the camera's to add.
- It sits upright, by its own up: one that was crouching stands up in the seat, whatever is over it.

## Whose gravity

Whoever sits in something that falls is under its gravity (`docs/physics/rigid-bodies.md`, "An entity's own
gravity"). Its down is their down: in a car that stands on a wall they sit upright in it, and get out onto the wall.
They keep that gravity when they get out, whatever becomes of the vehicle's.

- **What falls** is the nearest `RigidBody` from the seat up, if it is dynamic (`FallingBodyUnder`). It falls by its
  root's `GravityFrame`. A chair, a bench and a lift, which is moved and does not fall, leave whoever sits on them
  their own.
- **When.** `SeatSystem` gives it as it puts them in the seat, in the tick they sit down and in each that finds them
  falling another way (`TakeVehiclesGravity`). So everyone in a vehicle agrees with it and with each other at the end of
  every tick, though its gravity turns while they sit. The cause it is given with is `seat`, and names the seat.
  It turns the frame a character always has (`SetGravityFrame`). A carry gives its gravity to a body that may have no
  frame yet, and so goes by `InheritGravityFrame`, which adds one.
- **What they see then.** The look is measured in their gravity, so it is measured afresh: their up is tipped onto
  the new one by the shortest way, and the look with it. In that tick the vehicle still lies as it lay,
  so a camera that leans with it shows the same picture as before. Sitting down is a jump of the view already, to the
  seat and to the way it faces.
- **Through a link** each takes the link's gravity as their own seat goes through, which comes to the vehicle's own
  past it. One past the opening is given the vehicle's gravity as it is there (`VehicleGravityToOccupant`).
- **Only the authority gives it.** On any other machine it arrives with the character.

## Driving

Whoever is in a seat that `drives` gives the vehicle its `VehicleControls` each tick, made of their own
input by `VehicleControlsFrom` (`seat/SeatDriving.h`). A game names the actions once:

```cpp
world.SetResource(VehicleInputActions{ .Drive = move, .Handbrake = jump });
```

Only a character that some input steers (`InputActionSourceRef`) drives by it. An AI in the seat writes
`VehicleControls` itself, and so may anything that drives a vehicle no one sits in. When whoever drove
gets out, dies, loses control or has their time stopped, the handbrake goes on and everything else off.

## Through a link

A vehicle goes through a link when its centre of mass passes the plane (`docs/zone/links.md`, "Bodies"). Whoever
sits in it goes through when their own seat does, which in a long one is well before or after. So nobody is ever
behind the wall an opening is in: what they see, what they shoot at and the zone they are in are those of
the side they are on.

`SeatSystem::FollowThroughLinks` does it, after the bodies have crossed. It keeps, of each who sits, whether an
opening lies between the middle of the vehicle and their seat. When that changes, or the vehicle crosses, it works
out which way they went, and takes them through as a character: the same admission, zone, aim and `link.crossed`.
The way back out of a one-way link is open to them for as long as the vehicle is partway through it.

`VehicleSpaceToOccupant` (`seat/SeatsThroughLinks.h`) takes a place in the vehicle to where it is for one who sits
in it. It is the identity but for those past the opening. Use it for anything drawn or measured from the seat
for them, such as how far the car leans.

Through a link that carries gravity they are turned with the car, and see nothing tilt. Through one that leaves it as it
was they keep their up, whatever the link turns, and the car comes out turned whole.

An opening that would not take one of them now, for whatever reason, is a wall to the vehicle, so driving puts
nobody out of their seat.

Getting out partway through, each gets out on their own side. A place past the opening is not tried.

## How it ends

`seat.leave`, or by itself, and then the character is on foot where it is:

- The seat or the vehicle is removed, or its zone is unloaded.
- A teleport or a history snap moves either (`RelocationSerial`). Going through a link in the vehicle does
  not count.
- The link they are partway through goes, with them on one side and the middle of the vehicle on the other.
- Data put two in one seat: the one whose entity id is later gets up.

Removing the component does the same. Where the vehicle is still there, it pushes them out of it. Death is the game's: one that dies and stays in the world sits on until `seat.leave`.

## Saves

`SeatOccupancy` is saved, so a game saved at the wheel loads at the wheel, and drives on. One whose seat
is not there yet waits for it without falling, and can get up. A save made for arriving in another level
leaves it out, with the rest of how the body was moving.

## Multiplayer

Sitting is the server's, and not replicated yet. How a client drives is planned in
`docs/plans/physics-overhaul.md`, Stage 8. The gravity a seat gives is replicated as every character's is, so a client
sees whoever sits standing along it, and never works it out itself.
