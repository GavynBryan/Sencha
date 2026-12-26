# Mesh tints

A mesh tint lays a colour over what an entity's mesh is drawn with, and can add light to it, without a
second material: a flash where something was struck, a door that reddens as it weakens, a switch that
stays lit. It is cosmetic and local to each machine (`MeshTints`, a World resource, `render/MeshTints.h`).

| Name | Kind | What it does |
|---|---|---|
| `mesh.tint` | verb | tints the target once: `attack`, `hold` and `release` seconds |
| `mesh.tint.hold` | lease | tints it while held, easing in over `attack` and out over `release` |

Both take the same colour arguments:

- `color`, linear red, green and blue.
- `amount`, how much of the mesh's own colour it hides, from 0 to 1. It replaces the colour and does not multiply it,
  so blue turned fully red is red and not black.
- `glow`, how many times the colour is added as light, whatever the `amount`. A glow is what bloom picks up.

The times are those of every presented effect ([camera.md](../gameplay/camera.md), "The envelope"), so a paused game
pauses them. Either verb is refused on an entity that has no static or skinned mesh of its own. Only the entity named is
tinted: its children, its attachments and the marks on it are not.

## Several at once

Held tints lie over each other in the order they were first taken, and every flash lies over all of them. One that
covers half hides half of what is under it. Glows add up.

**A hold taken again** by the same holder on the same entity eases from the tint it shows now to the new one over
`attack`, also when it was let go in the same tick, which is how a logic graph's step that is come to again takes it. So
a graph that watches a value follows it by taking its hold again with the new `amount`. A client is told of a held
tint as of every lasting cosmetic lease, and shows it however late it joined.

**Reduced flashing** (`render.reduced_flashing`) makes no rise or fade shorter than a quarter of a second and takes the
glow out of `mesh.tint`. A held tint keeps its glow.

## How it draws

`PresentMeshTints` settles each entity's tints into one, once a frame, before anything is extracted, and
on a host with no window too, so that what has ended is dropped there.
Extraction puts it on the entity's draw items as two words (`PackedMeshTint`), and the mesh pass gives them to the
shader. `SampleBaseColor` and `ResolveEmission` (`mesh_material.glsli`) apply it after the textures, so a dark or a
textured mesh flashes as brightly as a plain one, and light falls on the tinted colour as it did on the old. A mesh's own
glow keeps its brightness and takes the tint's colour. How see-through a blended mesh is does not change.

A [material shader](material-shaders.md) that reads neither passes its colours through `TintedSurface` and
`TintedEmission`. `sencha.fluid_surface` does not, so a tint does not show on a fluid.

A room's picture for [reflections](reflections.md) leaves tints out, as it does marks. Shadows, outlines and baked light
do not change.

## Cost and limits

Meshes draw together only when their tints are equal, so a tinted mesh is a draw of its own. With no tint anywhere,
extraction looks nothing up.

At most 256 flashes run at once in a World (`MeshTints::kMaxFlashes`). One more ends the one that had the least time
left, and nothing reports it: a flash lasts a moment, and the limit is above one on every mesh of a crowded view. A held
tint is not counted and never gives way. There is one for each lease on it, and one that was let go is gone when its
release ends.
