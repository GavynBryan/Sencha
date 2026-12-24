# What surfaces do to sound

A carpeted room is dead and a tiled one rings. A curtain hides little, and a concrete wall hides nearly everything.
A project says so in one data asset, by the same surfaces that footsteps go by
([footsteps-and-impacts.md](footsteps-and-impacts.md), "What a surface is made of"). Without the asset every surface is
an ordinary wall.

```json
{
  "type": "acoustic.materials",
  "version": 1,
  "data": {
    "surfaces": [
      { "surface": "Surface.Metal.Grate", "absorbs": 0.05, "stops": 1, "stops_per_metre": 0 },
      { "surface": "Surface.Metal", "absorbs": 0.03, "absorbs_highs": 0.05, "stops": 20, "stops_per_metre": 100 },
      { "surface": "Surface.Carpet", "absorbs": 0.3, "absorbs_highs": 0.65 }
    ]
  }
}
```

It can be anywhere in the project's content and have any name. Nothing has to refer to it.

| Field | What it says | Left out |
| --- | --- | --- |
| `surface` | The surface, and every one under it. | Every surface no row above names. Such a row comes last. |
| `absorbs` | The share of the sound meeting it that does not come back, 0 to 1. More makes a room ring shorter and quieter. | 0.1 |
| `absorbs_highs` | The same for high sounds, never taken as less than `absorbs`. More makes the ringing duller. | 0.2 |
| `stops` | How much quieter a sound is behind it however thin it is, in decibels. 6 is half as loud. | 12 |
| `stops_per_metre` | How much more for each metre of it, in decibels. | 25 |

The first row that answers to a surface counts, so a grate goes above metal. A field left out is an ordinary wall's, not
that of the row for the surface above it.

## Values to start from

`absorbs` and `absorbs_highs` are near what is measured of real materials. What each stops is a guess at what plays well,
far less than real walls stop. Nobody has listened to any of them.

| Surface | `absorbs` | `absorbs_highs` | `stops` | `stops_per_metre` |
| --- | --- | --- | --- | --- |
| Tiles, marble, bare concrete | 0.02 | 0.04 | 14 | 60 |
| Metal sheet | 0.03 | 0.05 | 20 | 100 |
| Glass | 0.04 | 0.05 | 8 | 100 |
| Plaster, brick, boards | 0.1 | 0.2 | 12 | 25 |
| Earth, grass | 0.3 | 0.6 | 14 | 60 |
| Carpet | 0.3 | 0.65 | 12 | 25 |
| Heavy curtains | 0.5 | 0.7 | 3 | 20 |

Furniture and people soak up sound too, and only brushes and placed colliders that never move count. Give the surfaces of a furnished room a little more
`absorbs` than the table says.

## Who asks

- What the player hears through a wall ([acoustic-query.md](acoustic-query.md)).
- What characters hear ([perception.md](../plans/perception.md), "What is in the way").
- How the room round the player rings ([ringing.md](ringing.md)).
- **Listen From Here** in Kyusu. It reads the asset when a level is opened.

A change to the asset is heard in a running game at once, without cooking the level again. An asset added or deleted
counts from the next start. Giving a wall another surface needs a cook.

## Several assets

A project can have more than one, such as one that comes with a pack of prefabs. For each surface the first asset by
path with a row that answers to it counts, even where a later one has a row that fits closer. So a row for every other
surface belongs in one asset only, the last by path.

## How it works

`ContentVocabulary` declares every `acoustic.materials` asset into the World's `AcousticMaterials`
(`engine/include/spatial/acoustic/AcousticMaterials.h`), as it does cues and tags, and again when one is reloaded.
`Declare` works the answer out for every tag there is, so `Of(tag)` is one look in an array. `Version()` moves with each
change, which is how `ListenerRoom` knows to measure the room again.

An asset with no rows is refused, and so is one with a row that another above it always answers before: a surface that is
there twice, a grate below metal, or anything below the row for every other surface. A row whose tag does not exist is
reported and left out. Which row answers is one rule (`gameplay_tags/TagRows.h`), and footsteps go by it too.

The cook writes each triangle's surface beside the zone's acoustics ([acoustic-bake.md](acoustic-bake.md)). A wall that two
zones both know of is known by the zone whose wall it is.
