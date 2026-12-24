# Doors, shutters and curtains

A doorway is an opening to sound whether or not something stands in it. To have a door muffle what is behind it,
give the entity that is the door:

1. a `Collider` the size of the door;
2. a `RigidBody` that is kinematic, so that the collider moves with the door;
3. a `SoundBlocker`, whose `decibels` is how much quieter sound is through a doorway the door covers completely.

Nothing says whether the door is open. The engine measures how much of the doorway the collider covers, so a door
ajar, a shutter halfway up, a door torn off and a crate pushed into a vent all sound as they look. There is no need
to cook again when a door moves in the game.

**Place a door where it stands shut.** The cook then puts an opening there, also in the middle of a long corridor or
a bunker's thick wall, where it would find none by itself. A door that is placed open or ajar and slides shut in such a
passage muffles nothing. In an ordinary doorway it does not matter how the door is placed. Cook again after placing one
elsewhere. A level cooks with the doors of the zones around it, so cook the world when a door stands where two
zones overlap.

| What it is | `decibels` |
| --- | --- |
| A curtain | 5 |
| A wooden door | 25 |
| A heavy door, shut tight | 40 |
| A blast door | 60 |

These are starting points nobody has listened to. 10 dB is about half as loud, and highs lose half as much again.

A small gap lets a lot through. A 30 dB door takes 30 dB when shut, about 10 dB with a tenth of the doorway open,
and 3 dB with half of it open. A blast door with the same tenth open is no better than a wooden one.

For a curtain that people walk through, tick `is_trigger` on the collider. It then needs no `RigidBody`.

With several in one doorway, such as double doors, each covers its own part. Where two are one behind the other in the
same doorway, or in doorways less than about half a metre apart, the stronger counts and they do not add up.

## What it does not do

- Only what stands in an opening the cook found, or within half a metre of the wall either side of it, muffles
  anything. **Acoustics** in Kyusu draws those openings. A crate in the middle of a room muffles nothing, however
  large it is.
- The cook makes an opening only for a flat box: one at most half as thick as it is wide and high. A crate or a round
  hatch cover in a long passage muffles only near an opening that is there anyway.
- In a long passage, a door gets an opening of its own only when it shuts the passage where it is placed, with less than
  40 cm open at any edge.
- Between a shut door and a second blocker of 10 dB or more in the same doorway, one of the two rooms can be heard as
  if nothing were in the way. It takes a gap wide enough to stand in, and the opening lying nearer the second.
- Level geometry needs no `SoundBlocker`. The cook already knows it ([acoustic-bake.md](acoustic-bake.md)).
- A level that was not cooked with acoustics has no openings, so a `SoundBlocker` does nothing there.
- A door only counts while its zone has physics. In a zone kept without it the doorway is open to sound.
- **Listen From Here** in Kyusu takes every doorway to be clear.

## How it works

The cook takes each placed `SoundBlocker` with a flat box as a *parting* (`CollectPartings`): the air on its two sides
is never joined through it. When it shuts what it stands in they become two nodes with an opening between them
([acoustic-bake.md](acoustic-bake.md)).

`SoundBlockerSystem` (`engine/include/spatial/acoustic/SoundBlockerSystem.h`) runs after physics in every fixed tick, on
servers too. A blocker that came, went, moved 2 cm, turned a degree or changed its `decibels` has the openings it
touches, and those it touched before, measured again. One that stands still costs only being looked at.

An opening is one rectangle, or several where two zones meet, and each is measured by itself. `FindOpenPlaces` asks
once at which of 8 by 8 places in it there is air on both sides, since a rectangle can hold some of the wall.
`MeasureBlockers` then sends a ray through each of those. Each loses what the strongest blocker it meets stops, and the
rectangle loses the average of them as energy: `-10 log10(mean of 10^(-decibels / 10))`. The highs are worked out the
same way from one and a half times the decibels.

The nodes on both sides of an opening meet somewhere in the wall, which need not be where the door is. So an opening
also keeps how far along it the blocker that covers most of it stands, and whoever is in the doorway counts as being on
their own side of that (`AcousticWalk::OnItsSideOfBlockers`). With an ear against a shut door you hear through the door,
also with a curtain in between. The one that covers most can also be the door of the next doorway along, so where
another that covers as much and stops at least 10 dB stands nearer the opening, that one is taken (`WhereShut`).

A straight line meets the blocker when its ends are on different sides of it and it goes through the blocker's rectangle
or the doorway's (`BlockedRectangle::StandsBetween`). The second is for a door hung off the wall, past whose edge a line
can come out of the doorway.

`AcousticZones::Block` keeps the answer on the opening, for both directions and for both zones where it joins two.
[The acoustic query](acoustic-query.md) reads it from there. Where zones overlap, one door can stand in an opening of
each, so every opening remembers one blocker, the first of those that cover most of it, and the straight line counts
each blocker once.

When an opening has become 3 dB easier or harder to get through, every search for the ways round
(`AcousticWalk`) is made again, wherever the opening is. A shutter that never stops moving has that happen for as long
as it moves. It costs what a listener who keeps walking does.

| Limit | Value | What happens past it |
| --- | --- | --- |
| Rectangles measured in a tick | 32 (`kMostMeasuredATick`). One measured for the first time counts as 8 | The rest wait for the next tick, longest waiting first, and sound goes by what they last measured. Nothing is dropped, so nothing is logged. `SoundBlockerSystem::Waiting` says how many. When a zone comes or goes, all that are blocked are measured again, each as if for the first time, before the doors of a zone that came. With 40 blocked that is 10 ticks in which a door that came lets sound by. |
| Decibels an opening can lose | 120 (`kMostBlocked`) | More is taken as 120, and less than 0 as 0. |
| Rays through an opening | 64 | A gap narrower than an eighth of the opening can be missed. |

Timed by hand at `-O2`, on a busy machine: 200 doors that stand still in a zone with 5,000 openings take 0.02 to
0.03 ms a tick. A rectangle takes 0.3 to 0.5 ms the first time and 0.01 to 0.03 ms after, so a tick at the limit takes
1 to 2 ms.
