# How rooms ring

A big hard room rings, a long corridor echoes, and open ground does neither. The engine works this out from the level
as the listener walks. A designer has nothing to place. They can say what each surface soaks up
([acoustic-materials.md](acoustic-materials.md)), and overrule the measuring where it is wrong
([acoustic-volumes.md](acoustic-volumes.md)). It needs two things:

1. the level is cooked with acoustics ([acoustic-bake.md](acoustic-bake.md));
2. a bus says `"rings": true` ([runtime.md](runtime.md), "Buses").

To hear the kinds of room side by side, run `example/AudioTest`: space plays a sound and R goes to the next room.

`audio.room_strength` in the console turns all of it up or down, from 0 for none to 4. 1 is as measured. The amounts it
starts from are ones nobody has listened to yet.

## What it does not do

- What moves, and a placed mesh without a collider, soaks up nothing and is no wall. A hall full of people rings like an
  empty one, and a cave made of such meshes does not ring. Give the meshes colliders, or the cave an `AcousticRoom`.
- Doors count as open. A doorway is so little of a room's walls that this is hard to hear.
- Only the listener's own room is heard. A shot in a hangar, heard from outside it, does not ring
  (`docs/deferred.md`, "Ringing of a room the listener is not in").
- There is one echo, from one far wall. A canyon with several has the one whose way there is longest for how wide it is.
- A cave more than 150 m across counts as partly open, and sounds almost dry.

## How it works

`ListenerRoom` (`engine/include/audio/ListenerRoom.h`) has the surroundings measured again when the listener is half a
metre from where they last were, when a zone comes or goes, and when the materials change. `AcousticSurvey`
(`engine/include/spatial/acoustic/AcousticSurroundings.h`) does it in 8 steps, one a frame. A listener who is more than
5 m from where they were last measured, after a respawn or a link, has the whole of it in one frame, so that no shot
rings in the room they left.

**Six steps look round.** They look in 48 directions, always the same. From each surface met, sound is followed to the
next one 5 times, scattered as a rough wall scatters it. That gives:

- `MetresBetween`, how far it is from one surface to the next on average. In a shut space of any shape that is four
  times its volume over its surface.
- `Absorbs` and `AbsorbsHighs`, what the surfaces met soak up on average. A large carpet counts for more than a small one.
- `OpenShare`, how much of what leaves a surface meets no other within 150 m. Outdoors it is all of it.

**Two steps look for an echo**, one along the longest look and one the other way. The end wall of a corridor is too
small to be met by chance, so each looks a little to every side of the longest look so far, five times over and closer
each time. The wall it ends at gives an echo when it is over 10 m off and faces back. In a shut room it ends in a
corner, which does not. Nearer than 10 m an echo is back within 60 ms, and the ear takes it for part of the sound.
A corridor with an open end has none from there.

An echo is as loud as its way is narrow. A corridor keeps the sound together. Where the way comes out into a hall, sound
spreads, and little comes back. So each look also measures how wide and high the space is a quarter, half and three
quarters of the way there, and the middle one of the three counts (`EchoSquareMetres`), so a side door the sound passes
changes nothing. Within a few metres of such a door the longest look can go through it, and the corridor's echo comes at
the wrong time or is missed there for a step or two. Through the door of a small room the far wall of a hall gives a
quarter of the echo a corridor does. An alley without a roof gives a sixth, because its sound goes up and away.

`RoomSoundOf` turns that into what the mixer takes ([mixer.md](mixer.md), "Ringing and echo"). Each time sound meets a
surface what that soaks up is lost, and what is open is lost altogether. How long it then takes to fall by 60 dB is Eyring's
formula. Highs lose more at each surface, and more again to the air of a large room. The echo loses
what the wall it comes from soaks up. The mixer glides to every new room.

It is measured from every attached zone at once, so a hall that two zones share is one hall.

## Cost

Timed by hand at `-O2` on a busy machine, in 3,600 furnished rooms with 604,800 triangles: 0.10 ms a step at the
median and 0.15 ms at the 99th percentile. With 16,800 triangles it is about the same. All 8 at once, after a jump, take 0.9 ms.
A listener who stands still costs nothing, and so does a game where no bus rings.

| Limit | Value | What happens past it |
| --- | --- | --- |
| How far it looks | 150 m (`AcousticSurvey::kMostMetres`) | A surface farther off counts as open. |
| Length of the ringing | 10 s | It is held to 10 s, also where content says that nothing is soaked up. |
