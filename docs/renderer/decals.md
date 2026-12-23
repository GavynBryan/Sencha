# Decals

A decal is geometry: the surface's own triangles, clipped to the decal's box. The pieces lie exactly on
the surface and keep its normals and lightmap coordinates, so they are lit as the surface under them is.

**Today** a level can hold placed decals, which its cook cuts out of what they lie on, and a decal can be
modelled into a mesh. Kyusu edits a placed decal as it does any component, and shows it only in the cooked level: it has no
tool for one yet. Loaded meshes already keep the triangles that marks will be cut from, and nothing makes a mark while the
game runs yet. The approved design of both is [docs/plans/decals.md](../plans/decals.md).

## Decal materials

`"alpha_mode": "decal"` in a `.smat` makes every mesh section that wears the material a decal. It has the
fields of any other material: colour, normal, roughness, metal and glow, lit where it lies. One alpha, the base
colour's, covers them all, the glow included: where it is 0 the wall is untouched. Glass differs: it glows whatever
its alpha.

- **Order.** `StaticMesh`'s `decal_order` says which of two that overlap lies on top, the higher. Give two
  that overlap different orders. At one order the tie goes to where their meshes stand in the mesh cache, then to
  which came first: it does not change as the camera moves, but can when a level loads again. Never by distance.
- **When it draws.** After every opaque surface of the view and before anything transparent, so glass in front
  of a decal covers it. It writes no depth.
- **What it lies on.** Its geometry is in the surface's own plane, pulled toward the eye by the
  rasterizer's depth bias ([depth.md](depth.md#winning-a-tie)).
- **What it leaves alone.** It casts no shadow, blocks no baked light and is not part of a mesh's outline. The
  debug views leave it out, except overdraw.
- **Openings.** A link's opening cuts it with the wall it lies on ([linked-views.md](linked-views.md#the-wall-an-opening-lies-on)).
- **What it must not be.** A brush face painted with one has nothing behind it, so what is past the brush
  shows through. The cook warns, naming the brush (`brush.material.decal`).

