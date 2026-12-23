# The acoustic query

`AcousticQuery` (`engine/include/spatial/acoustic/AcousticQuery.h`) answers how sound gets from one
position to another: how far it goes, what it loses, and where it seems to come from. It knows no sound,
no listener and no character, so what plays a sound and what perceives one get the same answer. Sounds
play through it ([sound-definitions.md](sound-definitions.md), "Behind walls"); characters hear
by it ([perception.md](../plans/perception.md), "What is in the way").

It reads what [the acoustic bake](acoustic-bake.md) made of each zone:

- a **node** is a region of air whose parts can broadly see one another, often a room;
- an **opening** is where two nodes meet, such as a doorway;
- the **walk** is the search from one position out through the openings.

```cpp
query.StandAt(zones, ear);                              // where the player hears from
const auto arrivals = query.Ask(sound, AcousticMaterialsOf(world));
const AcousticMix mix = MixArrivals(arrivals, ear, gainAt);  // gainAt(metres): the sound's own falloff
```

`StandAt` is the end asked about most: the player's ear, or a sound that many characters may hear.

## What is heard

| Arrival | When | What it loses |
| --- | --- | --- |
| Direct | nothing solid on the straight line | nothing |
| Through | something solid on it, or something standing in an opening it goes through | each solid entered and each metre of it, by surface ([acoustic-materials.md](acoustic-materials.md)), and what stands in those openings |
| Around | as Through, and the air leads round | each turn, and more where the opening it turns in is narrow, and what stands in each opening |

A blocked sound has a Through and up to three Around, one for each opening it can leave the first node
by. Two doorways into one room are two arrivals, so walking from one to the other moves the sound over
instead of switching it. `MixArrivals` adds them as energy and never makes a blocked sound louder than
a clear one.

A loss is two numbers in decibels: `Decibels` for the sound as a whole and `HighDecibels` for its highs. A
sound that loses more of its highs is duller.

A sound that goes round something also loses for being behind it. The more metres of solid on the straight
line, the more it loses, up to 6 dB of the whole and 14 dB of the highs. A route loses this much at least,
whatever its turns take. That stands for what a route does not know of, such as a crate in a doorway.

What stands in an opening is a door or the like with a `SoundBlocker`
([doors-and-curtains.md](doors-and-curtains.md)). When shut doors are all there is on the straight line, a way
through the same doors is the line itself and is not heard a second time as Around.

Last, every arrival loses what each `AcousticEdge` between the two takes ([acoustic-volumes.md](acoustic-volumes.md)). A
Direct arrival can lose only by that.

The numbers for turns, narrow openings and what is behind something are estimates nobody has listened to.
They are constants in `AcousticWalk.cpp` and `AcousticQuery.cpp`.

## Where it steps

A sound going straight through a doorway loses nothing there, so it does not drop away as it goes behind the
frame. In the tests, walking past or through a doorway in steps of 2 cm never changes the loudness by half a
decibel. Three things do change it at once:

- **A line along a face.** Two people who face each other through a doorway and step sideways together have
  the whole wall between them at once: about 2 dB, and 4 dB of the highs. Along the side of something thicker
  it is more.
- **Two doorways into one room.** Only one route past that room is kept, so stepping into it can change the
  loudness by 2 dB.
- **Both sides of a building.** Left and right of a building that stands across an open dock are one arrival,
  and so the direction changes sides as the shorter way does.

What plays a sound has to move to a new answer over a moment, as `SoundPlayer` does.

## How the walk goes

`AcousticWalk` goes out from where the query stands, nearest first, from opening to opening. Where in an
opening it passes is settled only when the next place is known, so an opening 300 m wide is crossed where
the way is shortest and not at its middle. Any number of positions are then asked about without walking
again.

It walks again when the position has moved half a metre or has come into another node, and when a zone has
come or gone or an opening has become 3 dB easier or harder to get through, which `Ask` looks at too. In between, the walk says only which openings each route goes through.
The route itself is traced through them from the exact position.

A position just inside something solid, up to a metre, counts as in the nearest air. A camera or a sound
set into a wall is heard that way.

## Between zones

Zones are joined at their docks, when both are attached. The dock's rectangle is tested for air on both
sides that nothing in either zone stands between. Each connected open part is one opening, cut into
rectangles that were open wherever they were tested, so a building across a dock is gone round and not through. A shut wall
behind a dock lets nothing by, and a dock's directions, which are about streaming, are not asked. Detaching a
zone takes its joins with it. Which of the two attached first makes no difference.

Two zones that touch without a dock are not joined: sound passes between them through walls and along a
clear line, and not round corners.

## Through a world link

A [world link](../zone/links.md) is one more opening, whose far side is somewhere else: what goes into one aperture
goes on from the other, turned as the link turns it. So a waterfall behind a portal is heard at the portal, as loud as
the way through it is long, however far off it stands in the level. `AcousticLinkSystem` hands the links that are
active to `AcousticZones::JoinLinks` before each frame. Nothing is authored for it.

- What comes through a link is always an Around arrival, and what is on the straight line between the two is asked as
  ever. A clear sound can so be heard twice, once by each way, and is then as loud as the two together.
- With a link between, two rooms far apart can be a step apart, so a route can be shorter than the straight line.
  `MixArrivals` measures against the nearest arrival.
- Sound passes a link both ways, also one that carries travellers one way only. Else what an ear hears of a mouth would
  not be what a mouth is heard by an ear.
