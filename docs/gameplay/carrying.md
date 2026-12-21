# Carrying

A character takes up a dynamic body and carries it in front of its aim, on a spring. The
body still collides, so a wall stops it and it pushes what it meets. The engine holds the
body. A game says what can be taken and which key takes it.

Nothing of this is added to an entity until it first takes something.

## The component

`BodyCarry` (`carry/BodyCarry.h`) is on the carrier. `carry.take` adds it, and it stays, empty,
after a drop. It is not `Held` (`docs/gameplay/held-records.md`), which is an inventory's record
of what it holds in a numbered slot and has no body in the world.

| Field | Holds |
|---|---|
| `body` | what is carried (`PersistableRef`); none when nothing is |
| `turn` | the body's turn from the carrier's heading when it was taken |
| `distance` | metres from the aim to the near side of the body |
| `frequency`, `damping` | the spring |
| `max_force`, `max_torque` | the most it pulls and turns with |
| `break_distance` | how far from where it is held the body may stay |

`BodyCarrySystem` (`carry/BodyCarrySystem.h`) makes a driven pose of each component
(`docs/physics/rigid-bodies.md`, "Driven poses"), as joints are made of `PhysicsJoint`. With
nobody carrying, it finds no component and does nothing.

## Verbs, queries and the event

| Name | Kind | Does |
|---|---|---|
| `carry.take {carrier, body, distance = 1, frequency = 5, damping = 1, max_force = 1500, max_torque = 200, break_distance = 1, heaviest_mass = 100, reach = 3}` | verb, authority only | takes the body up |
| `carry.drop {carrier, throw_speed = 0}` | verb, authority only | lets it go; a throw adds that speed along the aim |
| `carry.carrying {carrier}` | query | whether it carries anything |
| `carry.body {carrier}` | query | what it carries; no answer when that is nothing |
| `carry.ended {carrier, body, reason}` | event | a carry ended without `carry.drop` |

`carry.take` refuses, in this order:

- `not_dynamic`: the body has no `RigidBody`, or not a dynamic one.
- `already_carrying`: the carrier has something.
- `already_carried`: someone else has the body.
- `in_chain`: the carrier is itself carried, or the body carries something. Carries make no chain
  and no ring.
- `stood_on`: the carrier stands on it.
- `too_heavy`: it weighs more than `heaviest_mass`.
- `out_of_reach`: its nearest side is further than `reach` from the carrier's aim, in a straight
  line. Walls between are not looked at. `interact.use` does look, so a game that takes through it
  cannot reach through a wall.

`carry.drop` refuses `not_carrying`.

## One key to pick up and put down

The ability on the key uses what is looked at, or drops what is carried. The order matters: `use`
comes first, so the press that drops does not also take the thing up again.

```json
{
  "input_default": {"action": "use"},
  "prediction": "none",
  "phases": [{
    "key": "use", "name": "Use or drop",
    "enter": [
      {"key": "use", "op": "invoke", "verb": "interact.use",
       "when": {"key": "free", "not": {"key": "carrying", "query":
         {"name": "carry.carrying", "arguments": {"carrier": {"port": "actor"}}}}},
       "arguments": {"activator": {"port": "actor"}, "range": {"const": 2.5}}},
      {"key": "drop", "op": "invoke", "verb": "carry.drop",
       "when": {"key": "full", "query":
         {"name": "carry.carrying", "arguments": {"carrier": {"port": "actor"}}}},
       "arguments": {"carrier": {"port": "actor"}}}
    ],
    "then": [{"key": "done", "to": "end"}]
  }]
}
```

The prop's `Responses`:

```json
{
  "pick_up": {"on": "interact.use", "sequence": {"conditions": [], "commands": [
    {"verb": "carry.take",
     "arguments": {"carrier": {"port": "activator"}, "body": {"port": "self"}}}]}}
}
```

`CarryUse.OneKeyPicksAPropUpAndPutsItDownFromDataAlone` runs these two.

## Where it is held

In front of the carrier's `Aim` (`controller/Aim.h`), at `distance` plus how far the body reaches
toward the carrier. A big crate is so held further out than a small one. Looking down counts to 45
degrees and up to 70, so the body is not pulled through the carrier's feet or over its head. The
body turns with the carrier's yaw and does not tilt with its pitch.

The held point comes round with the aim no faster than `max_force` can bring that mass along the
arc (`SwingLimitsOf`). Asked for more, a body would leave along the tangent and swing out. So a
light load keeps up with the look and a heavy one comes round after it, at the same distance. One
left too far behind is let go ("How it ends").

The body goes with its carrier. When the carrier starts, stops or jumps, the body is given the same
change of speed, whatever it weighs, and the spring only brings back what has come off. A body that
something holds still is given nothing, so stopping does not throw back what a wall has stopped.

It is held from the carrier's `AimOrigin`, so it goes down and up with a carrier that crouches
(`docs/gameplay/movement.md`, "Crouching"). It follows that, and a step up, no faster than
`max_force` can bring it and stop it again, so a heavy one comes after and none goes past.