A decal lights its pixels again, so a wall under four of them costs about what six walls do: the figures are in
[constraints.md](constraints.md#decals). How the pass draws them is in
[features-and-passes.md](features-and-passes.md#meshforwardpass).

In the Materials workspace the preview lays the decal on a plain surface of the shape shown.

## Placed decals

An entity with a `decal` component presses a picture onto the surfaces inside a box about it. The entity's Z points out of
the wall at whoever looks, its Y is the picture's top, and its scale stretches the box and never mirrors the picture.

| Field | Meaning |
|---|---|
| `material` | The picture: a material whose alpha mode is `decal` |
| `size` | The picture's width and height, metres |
| `depth` | How deep the box is, metres: half in front of the entity and half behind. A quarter of a metre lies on one wall; one that goes round a corner needs about its own width |
| `order` | Which of two that overlap lies on top, the higher. It becomes the `decal_order` of what is drawn |
| `angle` | How far a surface may turn away from the picture and still take it, 60 degrees unless set |

**What one lies on.** Every surface inside the box that stands still: brushes, and placed meshes that physics does not move
(neither they nor anything they hang from is a character or a body that is not static). A decal that hangs from an entity
with a mesh lies on that mesh only, moving or not, which is how a crate gets its stencil. It may hang from it through other
entities; the nearest mesh above it counts. Only opaque sections take one: not grates, glass or other decals, not a
surface its material's shader moves, not a hidden section and not a skinned mesh. A decal hidden in Kyusu is not cooked.

**What the cook makes** (`document/DecalCook.h`). For each cell of brushes or placed mesh, and each order, one mesh of the
pieces `ClipToDecalBox` cuts out of it, drawn by a `StaticMesh` entity that casts no shadow and blocks no baked light. The
component itself is not in the cooked level, so the game knows nothing of it. The pieces are cut after the lightmap is laid
out and carry its coordinates, whether its light is baked by that cook or kept from an earlier one. On a placed mesh the entity is
that mesh's child, in its space and with its part of the lightmap, so it moves, streams and is destroyed with it. Hiding the
mesh while the game runs does not hide its decals.

- **Of one order**, decals keep the order of the document. Neighbours in it that share a material share a section. Past 32 such
  runs on one surface the cook makes another mesh, and warns (`decal.crowded_order`), for which of two meshes of one order lies on top is not
  promised.
- **A decal that cannot be laid** is a warning that names it: `decal.left_out` when its material, its box or what it hangs
  from is at fault, `decal.on_nothing` when nothing in its box takes it. A prefab cooked alone reports the second for a decal meant for the
  wall it will be placed on; placed in a level, the decal lies on that wall.
- **What cooks a level again:** a change to a decal, to whether a material takes them, or to what they lie on.

A decal does not reach into another zone: each zone's cook sees its own surfaces.

Baked light ignores a normal map, so where every light on a surface is baked, a decal's relief does not show,
as a wall's own does not.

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

## The triangles a mesh keeps

A decal cut while the game runs needs the surface's triangles, and those of a loaded mesh are otherwise only on
the GPU. So a machine with a mesh cache, which is one that draws, also keeps them in main memory
(`MeshTriangles`, `assets/static_mesh/MeshTriangles.h`). `StaticMeshAssetLoader` makes them on the loading
thread and `StaticMeshCache` keeps them until the mesh unloads. A dedicated server has no mesh cache and makes none.
A mesh built by code has them only if the code hands them to `CreateFromData` or `Adopt`.

**What is kept.** Every triangle the mesh draws, each vertex's position, normal and lightmap coordinates, the section each
triangle belongs to, and a tree over them (`BoundsTree`, `math/spatial/BoundsTree.h`, which `TriangleBvh` uses as
well). A mesh does not know its materials, which each placement chooses, so no section is left out: a question names the
sections it is about, with a bit for each as in `SectionMask`.

| To find | Call | Answer |
|---|---|---|
| What a decal's box may cut | `AppendMeeting(BoundsInSurfaceSpace(box, toWorld), sections, out)` | Every triangle whose bounds meet the box's, as `ClipToDecalBox` takes them, in the order the sections draw them. The decal is the one the whole mesh would give, bit for bit |
| What a hit landed on | `NearestFacing(query, toWorld, sections)` | The nearest point on a triangle that faces the direction, nearer than the reach. "Faces" is the clip's own rule (`FacesDirection`), so a decal laid there is not refused for its angle. An uneven or mirrored scale is measured as it stands in the world |

**When a mesh reloads** its handle stays the same and `StaticMeshCache::ReloadCount` goes up. A decal cut from the old
triangles is out of date from then on.

**The limit.** `decals.max_receiver_bytes`, 32 MiB unless set, is for all of them together. Meshes get room in the order they
load, so which one goes without depends on what loaded before it. It draws as ever, keeps no triangles
(`Triangles` answers null) and stays so until it is loaded again, even when room comes free. The first refusal is a warning that
names the mesh, and the log says when no refused mesh is left and how many there were. What it costs is in [constraints.md](constraints.md#decals).

## Golden figures

`test/render_golden/GoldenImageTests.cpp` draws these. The first five and `decal_overdraw` are decals placed in the level
`golden_decals`, under its baked light. The three on links are laid by the test's host
(`test/fixtures/render_host/DecalFigure.cpp`), for it lays their links and walls too.

- `decal_room`: a sign on a wall with grime running down over its end, grime wrapped round the corner of a
  pier, two dents that are mostly normal map, and a crate with a sign on its side. Grime under the sign means the order is lost; a
  break at the corner, a clip that does not carry its picture across; dents lit from the wrong side, wrong tangents. Only
  one light there is not baked, low across the dents, to show them. A
  piece lighter or darker than the wall round it does not read the wall's part of the lightmap.
- `decal_glow`: a glowing patch of slime, clear at its edges, over a sign, on a wall of two brushes that each have
  a part of the lightmap of their own. A bright rectangle round the slime means the decal's alpha does not cover its glow; a
  step in the sign's light half way along, that one half reads the other's part.
- `decal_grazing_near`, `decal_grazing_50m`: signs along a wall seen at 12 and 11 degrees, the second 50 m
  away. Stripes or holes in a sign mean the depth bias is too small.
- `decal_under_trim`: a strip a centimetre proud of the wall crosses a sign two metres away, and stands over
  it. A sign over the strip means the bias is too large.
- `decal_across_opening`, `decal_across_opening_discard`: a sign over a link's side and grime over its top, each
  ending where the wall ends. A picture hanging across the opening was not cut. The second is drawn
  without clip distances.
- `decal_far_out`: a sign across the side of an opening in a tilted wall 2 km from the origin. Stripes in it mean
  the depth bias does not cover the rounding of positions that far out.
- `decal_through_link`: `linked_head_on` with a sign on the far room's back wall.
- `decal_overdraw`: `decal_room` in the overdraw view: brighter where a decal covers the wall, and brighter again where
  two do.
- `editor_decal`: Kyusu's viewports of a thin brush that wears the sign, on a placed block. The block is drawn
  from a later queue; a block without a sign means each queue drew its own decals.
