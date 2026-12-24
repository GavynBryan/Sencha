# The acoustic bake

`BakeAcousticZone` (`engine/include/assets/cook/AcousticBake.h`) turns a zone's triangles into an
`AcousticZone` (`engine/include/spatial/acoustic/`): where its air is, which parts of it hear one
another, where they meet, and what its walls are. Values go in and values come out. It opens no file.

It serves anything that needs to know how sound moves, so it includes nothing from `audio/` or
`perception/`. `scripts/check_engine_layering.sh` keeps it so.

## What a zone holds

| Part | What it is for |
| --- | --- |
| `Cells` | Finds the node at a position. A position within a cell of a wall may have several nodes near it: `VisitAirNear` gives each point of air there with its node, and whoever asks takes the nearest it can see. `FindAcousticNode` does that. |
| `Nodes` | A region whose parts can broadly see one another, such as a room. Its centre is always in the air. |
| `Openings` | Where two nodes meet: a rectangle, how many of its square metres are open, and how deep the wall is. |
| `Surfaces` | The zone's own triangles, then its neighbours' that reach into it, in a tree a line can be tested against. |
| `SurfaceMaterials` | For each of the zone's own triangles, its place in the list of surface names kept beside the zone. |

`AppendSolidCrossings`, `PairSolidCrossings` and `SolidLossDecibels` (`SolidSpans.h`) work out what
a straight line loses. Each zone adds the crossings of its own surfaces only, so a wall two zones
both know of counts once. Pairing the surface entered with the one left gives a wall's thickness, and
solids that overlap count once. A surface is known by its gameplay tag there, because each zone has
its own list of names and a line can pass through several zones. How much each stops is content's to say
([acoustic-materials.md](acoustic-materials.md)).

## The file

`EncodeAcousticZoneFile` and `DecodeAcousticZoneFile` (`AcousticZoneFile.h`) turn a zone into the
bytes of a `.sacoustic` file and back. It is a hashed chunk file.

| Chunk | What it holds |
| --- | --- |
| `CELL` | The lattice, the cells, and the air points of the touched ones. |
| `NODE` | Each node's centre and bounds. |
| `OPEN` | Each opening. |
| `SURF` | The surface names, the number of each of the zone's own triangles, then every triangle. Name 0 is empty: no surface named. |

Decoding refuses, with a reason, a file whose indices, lengths or numbers do not agree, so nothing
that reads a zone checks them again. Gameplay tags are written by name; their numbers differ from run
to run.

The tree over the triangles is built again on load. In a Release build 2 km of ground with three
buildings (2.5 MB, 408 triangles) decodes in 0.8 ms, 0.04 ms of it the tree. A zone of 20,000 triangles
takes 5 ms, nearly all of it the tree, and a worker does it.

## How it decides

1. **Cells.** The zone is halved until each cell holds no surface, or is 0.4 m across. A cell that
   one flat wall or floor crosses from side to side is not cut further. Open ground is large cells
   that way, and only edges and corners cost small ones.
2. **Air.** Each cell with a surface in it is sampled in eight places, and beside each surface where
   those eight see nothing: a surface can cross a cell 100 m wide anywhere, and leave air a few
   centimetres deep on one side. The places that see one another become one point of air. A place is
   inside something solid when at least four of every five lines from it, of those that meet anything,
   leave something they never went into.
3. **Joins.** Two neighbouring points join only if nothing stands between them.
4. **Regions.** Regions grow from the widest places down, so two meet where the air is narrowest. Two
   merge if at least 70% of 48 lines between them are clear. A border at least half as wide as the smaller
   region may be looked past a little to each side, so a pillar does not divide a hall. A doorway is
   too narrow for that.
5. **Leftovers.** A region under a cubic metre joins what it opens onto. A sealed one is no node.
6. **Partings.** The level says where its doors are placed (`AcousticBakeInput::Partings`). One counts only when it
   shuts what it stands in: along each of its four edges, at three quarters of the places in air, something solid or
   the next leaf is within a smallest cell (`FindShutPartings`). It may reach into the wall, as under an arch. A door ajar, against a wall or in the middle of a room changes
   nothing. Through one that counts the air does not join, and cells there are cut to the smallest. Two regions with
   more of their border shut than open stay two.
7. **Openings.** Each patch of border between two nodes is one opening. It is moved into the wall
   around it, and lines through it measure how much is open. The border can lie beside the doorway,
   aslant or round every side of a little air that came out of it; the wall still says where the
   doorway is. In a passage so long that the wall's faces are not near a parting, the opening is where the
   parting stands. Only air that joins the border counts, not what lies past a thin wall next to it.

The same input gives the same bytes, with workers or without.

## In a level's cook

The document cook's `acoustics` step (`DocumentAcousticCook.h`) bakes each level and each zone of a
world into `<scene stem>/acoustics.sacoustic`, which the cooked scene names as it does its navigation.
The Full and No Lighting profiles bake them and Lighting Only keeps what was there. A profile saved before
this step existed keeps what was there too, until the step is added to it.

- **What it reads** is the solid geometry the collision and navigation steps read, its materials'
  surfaces, the placed colliders that never move, and the same of the neighbouring zones inside the space
  baked. Of a flat [SoundBlocker](doors-and-curtains.md) it reads where it is placed.
