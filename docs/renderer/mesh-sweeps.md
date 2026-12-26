# Mesh sweeps

A mesh sweep tells a material's shader how far something has gone over the mesh, from 0 to 1, and where in the world it
started: a pane that shatters outward from where it was struck, a scan that runs over a body, burning that spreads. What
that looks like is the shader's to say. Nothing but a [material shader](material-shaders.md) that reads it shows it.

`mesh.sweep.hold` is a lease, cosmetic and local to each machine (`MeshSweeps`, a World resource, `render/MeshSweeps.h`):

- `point`, where in the world it starts. It is kept in the entity's own space, so it stays where it struck as the entity
  moves or turns.
- `amount`, how far it goes. 1 is all the way.
- `seconds`, how long it takes to get there, at one pace. The clock is that of every presented effect
  ([camera.md](../gameplay/camera.md), "The envelope"), so a paused game pauses it.

**A hold taken again** by the same holder on the same entity goes on from the amount it shows to the new one, and from the
new point at once. A graph lets a sweep run back by taking its hold again with an `amount` of 0. Let go, it is gone at
once. Of several holders' on one mesh the one first taken last shows, since two cannot be laid over each other as tints can.

It is refused on an entity that has no static or skinned mesh of its own. A client shows what the host holds. One that
joins while it is held starts it from nothing ([lasting-facts.md](../architecture/lasting-facts.md)).

## In a shader

```glsl
#include "mesh_material_values.glsli" // or mesh_material.glsli, which has it
vec4 sweep = MeshSweep();             // the world point, and how far in w; w is 0 with no sweep
```

It reads the same in the vertex and the fragment stage. It lies in the second row of `shader_params`, as the push constants
have no room for another, so a material whose shader reads it leaves that row zero. A shader that does not read it may use
the row as it likes, and then a sweep held on its mesh would replace those values.

A shader takes seconds from the amount by a duration of its own in `shader_params`, which the lease's `seconds` matches.

A mesh is culled by its own bounds, so what a vertex stage throws outside them goes out of sight with the mesh.

A room's picture for [reflections](reflections.md) and the outline leave sweeps out, and so do the marks on the mesh.

## Cost and limits

Meshes draw together only when their sweeps are equal, so a swept mesh is a draw of its own. With no sweep anywhere,
extraction looks nothing up. There is no limit on how many are held: there is one for each holder on each mesh, and it
goes with its holder or its entity.
