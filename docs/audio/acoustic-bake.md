# The acoustic bake

`BakeAcousticZone` (`engine/include/assets/cook/AcousticBake.h`) turns a zone's triangles into an
`AcousticZone` (`engine/include/spatial/acoustic/`): where its air is, which parts of it hear one
another, where they meet, and what its walls are. Values go in and values come out. It opens no file.

It serves anything that needs to know how sound moves, so it includes nothing from `audio/` or
`perception/`. `scripts/check_engine_layering.sh` keeps it so.

## What a zone holds

| Part | What it is for |
| --- | --- |
| `Cells` | Finds the node at a position. A position within a cell of a wall may have several nodes near it: `AcousticCells::VisitAirNear` gives each point of air there with its node, and whoever asks takes the nearest it can see. `FindAcousticNode` does that. |
| `Nodes` | A region whose parts can broadly see one another, such as a room. Its centre is always in the air. |
| `Openings` | Where two nodes meet: a rectangle, how many of its square metres are open, and how deep the wall is. |
| `Surfaces` | The zone's own triangles, then its neighbours' that reach into it, in a tree a line can be tested against. |
| `SurfaceMaterials` | For each of the zone's own triangles, its place in the list of surface names kept beside the zone. |

`AppendSolidCrossings`, `PairSolidCrossings` and `SolidLossDecibels` (`SolidSpans.h`) work out what
a straight line loses. Each zone adds the crossings of its own surfaces only, so a wall two zones
both know of counts once. Pairing the surface entered with the one left gives a wall's thickness, and
solids that overlap count once. A surface is known by its gameplay tag there, because each zone has
its own list of names and a line can pass through several zones. The decibels in `SolidLoss` are estimates nobody has listened to.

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
2. **Air.** Each cell with a surface in it is sampled in eight places, and those that see one another
   become one point of air. A wall thinner than a cell leaves a point on each side. A place that sees
   the backs of surfaces is inside something solid.
3. **Joins.** Two neighbouring points join only if nothing stands between them.
4. **Regions.** Regions grow from the widest places down, so two meet where the air is narrowest. Two
   merge if at least 70% of 48 lines between them are clear. A border at least half as wide as the smaller
   region may be looked past a little to each side, so a pillar does not divide a hall. A doorway is
   too narrow for that.
5. **Leftovers.** A region under a cubic metre joins what it opens onto. A sealed one is no node.
6. **Openings.** Each patch of border between two nodes is one opening. It is moved into the wall
   around it, and lines through it measure how much is open.

The same input gives the same bytes, with workers or without.

## Limits

| Limit | Value | What happens past it |
| --- | --- | --- |
| Cells in a zone | 1,048,576 | The smallest cell doubles until they fit. `SmallestCell` says what was used. Narrow doorways may then be missed. |
| Nodes in a zone | 8,192 | The bake fails with `TooManyNodes`, and `NodeCount` says how many it needs. |
| Gaps too narrow to measure | none | They join nothing, and `GapsLeftOut` counts them. |

The cells of 2 km of flat ground with three buildings come to 254,193, a quarter of the limit.

## What to know before relying on it

- Give it solids that are closed. A wall with no back is a surface with no thickness, and space is
  only known to be solid by the backs of what surrounds it.
- Leave out bodies that open and close. A baked opening is what is there when they are open.
- The outside of a building is air too, wherever the zone's bounds hold it, and has nodes of its own.
- Something solid that never moves, within about half a metre of a doorway, can move the opening to the
  gaps around it.
- An opening's rectangle stands upright in a wall. For a hatch turned about the vertical it is the
  rectangle around it. `Area` is right in both cases.
- The rectangle can hold some of the wall. Compare what is open now with `Area`, not the rectangle.
- Neighbours' surfaces part nodes, but openings between zones are not baked.
