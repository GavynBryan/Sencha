# Decals

A decal is geometry: the surface's own triangles, clipped to the decal's box. The pieces lie exactly on
the surface and keep its normals and lightmap coordinates, so they are lit as the surface under them is.

**Today** a level can hold placed decals, which its cook cuts out of what they lie on, and a decal can be
modelled into a mesh. Kyusu's Entity tool places them, and shows each at once on what it lies on. While the game runs, marks
are cut out of what is struck: bullet holes, scorches, splats. A cue, a response, a particle that strikes something, and a
console command each leave one.

## Decal materials

`"alpha_mode": "decal"` in a `.smat` makes every mesh section that wears the material a decal. It has the
fields of any other material: colour, normal, roughness, metal and glow, lit where it lies. One alpha, the base
colour's, covers them all, the glow included: where it is 0 the wall is untouched. Glass differs: it glows whatever
its alpha.

- **Order.** `StaticMesh`'s `decal_order` says which of two that overlap lies on top, the higher. Give two
  that overlap different orders. It holds between everything a view draws, brushes and placed meshes alike. At one order the tie goes to where their meshes stand in the mesh cache, then to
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

**A new one** placed or added in Kyusu gets the order one above the highest it overlaps, 0 where it overlaps none
(`OrderAbove`, `document/DecalCrowding.h`, judged by the boxes that the warning on crowded decals uses). One placed on
something physics moves is made its child (`DecalParentOn`).

These rules are in one place, for the cook and for Kyusu: `VisibleDecalsOf` and `FaultOf`
(`document/DecalPlacement.h`), `MayLieOn` and `MeshesOfDecals` (`cook/DecalReceiver.h`). Marks share those that hold for
them too: `IsMovedByPhysics` (`physics/MovedByPhysics.h`), and `TakesDecals` and `SectionsThatTakeDecals`
(`render/TakesDecals.h`) for a material and for a mesh.

**What the cook makes** (`cook/DecalCook.h`). For each cell of brushes or placed mesh, and each order, one mesh of the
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

## In Kyusu's viewports

`LiveDecals` (`editor/level_editor/src/render/LiveDecals.h`) cuts the open document's decals out of what its solid view draws, by
the functions the cook uses, so what is seen is what will be cooked (`LiveDecalTest.WhatIsShownOn...` and
`WhatIsCookedOnCleanedBrushes...`). A change to a decal, or to what it lies on, shows in the same frame, with no cook.

| On | Its triangles are | Drawn with |
|---|---|---|
| A brush | kept by `BrushBakeCache` when it bakes the brush | the brushes, so only where a view shows them solid |
| A placed mesh | those the mesh cache keeps (below) | the placed meshes, in every view |