- A link is as open as the air in front of both its apertures, and at its front only
  ([Behind a world link](#behind-a-world-link)).
- A listener or a sound that moves over 3 m in a frame, as through most links, is heard as it is there at once
  (`SoundPlayer`), not a tenth of a second later. When it is the listener, every sound in reach is asked about in that
  one frame.
- A `SoundBlocker` right against an aperture muffles nothing of what comes through the link. One in a doorway on the way
  to it does (`docs/deferred.md`, "A door in front of a world link").

### Behind a world link

An aperture can stand free, on a screen or a pillar, and then someone can be behind it. No sound comes through its back:
it comes round the edge. Well behind it that is some 5 to 10 dB quieter and much duller, and near an edge less. Between a
listener and a sound that are both behind their own ends it turns back twice, and is hardly heard.

`CrossWay` (`engine/src/spatial/acoustic/WayCrossing.h`) works that out as if whoever is behind were swung round one side
of the rectangle, as a door swings on its hinge, until they stand beside it in its plane. They are as far from that side
as before, and sound turns by as much as they swung. From there it goes as it does for anyone in front, by one of the
four sides. Every side is tried, also between two in front whose straight line misses the rectangle. The shortest way
counts, with the least loss of any of them, and the least loss of highs. That can be a little too kind, but whichever side
takes over, walking round a link makes no sound jump, whatever its falloff. One past a doorway right at the other end
still can (`docs/deferred.md`, "Walking behind a world link with a doorway at its exit"). Walking into its back does: 0.1 m from
it you are standing in it, and hear what is beyond in full.

It looks no farther than the aperture's own edge. Behind a screen much wider than the aperture a sound is heard a little
too well.

## In Kyusu: why can I not hear this?

**Listen From Here**, among the View actions, puts a listener where the perspective view's camera is and leaves
it there. Using it again, or going to another level or zone, takes it away. The first eight objects you select are then
shown as sounds heard from that place:

- the straight line, red through each solid, with its thickness, what it is made of and what it takes;
- each way round in green, with what each turn takes, and what being behind something takes where that is more;
- what the acoustic edges between the two take together, or give back;
- where a way goes through a world link, "comes through a world link" at the end it goes on from, and no line between the
  two ends;
- at a character with a `HearingSensor`, asked about at their ear, also how far a sound made at the listener's place has to
  carry for them to hear it. Compare that with the `radius` of a `perception.stimulus`. It is the game's own rule;
- at the object, how much quieter all of it together is than with nothing in the way. When there is no way
  round, it says why: one of the two is inside a wall, the search stopped, or there is none.

It asks what the level's last cook published, as **Acoustics** draws it, and warns the same way when that is
out of date. Acoustic volumes are as they stand in the open level now. It takes every sound to be half as loud at each doubling of its distance from 1 m, and each surface to
stop what the project's materials said when the level was opened. World links are as they stand in the open level now;
one that leads to another zone, or that validation has an error for, is not known. It takes every doorway to be clear, whatever door
stands in it. In a world it knows the open zone only. It says so for a listener or a sound outside that zone's bounds,
but one in a zone that overlaps them is shown as if the open zone were all there is.

## In Kyusu: what does this sound like?

**Hear Selected**, among the View actions, plays the sound of every selected object that has an `AudioSource`, from where
the object is. You hear it from the perspective view's camera, so fly round while it plays, or from the place where
**Listen From Here** stands. Using it again stops it, and so does going to another level or workspace.

It is the game's own `SoundPlayer` and mixer, on the buses the game asks for in `OnConfigure`, so walls muffle, rooms
ring and volumes count as they will in the game. It differs in this:

- Without a cook that has acoustics nothing is in the way of anything, and no room rings.
- It has only the buses that `OnConfigure` adds to `context.Config.Audio`. A sound on another does not start.
- [Mix states](mix-states.md), music, captions, the player's own volumes and `audio.room_strength` are not applied.
- A sound stays where its object was when it started, also when that is moved or deleted. Play it again to hear a change.
- It goes on while the level is played. Stop it first.
- Every doorway is clear, and in a world only the open zone is known, as for Listen From Here.

`LevelHearing` (`editor/level_editor/src/workspace/`) runs Listen From Here and Hear Selected. `SoundAudition` plays.
A sound starts only once the acoustics are read, so that its first moment is as muffled as the rest.

## Limits

| Limit | Value | What happens past it |
| --- | --- | --- |
| Metres to an opening | 150 | The walk goes no farther. What is past there is heard only through or directly. `query.Walked().Reached()` says so. |
| Nodes walked | 1,024 | The nearest are kept, and `Reached()` says so. |
| Ways round heard at once | 3 | The longest and dullest are left out. |
| Places tested on a dock | 256 | A dock over about 50 square metres can be tested more than half a metre apart, and a gap smaller than that can be missed. |

What it costs, timed by hand on one machine with these files at `-O2`:

| What | Time |
| --- | --- |
| A question, nine furnished rooms | 0.015 ms |
| Standing where it already stood | 0.01 ms |
| Walking again, nine furnished rooms | 0.02 ms |
| Walking again, a grid of 8,100 nodes, stopped at 1,024 | 3 ms |
| Joining at a doorway | 0.1 ms |
| Joining at a dock 16 m square, or at one 300 m by 40 m | 2 ms |
| Joining a world link the size of a doorway: once, and again when a zone of its comes back | 0.25 ms |
| Finding that none of 64 links has changed, each frame | 0.015 ms |
| Walking again, nine furnished rooms with 4 links, or with 64 | 0.03 ms, 2 ms |

One thread at a time may use a query; `AcousticZones` is only read by it.
