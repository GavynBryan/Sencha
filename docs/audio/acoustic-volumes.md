# Acoustic volumes

The engine works out by itself how a place rings and what muffles a sound. An acoustic volume is how a designer overrules
it. There are two, and one volume can be both.

| Component | What it says |
| --- | --- |
| `AcousticRoom` | How it rings and echoes for a listener inside. |
| `AcousticEdge` | How much quieter sound is between inside and outside. |

To place one in Kyusu, draw a box brush round the space and choose **Make Acoustic Room** or **Make Acoustic Edge**, or
one after the other. Rooms are tinted green and edges yellow. On something that is no brush, such as a prefab of a cave or
a submarine, add the component beside a `Collider` that is a **Sensor**. A volume that moves takes its sound along.

## AcousticRoom

Use it where the measuring cannot know: a cave made of placed meshes without colliders, which are no walls to sound, or a small chapel
that has to sound like a cathedral.

| Field | Meaning | Starts at |
| --- | --- | --- |
| `ring_seconds` | How long a loud sound rings on, 0 to 10. A living room 0.4, a hall 2, a cathedral 6. | 1.5 |
| `ring_level` | How loud the ringing is against the sound, 0 to 1. At 0 it does not ring. | 0.3 |
| `ring_highs` | How long highs ring, as a share of `ring_seconds`. Less is duller. | 0.5 |
| `echo_seconds` | How long until one distinct echo, 0 to 1. A wall 34 m off gives 0.2. | 0 |
| `echo_level` | How loud that echo is against the sound, 0 to 1. At 0 there is none. | 0 |
| `priority` | Where several overlap the highest counts, and of equals the smallest. | 0 |

Inside, its values replace everything that was measured. What a listener hears glides from one room to the next.
Like measured rooms it needs a bus that says `"rings": true`, and `audio.room_strength` turns it up and down
([ringing.md](ringing.md)). Unlike them it does not need the level cooked with acoustics.

## AcousticEdge

Use it for a bunker that should be barely audible from outside whatever its walls let by, or for a cave behind placed
rocks.

`decibels` is what a sound loses when one of the two, the sound or whoever hears it, is inside and the other is not. It
comes on top of what walls, doors and turns take. 10 dB is about half as loud, and highs lose half as much again. Two who
are both inside, or both outside with the volume between them, lose nothing.

Below 0 it gives back some of what is in the way: at -6 a story-critical voice behind a wall is easier to make out. It is
never louder than with nothing in the way.

Several add up, so a vault of 10 dB within a bunker of 20 is 30 dB from outside. The change comes as the edge is crossed,
and a sound playing then glides to it. Put the edge where a wall or a door is, so that nobody hears it come in the open.

## What they do not do

- The space is one box, or for a collider a sphere or a capsule. An L-shaped cave can be two `AcousticRoom` boxes. It
  cannot be two `AcousticEdge` boxes: a sound in one leg would lose both edges on its way to the other.
- On something that is no sensor it does nothing, and the cook warns of it.
- An edge has one value the whole way round. For a gap in it, leave the edge out and use walls and
  [doors](doors-and-curtains.md).
- A room changes nothing for what characters hear. An edge does.

## In Kyusu

**Listen From Here** needs a level that was cooked with acoustics once. From then on it asks with the volumes as they
stand now, so moving one needs no cook. An edge that is crossed has a label of its own with what it takes. It says nothing
about ringing.

## How it works

`AcousticVolumeSystem` puts every volume into `AcousticZones::Volumes` in each fixed tick, in every host, and anew each time,
so a volume that moved, changed or went needs no event. `AcousticQuery::Ask` takes the edges from each arrival, and
`ListenerRoom::Follow` gives the room where the listener is, going on measuring underneath so that leaving is heard at once.

`AcousticVolumes` tests the shapes itself and does not ask physics which sensors hold a point, as
[fluids](../physics/fluid-volumes.md) do. Kyusu asks the same questions, and has no physics bodies to ask.

There is no limit on how many. Each question looks at every edge and each frame at every room. With 100 of each in
the World, timed by hand at `-O1` on a busy machine, gathering them took 3 µs a tick, an edge question 5 µs and a room question
3 µs. `SoundPlayer` asks once for each new sound, and again for 16 a frame.
