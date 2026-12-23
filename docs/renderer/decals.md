# Decals

A decal is geometry: the surface's own triangles, clipped to the decal's box. The pieces lie exactly on
the surface and keep its normals and lightmap coordinates, so they are lit as the surface under them is.

**Today only the clip exists.** Nothing places, cooks or draws a decal yet; the approved design is
[docs/plans/decals.md](../plans/decals.md).

## The clip

`ClipToDecalBox` (`render/DecalClip.h`) is a pure function: triangles and a box in; vertices, indices
and bounds out, both in the surface's own space.

| Given | Meaning |
|---|---|
| `DecalSurface` | `StaticMeshVertex` triangles, their indices, and where the surface stands in the world. Its scale may be uneven or mirrored |
| `DecalBox::Center`, `Rotation`, `Size` | The box in the world. Its X is the picture's right, its Y the picture's top, and its Z points out of the surface at whoever looks. Size is the picture's width and height, then how deep the box reaches |
| `DecalBox::LargestFacingAngle` | A triangle whose normal is further than this from the box's Z takes nothing. One edge-on to the box or facing away never does, whatever the angle |
| `DecalBox::Picture` | The part of the texture to show, which is how one picture is chosen from a grid |

- **What a cut corner carries:** position, normal and lightmap coordinates from between the ends of the
  edge it cuts, the normal made unit length again. Texture coordinates come from the box and never leave
  `Picture`. The tangent runs to the picture's right and has the handedness MikkTSpace gives the same
  triangles, which `DecalClip.ItsTangentsAreThoseTheCookWouldGiveIt` checks.
- **No gaps.** An edge is always measured from its end inside the box, so two triangles that share it are
  cut at the same point, bit for bit.
- **No slivers.** A corner within 0.1 mm of a side of the box counts as on it. A surface that reaches no
  further into the box than that gives nothing.
- **Far from the origin** the box is placed relative to the surface before anything is multiplied, so
  the pieces do not shift with distance.
- **Vertices are not shared** between the triangles a decal is cut from.

The polygon clip under it is `ClipConvexPolygonWithoutSliversInto`
(`math/geometry/3d/ConvexPolygonClip.h`), which also cuts a fluid's surface into cells.
