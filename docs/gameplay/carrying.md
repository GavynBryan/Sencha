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
| `turn` | the body's turn from the carrier's heading when it was taken, in the carrier's gravity frame |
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
- `is_debris`: each machine simulates its own (`docs/physics/rigid-bodies.md`, "Debris").
- `already_carrying`: the carrier has something.
- `already_carried`: someone else has the body.
- `in_chain`: the carrier is itself carried, or the body carries something. Carries make no chain
  and no ring.
- `stood_on`: the carrier stands on it.
- `too_heavy`: it weighs more than `heaviest_mass`.
- `out_of_reach`: its nearest side is further than `reach` from the carrier's aim, the straight way
  or through one active link a traveller may enter: the way the aim meets the body. Where the aim does
  not meet it, whichever is shorter; through a link, the line from the aim to the body's middle then has
  to pass the opening from in front, grown by its bounding radius, and walls between are not looked at. `interact.use` does look, so a game
  that takes through it cannot reach through a wall.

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
degrees and up to 70, both from the carrier's own level, so the body is not pulled through the carrier's
feet or over its head. The body turns with the carrier's yaw, about the carrier's up, and does not tilt
with its pitch.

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

## Whose gravity

A hold is measured in the carrier's gravity frame (`docs/physics/rigid-bodies.md`, "An entity's own gravity"),
as its look is. So on a wall a crate is held level with the feet that stand there, and follows the aim along
the wall as it does along a floor. `BodyCarrySystem` takes the frame once a tick for each hold, and all that
is worked out in that tick goes by it (`CarryHold.h`).

What is taken up falls the way its carrier does from then on. The root of the body's entity is given the carrier's
gravity (`InheritGravityFrame`), since a body falls by its root's. Held through a link, it is given that gravity as
the link leaves it (`GravityFramePast`). A crate taken off the floor by someone on a wall is so held, and falls to
the wall when it is let go.

- **When.** Before the physics step of the first tick it is held, and of each tick that finds it falling another way.
  So a body whose gravity something else turns while it is held is turned back.
- **Letting go changes nothing.** It goes on falling the way it did, whatever its carrier's gravity does then.
- **A carrier whose gravity turns where it stands** keeps hold. The held point starts from where it was in the World
  and comes round to the aim as quickly as after any turn of the look ("Where it is held"), so the body is not thrown.
  One too heavy to come round in time is let go as `too_far`.
- **Through a link** the hold reads what the crossing left the carrier with, and not the link's setting ("Through a link").
- **On a client** the frame arrives with the body (`GravityFrame` is replicated). Only the machine that holds it gives one.
- **`max_force` is along the carrier's own axes too** (`DrivenPoseTarget::LimitAxes`), so on any slope it lifts what it
  lifts on a floor, and as quickly.
- **A vehicle's chassis** is taken as any dynamic body is. Only a link it goes through writes its gravity besides, and that
  comes to what the carrier's does.

`CarryGravity*` in `test/physics/` compares everything done with a crate on walls, a ceiling and slopes with the same on a
floor, in the carrier's axes, and through each kind of link with a plain doorway.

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
| either is moved other than through a link the carry follows: by `RelocateEntity`, a history snap, or into a second link between them (its `RelocationSerial` advances) | `parted` |
| the link between them goes | `parted`; the body stays where it is |
| either one's zone leaves the physics or is unloaded | `parted`; only what stays is told, and the zone's kept state holds no carry |
| either is removed | `gone`, told to the one that is left |
| the body is no longer dynamic, loses its collider or is made again | `gone` |
| data asks for what cannot stand (see "Data that cannot be carried") | `gone` |

- **Too far** is measured from where the carrier looks, not from the held point still on its way
  there, so turning away from a heavy body faster than it can come round lets go of it. It is measured
  through the link between them when there is one, and a body held round the edge of that link's opening
  counts as too far ("Through a link"). One just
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
- **Links** are crossed, and a carry ends at one only as "Through a link" says.
- **`reason`** can be passed to a command, or compared in a condition:
  `{ "value": { "port": "reason" }, "equals": { "const": "parted" } }`.