Characters move after the physics step, so the target is where the carrier will be when the step
ends, going by the velocity it is about to move at less what stopped it last tick. A carrier that is
not a character is taken to go on as it last did.

With the defaults a body rests 1 cm below its target. That is what its weight stretches the
spring, whatever it weighs. Measured at 60 ticks a second with one collision step:

| Crate | Taken from the floor, settled in | Starting or stopping a walk at 5 m/s at once | Crouching by 60 cm in 0.15 s | Turning 180 degrees in 0.3 s, standing or walking |
|---|---|---|---|---|
| 5 kg, 30 cm | 0.22 s | stays in place | stays in place | 0.33 s |
| 30 kg, 50 cm | 0.32 s | stays in place | 0.25 s | 0.80 s |
| 80 kg, 70 cm | 0.57 s | stays in place | 0.55 s | let go |

Each time is until it stays within 5 cm of where it rests, counted from the start of the move.
Through a turn that does not let go of it, each keeps its distance from the carrier and stops at the
end of the turn.

## What it meets

Everything but its carrier. The two pass through each other, so the body never pushes the carrier
and the carrier cannot stand on it. After a drop they still do until they are 2 cm apart, so letting
go launches neither. Other characters meet it.

A carrier's character body is made again when its controller comes back or its zone does. The system
makes the new one before that tick's step, and passes it through the carried body from its first
move, and a drop made in the same tick is kept apart at the new body, not the old.

It can still lift its carrier through something else: a carrier that stands on a plank resting on
the carried body rises with it.

`max_force` is what keeps it from shoving heavy things or pressing through. A body is swept unless
it is authored otherwise (`docs/physics/rigid-bodies.md`, "Motion quality"), so neither turning
quickly nor letting go at speed puts it through a wall.

## How it ends

`carry.drop` ends it silently. Otherwise the carrier's component is emptied, the driven pose is
removed, the body keeps its motion, and `carry.ended` goes to the responses of both:

| What happens | `reason` |
|---|---|
| the body is further than `break_distance` from where the aim asks for it, for half a second (`BodyCarrySystem::BreakDelay`) | `too_far` |
| either is moved by a portal, `RelocateEntity` or a history snap (its `RelocationSerial` advances) | `parted` |
| either one's zone leaves the physics or is unloaded | `parted`; only what stays is told, and the zone's kept state holds no carry |
| either is removed | `gone`, told to the one that is left |
| the body is no longer dynamic, loses its collider or is made again | `gone` |
| data asks for what cannot stand (see "Data that cannot be carried") | `gone` |

- **Too far** is measured from where the carrier looks, not from the held point still on its way
  there, so turning away from a heavy body faster than it can come round lets go of it. One just
  taken may start further off than that, and has until it stops coming nearer. With the defaults,
  standing:

  | Crate | Let go by a half turn in | Kept through one in |
  |---|---|---|
  | 5 kg | no turn | 0.3 s |
  | 30 kg | 0.25 s | 0.3 s |
  | 80 kg | 0.8 s | 1 s |
  | 100 kg | 1 s | 1.2 s |

  A quarter turn lets go only of the 100 kg one, in 0.1 s or less.
- **A carrier that dies** and stays in the world still carries, because what death is belongs to the
  game. Call `carry.drop` where the game handles it. Removing the entity ends the carry.
- **Portals.** A body does not go through with its carrier. It drops on the side it is on. Nor can one be taken or
  held through a portal. Both are planned: `docs/plans/physics-overhaul.md`, 6e and 6f.
- **`reason`** can be passed to a command, and no response condition can test it yet
  (`docs/deferred.md`, "Testing a choice in a response's condition").

## Data that cannot be carried

A `BodyCarry` can come from a level or a save, not only from `carry.take`, and then nothing has
judged it. Each tick, before anything is held, `BodyCarrySystem` ends what cannot stand: it
empties the component, and tells both as `gone`, once.

- The body is not dynamic, or the spring cannot be made: a frequency that is not above zero or not
  a number, a negative limit, or a distance, damping or turn that is not a number.
- Two carriers name one body, a carrier is itself named as a body, or a body names a carrier. Of
  two in the way of each other, the one whose carrier id is later ends, so the earlier keeps its
  body however the components were stored.

A body that is not here yet, because its zone is away or its collider is not made, is waited for.

## Saves

`BodyCarry` is saved, as the carrier's look and velocity are. After a load the body is taken up
again as soon as it is there, with the turn and tuning it had. Until then the carrier carries
nothing that a query would name. Two things are not
saved. How far a swing had come: a body saved behind its carrier goes straight to where the carrier
looks. And that two are still passing through each other after a drop: a game saved in that moment
loads with them overlapping, and they are pushed apart.

## Multiplayer

Carrying is the server's. Both verbs are refused on a client, and `BodyCarry` is not replicated, so
the queries answer "nothing" there. Nor does the server tell clients how a body moves yet (Stage 4
of `docs/plans/physics-overhaul.md`). A client simulates its own copy of a level's crate, so there it
stays where it lay and is still solid, while the server carries it.
