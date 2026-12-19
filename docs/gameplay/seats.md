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
| `seat.enter {occupant, seat}` | verb, authority only | sits a character down, facing the way the seat does |
| `seat.leave {occupant}` | verb, authority only | puts them beside the vehicle, at the speed it goes |
| `seat.seated {occupant}` | query | whether it sits |

`seat` is a seat, or the vehicle it is in. Then it is a free seat of the vehicle, one that drives
first and then the one nearest to the character.

- `seat.enter` refuses `not_character` (it has no `CharacterMovement` and `CharacterController`),
  `already_seated`, `no_seat` and `taken`.
- `seat.leave` refuses `not_seated` and `no_room`.

Getting out tries the seat's `exit`, then beside each side of the vehicle, the nearest first, and then
on top of it. It takes the first that has room for the whole character, and to which nothing but the
vehicle is in the way, so no one gets out through a thin wall. Where a slope or a kerb would be at
their feet they stand as much higher. Where nothing has room, they stay in.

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
  it, so shots and triggers find it there.
- After the physics step its middle is put at the seat, and its velocity is the seat's. A body without
  `AimFacing` is turned as the seat is.
- Its look turns as the seat turns about world up. Pitch and roll are the camera's to add.
- It sits upright: one that was crouching stands up in the seat, whatever is over it.

## Driving

Whoever is in a seat that `drives` gives the vehicle its `VehicleControls` each tick, made of their own
input by `VehicleControlsFrom` (`seat/SeatDriving.h`). A game names the actions once:

```cpp
world.SetResource(VehicleInputActions{ .Drive = move, .Handbrake = jump });
```

Only a character that some input steers (`InputActionSourceRef`) drives by it. An AI in the seat writes
`VehicleControls` itself, and so may anything that drives a vehicle no one sits in. When whoever drove
gets out, dies or loses control, the handbrake goes on and everything else off.

## How it ends

`seat.leave`, or by itself, and then the character is on foot where it is:

- The seat or the vehicle is removed, or its zone is unloaded.
- A portal, a teleport or a history snap moves one and not the other (`RelocationSerial`). Going
  through a portal in a vehicle comes with 7d of `docs/plans/physics-overhaul.md`.
- Data put two in one seat: the one whose entity id is later gets up.

Removing the component does the same, and may leave them inside the vehicle, which then pushes them
out. Death is the game's: one that dies and stays in the world sits on until `seat.leave`.

## Saves

`SeatOccupancy` is saved, so a game saved at the wheel loads at the wheel, and drives on. One whose seat
is not there yet waits for it without falling, and can get up. A save made for arriving in another level
leaves it out, with the rest of how the body was moving.

## Multiplayer

Sitting is the server's, and not replicated yet. How a client drives is planned in
`docs/plans/physics-overhaul.md`, Stage 8.