## Through a link

A carry keeps the way from its carrier to its body: straight, or through the one aperture between them,
as entered from the carrier's side (`ThroughLink`). All else it keeps, where it holds from, the swing and the target,
is in the carrier's space. The driven pose's target is that target taken through the way's link into the
body's space, with its speed and spin turned the same way, so the body goes where the aim asks on either
side of a doorway and the carrier feels nothing. The driven pose does not hold the body to its side of an
opening (`docs/physics/rigid-bodies.md`, "Driven poses"), so the body crosses as any body does
(`docs/zone/links.md`, "Bodies").

- **Taking.** `carry.take` measures reach through one link, and the carry starts its way from the same
  answer (`CarryReachOf`, `carry/CarryReach.h`), so a carry loaded from a save finds its way again.
  `interact.use` reaches through one link, so a prop seen through a portal is taken with the key above,
  held past the portal, and put down there. Its `turn` is taken as the carrier sees it. One that sticks out of
  a portal toward the carrier is taken by that half, through the portal (`RaycastHit::SticksOutOf`).
- **An eye past the opening.** There are moments when the carrier's eye is through and they are not. Reach is measured from
  where the eye is then (`docs/zone/links.md`, "Which side a shot starts on").
- **Crossing.** When the body goes in by an aperture the way gains it. When the carrier does, the way
  starts back out of the other end, and what the carry keeps is taken into the carrier's new space:
  places by the link's mapping, speeds by its turn. The swing's heading points where it did, turned by the link, and is
  then measured in the frame the crossing left the carrier with. So a link that keeps the carrier's up turns
  the heading about it, and one that carries gravity leaves it as it was. In by one
  end and out by the other cancel, so whichever of the two goes first, once both are through the way is
  straight again, and the body neither jumps nor is pushed. `LinkTraversalSystem` tells the carry once the
  step's bodies and characters have crossed, before it answers the crossings
  (`BodyCarrySystem::FollowThroughLinks`). A crossing the carry follows is not a relocation that parts it.
- **One link.** A body held through more than one opening is let go: a crossing that would leave two links between
  them ends the carry as `parted`, and the body stays where it is.
- **Break distance** is measured through the way: from where the aim asks for the body to its middle,
  taken back into the carrier's space. Never straight across the world.
- **In line.** A body reached or held through an opening has to be in line with the eye by it (`EyeMeetsBodyBy`):
  - from in front, the line from the eye to the body's middle, taken back, passes the opening grown by the body's
    bounding radius;
  - an eye that is past that opening already is in line, whatever the line does;
  - an eye that is past another opening is not.
- **Round the edge.** While a held body is not in line it counts as past its break distance. One turned or walked round the
  edge of the opening is let go after `BreakDelay` as `too_far`, not dragged along the wall past the far end.
- **A link that goes** while the way passes it ends the carry as `parted`, and the body stays where it is.
- **A throw** from `carry.drop` goes along the aim as the body sees it, through the way it is held by.
- **Not yet.** A carrier on its own clock (`ActorTimeDilated`) moves through a link before the carry hears
  of it, which parts the carry (`docs/deferred.md`, "A carrier on its own clock through a link").

`CarryThroughLink*` in `test/physics/CarryThroughLinkTests.cpp` checks each of these with links turned 0,
30, 90 and 180 degrees, the heaviest crate the carry tests take up, and a wall close beyond the exit.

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
loads with them overlapping, and they are pushed apart. Nor is the way through a link, which is found again as `carry.take`
measures reach: the shorter way.

## Multiplayer

Carrying is the host's. Both verbs are refused on a client. Everyone is told which body each carrier holds
(`BodyCarryWire`), so the queries answer there too, and how it is held stays with the host.

The body is followed like any other (`docs/physics/rigid-bodies.md`, "Bodies on a client"). Carrier and body pass through
each other on every machine, and after one lets go until the two are apart (`CarriedPairs`): the body is shown a little
behind, so its own carrier would run into it. That player sees it lag until carrying is predicted (step 4g of
`docs/plans/physics-overhaul.md`).