- **A placed collider is a wall** by its shape and its `surface`, whatever mesh it has: a cave of placed meshes
  is one when they have colliders, and a mesh without a collider lets sound by. None of these is a wall:
  - a sensor, or a collider whose profile lets shots by, such as a clip that only stops characters;
  - what may go: what a `RigidBody` that is not static or a character moves, what has attributes such as health,
    and what hangs on either;
  - a `SoundBlocker`, which is measured where it stands at the time;
  - what is under 0.75 m along its longest side. Sound goes round that almost as if it were not there, and it
    costs the bake as many cells as a wall.
- **A wall that can be broken** is not baked when it has health, so sound passes it while it stands. Give it a
  `SoundBlocker` where it shuts an opening ([doors-and-curtains.md](doors-and-curtains.md)): it muffles until the wall
  is gone. Standing in the open a `SoundBlocker` stops nothing.
- **A wall that goes in some other way** while the game runs is baked, and still stops sound where it stood. Give it a
  `SoundBlocker` instead, as above.
- **The space baked** is the box around the zone's solids and 8 m of air over it. Where there is
  nothing solid there are no acoustics.
- **It bakes again** when any of that changes, a neighbour's wall within the box included, and
  otherwise keeps the file. Painting a wall with another material of the same surface changes nothing.
- **It fails** past the node limit, and names the zone, the nodes it needs and the limit. It warns when
  the smallest cell had to double and when gaps or doors were left out, also when the file was kept.

A world's own scene is in no zone, so it is cooked without acoustics, and the zones around it do not take
its walls into account.

## At run time

The file is read and decoded on the task thread with the zone's other sidecars and put in the World's
`AcousticZones` (`ZoneAcoustics.h`) while the zone is hidden. `Find(zone)` gives it for as long as the
zone is attached, with the surfaces as gameplay tags; a tag the game does not declare is no tag. A server
has it as well. A zone cooked without one has none. A missing or damaged file is an error in the log, and
the zone loads without it.

Attaching also joins the zone to those it docks with. [The acoustic query](acoustic-query.md) says how, and
is what reads all this.

## In Kyusu

**Acoustics**, among the View actions, draws what the open level's last cook published. It is off until
asked for. Each opening is its rectangle, green where all of it is open through to red where nearly none
is, with a tick on the side its normal leaves by. Each node is a small cross joined to its openings. A
label says when the level was edited since that cook, or when the cook was of an earlier session or read
the level while it was not open. An edit to a neighbouring zone is not noticed.

## Limits

| Limit | Value | What happens past it |
| --- | --- | --- |
| Cells in a zone | 1,048,576 | The smallest cell doubles until they fit. `SmallestCell` says what was used. Narrow doorways may then be missed, and a place in a corner that no sample sees may be answered as solid: 1 of 20,000 in nine furnished rooms held to 2,000 cells. |
| Nodes in a zone | 8,192 | The bake fails with `TooManyNodes`, and `NodeCount` says how many it needs. |
| Doors that part the air | as many as the two limits above leave room for | When a limit is reached with them and not without, the zone is baked without them. `PartingsLeftOut` counts them, and the cook warns. Such a zone is baked twice at every cook. A door in an ordinary doorway still muffles. |
| Gaps too narrow to measure | none | Under about 5 cm they may join nothing. `GapsLeftOut` counts those found and not measured. |

The cells of 2 km of flat ground with three buildings come to 254,193, a quarter of the limit.

What the first-person template's levels come to, in a Debug build on one thread:

| Level | Nodes | Openings | Cells | Bake | Load | File |
| --- | --- | --- | --- | --- | --- | --- |
| `nav_corner` | 3 | 1 | 1,953 | 1.4 s | 3 ms | 39 KB |
| `momentum` | 4 | 1 | 23,153 | 7.0 s | 6 ms | 303 KB |
| `pool` | 5 | 4 | 20,897 | 5.8 s | 3 ms | 232 KB |
| `portal_demo` | 5 | 3 | 17,153 | 9.2 s | 16 ms | 304 KB |

What placed colliders add, in a hall 60 m square and 6 m high with metre-wide crates all over its floor. Moving one bakes
the whole zone again:

| Crates | Cells | Bake, optimised | Bake, Debug |
| --- | --- | --- | --- |
| 0 | 71,137 | 0.7 s | 8 s |
| 100 | 83,345 | 1.3 s | 26 s |
| 400 | 120,321 | 4.4 s | not timed |

Some of the nodes in the template's levels are strips of air under the edge of a floor or outside a wall, where the box around
the level is wider than its rooms.

## What to know before relying on it

- A place in open air is never answered as solid, save in a sealed space too small to stand
  in. Tests sweep
  eleven levels for this against the solids they are made of.
- Give it solids that are closed. A wall with one face has air on both sides and no thickness. Where
  every surface around is seen from its back, as under ground that has no underside, it is solid.
- Leave out bodies that open and close, and give those that muffle sound as partings. A baked opening is what is
  there when they are open.
- The outside of a building is air too, wherever the zone's bounds hold it, and has nodes of its own.
- Something solid that never moves, within about half a metre of a doorway, can move the opening to the
  gaps around it.
- An opening's rectangle stands upright in a wall. For a hatch turned about the vertical it is the
  rectangle around it. `Area` is right in both cases.
- The rectangle can hold some of the wall. Compare what is open now with `Area`, not the rectangle.
- Neighbours' surfaces part nodes, but openings between zones are not baked.