A decal about to be placed is shown among them, in no document ([placement.md](../editor/placement.md#a-decal-shows-on-the-wall-itself)).

**What is searched.** A tree over the decals' world bounds is built and every brush piece and placed mesh is asked of it
once, which gives each decal the surfaces near it. This is done only in a frame where the brushes, a decal's box or a placed
mesh's bounds changed; other frames use the lists again.

**What is cut again.** Each frame the decals are compared with the frame before, and with them, for each decal, the near surfaces
its box meets: where they stand, their triangles, which sections take decals, and whether they stand still. A decal is
cut only when something in that list changed, once a frame at most. A surface's meshes are made again only when one of its decals was cut.
`LiveDecals::ClipCount` counts, and the tests read it.

**What it costs.** An idle frame searches and cuts nothing, so the decals' part of it grows with the decals and the surfaces near
them. A frame in which a brush, a decal's box or a placed mesh's bounds changes also walks every brush piece and placed mesh, which
grows with the level; dragging a decal is such a frame. Milliseconds of CPU for `SceneRenderQueueBuilder::Build`, 4,096 brushes and
200 placed meshes:

| Frame | Without the decal code | No decals | 200 decals | Decals cut |
|---|---|---|---|---|
| Idle | 41 | 40 | 52 | 0 |
| A wall without a decal dragged | 55 | 57 | 64 | 0 |
| A wall with one decal dragged | 61 | 59 | 65 | 1 |
| One decal dragged | | | 54 | 1 |
| Every decal dragged | | | 66 | 200 |

Each is the lowest, over six runs, of a run's median frame (60 to 240 frames), on one core of a Core i7-13620H in the unoptimised `dev` build.
The machine was busy and runs differed by 30 % and more, so read no difference of a few milliseconds from these. "Without
the decal code" is the same build with `SceneRenderQueueBuilder::Build` collecting no decals. An optimised build has not
been measured. `LiveDecalBench` writes a run when `SENCHA_LIVE_DECAL_BENCH_OUT` names a file.

The bench stands a fake in for the upload to the GPU, so the table holds none of it. In the game each new layer mesh makes
two uploads, its vertices and its indices, and each waits for the GPU (`StaticMeshCache::Create`,
`VulkanBufferService::StagedUpload`), as a dragged brush's mesh does. What one `BakeMesh` costs on a device is not measured.

**Where the view and the cook differ:**

- A cook that removes hidden faces drops what another brush covers, and may split a wall into other triangles. What can be seen of a decal is the same.
- A placed mesh past `decals.max_receiver_bytes` keeps no triangles, so its decals are not shown. They are cooked all the same.
- A brush or mesh hidden in Kyusu shows no decals. The cook leaves the brush out too, but cooks the mesh, with its decals.
- The compiled view shows the cooked decals and none of these. Changing a decal marks that view out of date.

**Ghosts, drafts and scene pictures** are documents of their own through the same `SceneRenderQueueBuilder`, so each shows the
decals that lie on what it holds. A prefab's decal meant for the wall it will be placed on lies on nothing in the ghost
and appears once it is placed. A ghost that moves has its own few decals cut again each frame.

**Too many layers.** A decal that lies over more than three others at one place is a warning in the problem list
(`document/DecalCrowding.h`): with it that is five layers, and four is the most whose cost is measured
([constraints.md](constraints.md#decals)). It is judged by the decals' boxes at 64 places over the picture. Only
decals that are drawn count, and two hung from different meshes never count against each other, as they share no surface.
The cook's `decal.crowded_order` is another rule: it is about how many materials one mesh can hold at one order, and says
that the order is uncertain, not that it is slow.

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

`ClipMeshToDecalBox` is the same for a mesh that keeps its triangles, and looks only at those near the box.

## Marks

A mark is what play leaves on a surface. `DecalMarks` (`render/decal_marks/DecalMarks.h`) holds them all, as a World resource on
a machine that presents. They are looks only: never replicated, never saved, and gone when the level changes.

### A kind of mark

A `decal.mark` data asset (`DecalMarkDefinition.h`) says what one looks like:

| Field | Meaning | Unless set |
|---|---|---|
| `material` | The picture: a material whose alpha mode is `decal` | needed |
| `columns`, `rows` | The pictures in the material's textures, in a grid. Each mark takes one of them at random. Leave a clear border round each, or the smaller mipmaps mix neighbours | 1, 1 |
| `smallest`, `largest` | The side of the picture, metres. Each mark is somewhere between | 0.1, 0.1 |
| `depth` | How deep it reaches, metres: half in front of the point struck and half behind. A splat that should go round a corner needs more | 0.1 |
| `roll` | Turned at random by up to this many degrees either way. 0 keeps the picture upright | 180 |
| `lifetime` | Seconds before it begins to fade. 0 keeps it until it makes room for a newer one | 0 |
| `fade` | Seconds it takes to go after that | 0 |

`LeaveDecalMark` leaves one at a point with a normal, on a target if one was struck. Picture, size and roll come from the seed
alone, so machines given the same seed show the same mark. Its answer says why one was not left: too many wait, the asset is
not a loaded `decal.mark`, or its material is not a decal's.

`decals.leave <asset>` in the console leaves one where the player looks.

### Marks from play

The verb `decal.place` (`DecalMarkVerbs.h`) leaves one from content: a cue, a response, or anything else that runs verbs.

| Argument | Meaning | Unless given |
|---|---|---|
| `mark` | The `decal.mark` | needed |
| `point`, `normal` | Where, and which way the surface faces there | needed |
| `target` | What was struck | none: what stands still at the point takes it |
| `seed` | Picks the picture, size and roll | 0: picked by the point, which is the same on every machine |
| `scale` | Of the size the mark authors, for a stronger hit | 1 |

A row for each kind of surface is how metal and wood get marks of their own:

```json
"by_surface": [
  { "surface": "surface.metal",
    "once": [{ "verb": "decal.place", "arguments": {
      "mark": { "data": "asset://marks/bolt_metal.sdata" },
      "point": { "port": "point" }, "normal": { "port": "normal" },
      "target": { "port": "target" }, "seed": { "port": "seed" } } }] },
  { "once": [{ "verb": "decal.place", "arguments": { "...": "the same, with bolt_stone.sdata" } }] }
]
```

Give it the cue's `target`. Without it, a shot at a moving crate marks the wall behind, or nothing. The bolt of the fps
template (`templates/fps/assets/presentations/bolt.sdata`) is the whole example.

It is a cosmetic verb. A machine that presents nothing has no marks and answers `Unavailable`, and still sends the verb to those that
do. What another player sees when the thing struck is not on their machine, or stands elsewhere there, is in
[responses.md](../gameplay/responses.md#what-another-machine-can-be-told-of). On something that spins, or moves metres between
two snapshots, another machine's mark may be on another face than the shooter's.

### Marks from particles

A particle emitter that collides names a `decal.mark` as its `contact_mark`, and its particles leave one where they strike
([particles/runtime.md](../particles/runtime.md#contact-marks)). The fps template has two: scorches from
the sparks of a bolt (`marks/scorch.sdata`) and drops of blood (`marks/blood.sdata`).

### What one lands on

A mark waits until the next extraction, which finds what takes it (`MarkReceivers.h`):

- **With a target**, only the target and what hangs from it, whether physics moves them or not, so the wall behind a crate stays clean.
  It stays clean too when the shot destroys the crate before the mark lands.
  The point struck is where the thing was a moment ago, so the box moves to the nearest point of it that faces the same
  way, a metre off at most, and keeps the direction it was struck from. Half way through a link, the thing has two places, and the box goes to the nearer.
- **Without one**, or on a target that has no mesh, everything at the point that physics does not move. One walk of the still
  meshes serves all the marks of a frame.
- **On a character**, nothing. A point inside a skinned mesh's posed bounds struck the character, and the mark is dropped rather than
  put on the armour or the wall near it. What the character carries outside those bounds takes marks.

Which sections take one is the rule for placed decals. A mark may lie on several sections and several things.

### When one goes

Whichever comes first: its lifetime and fade end; a newer one needs its room ([which gives way](#which-gives-way)); or **any** thing it lies on is destroyed, or has its
mesh reloaded or exchanged. That covers a zone unloading, and a crate carried to another zone keeps its marks. Its age runs on
`PresentationTime::SimulationSeconds`, the clock of particles, so a pause stops it.

Hiding a section hides the marks on it until it shows again. A change of its material does not touch them.

### Which gives way

A mark is `Wanted` or `Optional` (`DecalMarkPriority`). What content asks for by itself, such as a weapon's hole, is wanted. What
particles leave is optional, for a burst of them leaves dozens that nobody would miss. Where there is no room for all, in the
queue, among the living or in a pile, one rule holds:

- a **wanted** mark takes the room of the oldest optional one, and of the oldest wanted one only when no optional one is left;
- an **optional** mark takes only the room of another optional one. Where wanted ones hold all of it, it is not left.

Wanted marks also land first when more wait than a frame may land. So a hole looks and lasts the same whether or not sparks fly round
it. The other side of it: once wanted marks that never fade fill `decals.max_pieces`, particles leave none. Give marks a
lifetime.

### How it is drawn

A mark is one to four **pieces**. A piece lies on one section of one thing and has at most 32 vertices and 96 indices
(`CutIntoPieces`). `EmitMarkPieces` puts a piece in the queue right after the mesh it lies on, with that mesh's place, clip plane and lightmap,
so a mark goes wherever the mesh is drawn: in a linked view, on both halves of a crate in a portal, cut where the wall is.
Each piece is culled by its own bounds, and is one draw. It never goes into an outline. Nor is it in the pictures
[reflections](reflections.md) are made of, which are taken once and show only what stands still.

Marks draw over every placed decal, a newer one over an older. Opacity scales the alpha of the material, which covers its glow as well.

### Slots

`DecalMarkBuffers` is a vertex and an index buffer that the CPU writes and the GPU reads in place, cut into slots of one piece each, 2 KiB. Any
slot can be given up at any time, so nothing waits for an older mark to go.

A frame that the GPU has not finished may still draw from a slot given up, so `DecalSlotPool` hands it out again only when the
newest frame begun by then has finished. Marks are updated in extraction, before the frame's own number is known, so that is the frame
before. With F frames in flight the slot comes back F - 1 extractions later. If N pieces land and N go in each frame, L living ones
and N (F - 1) given up are in use, and the pool has L + N F: a new piece never waits for a slot.

When the window gives no image to draw to, frames are extracted and none begins, so no slot comes back. New marks then wait with
those past a frame's share.

The limits are in [constraints.md](constraints.md#marks).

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
`golden_decals`, under its baked light. Those on links and on the polished floor are laid by the test's host
(`test/fixtures/render_host/DecalFigure.cpp`), for it lays their links and walls too. The marks are left by it as well
(`MarkFigure.cpp`).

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
- `decal_on_polished_floor`: a sign flat on a floor that mirrors the block and the wall behind it. Reflections across
  its paint, brighter or darker, mean what is added to the floor does not heed what the decal covers.
- `marks_wall`: dents left by play beside a link's opening: a pile of three with the newest and smallest on top, one half faded
  and one nearly gone, one that ends at the wall's edge. A pile in another order means marks sort by something other than
  their age; five as dark as one another, that opacity does not reach the shader.
- `marks_crate`, `marks_crate_discard`: `linked_straddle_head_on`'s crate with five dents, two of them over the line
  where the opening's plane cuts it. A dent that stops at that line, or hangs in the air past it, was not cut with its crate. The
  second is drawn without clip distances.
- `decal_overdraw`: `decal_room` in the overdraw view: brighter where a decal covers the wall, and brighter again where
  two do.
- `editor_decal`: Kyusu's viewports of a thin brush that wears the sign, on a placed block. The block is drawn
  from a later queue; a block without a sign means each queue drew its own decals.
- `editor_live_decals`: placed decals in Kyusu's viewport, with no cook: a sign on a wall with grime over its end, grime round
  the corner of a pier, a tilted sign on a block. At the lower left a sheet painted with the sign stands before a block with grime of a lower
  order. Grime over that sign means decals of the placed meshes cover those of the brushes whatever their order.
