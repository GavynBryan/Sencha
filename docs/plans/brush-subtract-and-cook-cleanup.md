# Brush subtraction and cook-time geometry cleanup

Status: **all four slices built, 2026-12-13; the owner's playtest is pending.**
Face-based links (section 8) have only been tested headlessly.

Source facts below were read on `main` at d8450360b. Anything marked
**[check]** was not verified and must be read before it is relied on.

## 1. Outcome

A mapper builds rooms, alcoves, doorways and windows from ordinary brushes and
never thinks about a wall's topology.

- Drop a box through a wall, add **Subtract** to its modifier stack, and the
  wall has a doorway. Move, resize or delete the box and the wall follows.
- Draw a floor outline, give it a height, add Subtract, and a room is carved
  out of whatever solid it sits in.
- The authored brushes are never altered. Apply is the explicit, undoable way
  to bake a cut into a brush.
- The cook bakes every cut. The runtime never sees a boolean.
- At cook, static brush geometry is cleaned up (hidden faces removed,
  T-junctions resolved), switchable per compilation profile, and the mapper
  can look at the compiled result.

## 2. Decisions

Settled with the owner:

1. **One kind of geometry: the brush.** No room, sector, passage or opening
   object. The owner dislikes the spatial model's spaces, shells and openings
   and does not want Kyusu's authoring, or the agent skill, built around them.
2. **Subtract is a modifier-stack entry on the cutter**, a peer of Array and
   Mirror.
3. **The viewport shows what the cook evaluates.** One function, read by both.
4. **Hidden-face removal and T-junction resolve default on; each can be
   turned off per compilation profile.** Off means exactly what was authored.

Recommended here, and the plan assumes them unless the owner says otherwise:

5. **The entry is named `subtract` and has no operation field.** Union is what
   hidden-face removal already does for every brush. Intersect has no consumer.
   Leaving both out is what removes ordering (section 4.2).
6. **Coplanar merge, step (c): only the within-brush form is built**, on by
   default (owner, 2026-12-12). Merging across brushes is not built. Section 7.4.
7. **Cleanup switches are per profile only.** No per-map or per-brush switch.
8. **Solver: Manifold**, behind one file, editor-only (section 5).

Awaiting an explicit yes:

9. **Remove spaces, shells, openings and generated walls** (slice 3). This
   deletes a declared capability and components that are saved in scene files,
   which CLAUDE.md requires to be escalated. Slices 1 and 2 do not depend on it.

## 3. What exists today

All paths are under `editor/level_editor/src/` unless they say otherwise.

**Brushes.** `BrushMesh` (`brush/BrushMesh.h`) is an orientable polygon mesh:
position-only vertices, faces as loops with a `FaceMaterial`, concave allowed,
closed for a solid and open for a surface. UVs are never stored;
`UvProjection` (`brush/FaceMaterial.h`) projects them from position at render
and cook time, in the brush's local frame. `UvProjectionToWorld` and
`UvProjectionToLocal` carry a projection between frames. A `BrushRecord` holds
a mesh and a `BrushModifierStack`, and may be shared by several entities.

**Modifier stack.** `BrushModifier` is `{Enabled, variant<MirrorModifier,
ArrayModifier>}` (`brush/BrushModifier.h`). Adding a kind is a variant
alternative, a row in `BrushModifierKinds()`, and a rows file under
`authoring/`. `BrushStackSignatures` sorts each kind's parameters into the
Topology or Placement revision domain.

**Evaluation.** `EvaluateBrushModifiers(source, stack, policy)`
(`brush/BrushEvaluation.h`) is pure and sees one brush only. It returns
pieces (mesh pointer plus brush-local placement), per-mesh provenance, and
`ToSource` element maps. `BrushMeshStore::Evaluated` caches one result per
record by revision.

**Role.** `BrushRole { Solid, Volume }` lives on each evaluated mesh. An
entity is a volume when it has the `BrushVolume` component
(`EditorScene::RoleOf`, `document/EditorScene.cpp:668`). Volumes are evaluated
per entity by `VolumeEvaluations` (`document/VolumeEvaluations.h`), because
role is the entity's and a record may be shared. Volumes draw translucent
(`render/VolumeRenderer.cpp`) and are skipped by the cook.

**The single read point.** `EditorScene::TryGetBrushPieces(entity, policy)`
(`document/EditorScene.cpp:440`) is what the viewport, picking and
`CollectCookBrushes` (`document/BrushCookInput.cpp:68`) all call. The viewport
passes `Interactive(n)`; the cook passes `Cook()`.

**Retained viewport state.** `BrushPlacementKey`
(`document/BrushPlacementFacts.h`) is the identity every retained layer
compares. `BrushBakeCache` bakes each distinct mesh once by mesh signature, per
record, or per entity for an evaluation of its own.
Moving an entity changes only `World` in the key. Nothing today depends on
another brush.

**Geometry kernels in tree.** `BrushOps::Clip` (plane clip of a general mesh,
caps with holes bridged), the face-local carve kernels (`brush/CarvePolygon.h`),
`SurroundPolygonsWithHoles` (`brush/CarveSurround.h:145`, holes bridged into
simple faces), `BrushTessellate`, `BrushValidateAndRepair`,
`BrushWeldVertices` (tolerance 1e-4), `FlattenBrushPieces`. There is no mesh
boolean and no cross-brush geometry apart from shell generation.

**Commands.** `ValueCommand<T>`, `CompositeCommand`, `CommandStack` pending
edits. `EditorScene::SetBrushRecord` replaces mesh and stack together and has
no command wrapper yet. `DetachSharedBrushCommand` exists. There is **no Apply
command for any modifier**.

**Problems.** `ProblemList` (`editor/common/src/problems/ProblemList.h`) takes
a whole set per named source. `LevelWorkspace` publishes world, lighting and
component sources; there is no brush source. The modifier row already shows a
"Not shown" note for the piece budget. Theme colours `ProblemWarning` and
`ProblemError` exist. No viewport mark for an invalid brush exists.

**Cook.** Per zone document: `CollectCookBrushes` evaluates, builds lightmap
charts per face, and tessellates each piece in world space. Then
`ExecuteDocumentCook` (`document/DocumentCook.cpp`) clusters whole pieces into
grid cells by bounds centre (`engine/src/assets/cook/BrushClustering.cpp`),
lays out the lightmap atlas, bakes each cell's render mesh and its collision
from the same triangles, then navigation, occlusion, lightmap and probes. The
only weld is an exact `memcmp` of the whole vertex per material section
(`engine/src/assets/cook/MeshCook.cpp`). There is no hidden-face removal, no
T-junction handling and no face merging. Zones are separate documents; nothing
splits or stitches geometry across them.

**Profiles.** `CookProfile` (`editor/common/src/project/CookProfile.h`) holds
`TargetSteps` and `OutputPolicies` and nothing else. Project profiles are the
`cookProfiles` array of the `.senchaproj`. Deselecting a step means "keep the
last output", so a cleanup switch cannot be a step.

**Cooked view.** `SceneRenderQueueBuilder::SetLightmapPreview`
(`render/SceneRenderQueueBuilder.h`) replaces the live brush queue with the
last cook's cells and tracks staleness.

**Material opacity.** `MaterialAlphaMode { Opaque, Mask, Blend }`
(`engine/include/render/Material.h`).

## 4. Subtract: design

### 4.1 Authored data

`SubtractModifier` is a new variant alternative with no parameters, JSON kind
`subtract`. A brush whose stack holds an enabled Subtract is a **cutter**.

- **Subtract is the last entry.** The stack adapter inserts new entries above
  it and refuses to move anything below it.
- **A cutter is a volume.** `RoleOf` answers `Volume` for it, from the stack.
  Do not add `BrushVolume` to cutters; that would be the same fact stored
  twice. `RoleOf` stays the one place role is decided.
- The cutter's stack above Subtract evaluates as usual, so its pieces are the
  cutting solids. Array above Subtract is a row of windows.
- Disabling the entry makes the brush an ordinary solid again.
- Subtract folds into both signature domains, since it changes role.
- The sidecar gains a kind and nothing else. No scene format bump. **[check]**
  what `BrushModifierSerialization.cpp:198` does with an unknown kind on load,
  and state the behaviour for an older editor opening a newer file.

### 4.2 The rule

For every solid piece of every brush: the result is the piece minus the union
of every cutter piece that qualifies. Subtracting a union has no order, so
there is nothing for the mapper to manage. A cutter qualifies when all hold:

- it is in the same zone document;
- it is effectively visible (the cook already skips hidden brushes, and the
  viewport must agree);
- its bounds overlap the piece's bounds;
- the target is not a descendant of the cutter. A door frame, Dock, door
  mount or nav link parented to a cutter travels with it and is not cut. A room
  with no Subtract is not a cutter, so it opens a passage parented to it.

A target's own stack is evaluated first; cuts apply to its final pieces. A
cutter through one copy of an arrayed wall cuts that copy only, and that copy
stops sharing the array's mesh.

Because a hidden cutter stops cutting, the view instrument gets a "cutters"
toggle that hides how cutters are drawn without hiding the entities.

### 4.3 Where it evaluates

Per-brush evaluation stays pure and cached per record. Cuts are a second
stage, shaped like `VolumeEvaluations`:

- **Kernel** (`brush/`, pure, no scene): takes one target mesh, the cutter
  meshes transformed into the target's local frame, and the material inputs of
  4.5. Returns a `BrushMesh` in the target's local frame, a face and vertex
  map back to the target's source mesh, and a status. Working in the target's
  frame keeps its face projections valid and its untouched vertices exact.
- **Per-entity cache** (`document/`): keyed by a content hash of the target
  piece's mesh signature and world transform, each qualifying cutter piece's
  mesh signature and world transform in a stable order, and the policy. It
  owns the minted meshes and returns a `BrushEvaluated`, so every consumer of
  `TryGetBrushPieces` is unchanged.
- **Invalidation:** `BrushPlacementKey` gains the cut-input hash, so retained
  layers refresh when a cutter moves. A scene-level cutter set carries a
  version; a target's hash is recomputed only when that version or the
  target's own key changes. Work per frame is then proportional to the pieces
  whose inputs changed.
- **Read point:** `TryGetBrushPieces` routes solids through the cut cache.
  Viewport, picking and cook follow with no second path.

Element maps: a surviving face maps to its source face; a reveal face (one a
cutter made) maps to none. Tools that edit elements keep working on the
authored mesh, as they do for generated pieces today. The source piece keeps
its placement but may draw a cut mesh, so every element fact (picking targets,
handles, pivots, source bounds) reads the record's mesh through
`BrushEvaluated::Source()`, never the source piece's mesh. Face strokes follow
the evaluated faces; in Edge and Vertex modes a reshaped body also draws the
record's edges, so what a drag grabs is visible. A cut is per entity while a
record may be shared, so `BrushBakeCache` keys an entity's own evaluation
apart from its record's (`BrushBakeKey::Owner`).

### 4.4 Limits

- A cut has a triangle budget (target plus cutters), with a lower interactive
  value behind a cvar beside `editor.brush.preview_piece_budget`. Over the
  interactive budget the target shows uncut with a "not previewed" note. Over
  the cook budget the cook refuses, as it does for the piece budget.
- A boundary test covers each limit. Record the limits in the brush doc.

### 4.5 Faces and materials

- A surviving face keeps its `FaceMaterial` verbatim. UVs come from position,
  so texture does not move when a hole is cut or a cutter moves.
- A reveal face takes the material painted on the cutter face it came from,
  with that face's projection carried into the target's frame through the
  existing world bridge. A cutter never renders, so its face materials are
  free for this.
- An unpainted cutter face gives a reveal the material of the target's
  largest source face, with a world-aligned projection for the reveal's normal
  at that face's scale. The choice depends only on the target, so it does not
  flicker during a drag.
- A reveal is the cutter's face seen from behind. Check handedness the way
  `MirrorFaceProjection` does, and assert texture direction numerically in a
  test.

### 4.6 Invalid input

Nothing is ever shown or cooked half cut. An open target piece (a lone face,
or a room with a face separated) is not a failure when a passage reaches it:
each of its faces is cut as the front of a closed slab behind it, and a face
lying flush against a passage opens only that passage face, never another arm
of the passage behind it. A violet (outward) cutter skips open brushes: a
loose face is not a solid to cut a hole in (2026-12-12). On any of these the
target is left uncut:

| Case | Severity |
| --- | --- |
| Cutter mesh is not closed, or has no volume | Error |
| Solver status is not `NoError`, or the rebuilt mesh fails validation | Error |
| Cut exceeds its triangle budget | Warning in preview, refusal at cook |
| Target is entirely cut away (valid: the piece emits nothing) | Info |

The mapper sees: the cutter drawn in `ProblemError` or `ProblemWarning`, a
note on the Subtract row saying why, and an entry from a new brush source in
`ProblemList`. The cook refuses on any Error, through the existing
`CookBrushFailure` path.

### 4.7 Apply

`Apply` on a cutter is one undo step, a `CompositeCommand`:

1. For each target it cuts: detach the record if shared, then replace the
   record with the flattened result of **that cutter alone**, with an empty
   stack. Other cutters keep cutting the baked brush.
2. Reparent the cutter's children to its parent, keeping world transforms.
3. Delete the cutter.

Applying to an arrayed target bakes the array. The row says so before the
click.

An Inner cutter (a passage) draws faces of its own, so Apply keeps it: the
rooms it opens are baked as above, and it is baked opened by them, with an
empty stack, an ordinary brush from then on (2026-12-12).

## 5. Solver

Manifold, Apache-2.0. Verified from its headers and README on 2026-12-11:

- No required dependencies; the parallel backend is off by default.
- `MeshGL64` is double precision with `uint64_t` indices; internal positions
  are double.
- Output triangles carry `runOriginalID` and `faceID`, so each can be traced
  to its input mesh and input face.
- `Manifold::BatchBoolean(vector, OpType)` exists.
- `Status()` returns an `Error` enum (`NoError`, `NotManifold`,
  `NonFiniteVertex`, `ResultTooLarge`, and others).
- Coincident faces are settled by symbolic perturbation. The wiki states
  "touching cubes are merged, equal-height differences produce through-holes".
  Grid-snapped cutters hit that case constantly.
- Latest tag seen: v4.0.0.

Rules:

- **One wrapper file is the only includer of Manifold headers**, in `brush/`,
  speaking `BrushMesh` and plain types. Same shape as the physics firewall.
- Fetch it with `FetchContent`, pinned to a commit, linked privately to the
  level editor. It must never reach the runtime. Set `MANIFOLD_PAR`,
  `MANIFOLD_TEST`, `MANIFOLD_CBIND`, `MANIFOLD_PYBIND` and `MANIFOLD_DOWNLOADS`
  off. Its `BUILD_SHARED_LIBS` option defaults on and is a global CMake
  variable: scope it so it does not change Sencha's own targets.
- Add it to `NOTICE`. Build it under the mingw preset as well as `dev`.
- Run the editor dependency fitness tests.

**Gates, all proven by tests in slice 1 before anything is built on top:**

1. **Determinism.** The same inputs give a bitwise identical `BrushMesh` on
   repeated runs. Manifold's documentation does not promise this.
2. **Exactness.** Target vertices not on a cut boundary keep their exact bits.
3. **Flush cases.** A cutter face coplanar with a wall face gives a clean
   through-hole with no sliver.

If a gate fails, stop and report. Do not paper over it with a tolerance.

**Known traps:**

- **Collinear loop vertices.** `BrushTessellate` drops them
  (`brush/BrushTessellation.cpp:90`). A vertex that is collinear in one face
  is a real corner in its neighbours, so the dropped vertex makes the triangle
  mesh non-manifold by index and Manifold will reject it. The triangulation
  fed to the solver must use every loop vertex. Extend the tessellator with
  that option; step (b) of cleanup needs the same thing.
- **Inner shells.** A cutter wholly inside a target leaves a closed cavity
  whose faces point inward. `BrushOrientFacesOutward` picks a sign by signed
  volume and must not be run on results. Validation must accept inner shells.
  `docs/plans/sencha-level-editor/03-brush-representation.md` already flags
  outward orientation as a risk for this work.
- **Polygon rebuild is ours to write.** Group output triangles by
  (`runOriginalID`, `faceID`), trace each group's boundary loops, tell outer
  loops from holes by signed area in the face plane, and bridge holes with the
  mechanism `SurroundPolygonsWithHoles` and the clip caps already use. If
  those are two copies today, extract the shared part first. One group can be
  several faces.
- **Do not call `Simplify`.** It would move or remove authored vertices.

## 6. Authoring surface

- Subtract appears in the modifier menu through the kind table. Its rows
  file shows how many brushes it cuts, any problem, and Apply.
- **Outline primitive.** `BrushPrimitive` is `{ Box, Plane, Cylinder }`. A
  floor outline with a height needs a new Brush tool variant: click the
  outline's points on the work plane, close it, drag the height. It builds an
  ordinary closed prism brush. A concave outline is fine because faces may be
  concave.
- A cutter is selected, moved, resized and edited with the existing tools. No
  new tool.

## 7. Cook cleanup: design

### 7.1 Where it runs

Cleanup is a pure function over the zone's world-space polygon pieces. It
runs at collection, after cuts and before anything derives data from faces:

1. Per-brush stack evaluation.
2. Cuts.
3. **Cleanup: hidden faces, then merge, then T-junctions.** Cook only.
4. Lightmap charts, so buried area takes no atlas space.
5. Tessellation.
6. Cell clustering, unchanged. Each cleaned piece keeps its owner, so the
   cell it lands in does not change.
7. Atlas, render mesh, collision, navigation, occlusion, lighting.

Collision and navigation keep reading the same triangles as rendering. Do not
fork a second geometry source for them.

`CollectBrushGeometry` transforms, charts and tessellates one piece at a
time. Cleanup needs every piece as world-space polygons first, so collection
is restructured into gather, clean, then chart and tessellate. **With every
switch off the cooked cells must be byte-identical to today's.** A test holds
that; it is what "exactly what they authored" means.

Cleanup does not cross zone documents. That is correct for hidden faces: the
neighbouring zone may not be loaded.

### 7.2 (a) Hidden faces

- Group pieces into islands by bounds overlap. For each island, union its
  closed, fully opaque pieces through the solver wrapper
  (`BatchBoolean`), then hand each piece back the faces that survive, by
  `runOriginalID`. This removes buried faces, the covered part of partly
  buried faces, and faces pressed flush together, in one mechanism shared with
  Subtract.
- A piece is an occluder only if it is closed and every face's effective
  material is `Opaque`. A wall behind glass stays. The function is given
  opacity as data by its caller; it does not load materials.
- A piece that is open, not opaque, or that the solver rejects passes through
  as authored, and still gets step (b).
- Two same-facing faces in one plane with different materials are a mapper
  error the union settles arbitrarily. Report it as a Warning.
- Cache per island by content hash if a measurement shows cook time matters.

*Built 2026-12-12* (`brush/BrushCleanup.*`, faces rebuilt through
`brush/SolidFaces.*`, which the Subtract kernel now shares):
- What a brush is decides what it hides; nothing asks whether a brush is a
  room. (*Agreed 2026-12-13*, replacing a first version that needed sealed
  rooms.) A closed outward brush of opaque faces is a **solid**, filled all the
  way through. A brush that encloses nothing outward, such as a room (sealed or
  not) or a loose face, is a **surface**, seen only from the side it faces. A
  glass block is neither: it keeps every face and hides nothing.
  - A surface loses what a solid covers of its front. This is a Subtract with
    the surface turned round, so the air before it is what is cut.
  - A solid loses what is pressed flush against the front of an opaque surface
    face. Opacity is read per face there, so one window leaves the rest of a
    room hiding what it should.
  - Surfaces never hide each other, so two rooms lying flush keep their walls.
  - Each is cut in its own frame, against its neighbours as placed, so a room
    off the grid works and no order matters.
- Consequences. A room left inside a solid that was never cut out would lose
  every face; it keeps them all and warns `brush.cleanup.buried_surface`. A box
  pressed against the front of a freestanding one-sided sheet loses that face,
  so from behind the sheet the box looks hollow: give the sheet thickness, a
  double-sided material, or give it Detail cleanup. A double-sided face is never cut. A
  pillar sunk through a floor keeps the stub below it.
- **Cleanup groups** (`BrushCookSettings::Cleanup`, the `brush_cook`
  component; Main when absent). Steps (a) and (b) run within a group: a brush
  hides and fits only brushes of its own group. A group that trims against Main
  also loses what Main hides and is fitted to Main, never Main to it. Detail is
  the built-in group that trims; a named group is the level's
  (`settings.cleanup_groups`) and trims or not as it says; None cooks as drawn
  and touches nobody. A dividing wall given Detail leaves the floor whole beneath
  it, where baked light can leak; it is for pillars and trim.
  (*Changed 2026-12-14*: Detail was a tag, `detail`, and Detail brushes did not
  clean each other; they now do. A scene with the tag loads it as Detail.)
- **Collision and visibility** (`BrushCookSettings::Collision`, `VisibleInGame`).
  What is drawn and what collides are two streams. Each is cleaned on its own,
  so a brush that does not collide as drawn (Box, Hull, None) cuts nothing from
  its neighbours' collision, and a hidden brush nothing from what is drawn. Box
  and Hull shapes clean among themselves, in a group of their own. With every
  brush at the defaults and every material opaque and one-sided the two are one
  stream, cleaned once. Rendering, lightmaps and occlusion read the drawn
  stream; collision and navigation the other, where every material is opaque.
  (*Changed 2026-12-18*: Box and Hull shapes joined uncleaned, and a see-through
  material hid nothing from collision either.)
- A face that survives whole keeps its loop. A vertex the union makes on an
  edge such a face keeps is inserted there, so the piece has no T-junction of
  its own.
- Opacity is read from each material's `.smat` (`alphaMode`). A material that
  cannot be read is not opaque, so a missing file can only leave faces in.
- The warning is `brush.cleanup.drawn_twice`, naming both brushes. A brush the
  solver cannot read, or an island it refuses, cooks with every face and warns
  `brush.cleanup.uncleaned`.

### 7.3 (b) T-junctions

Runs last, after (c), over every piece including open surfaces.

- A tolerance (the existing weld tolerance, 1e-4) decides that two vertices
  coincide, or that a vertex lies on another face's edge. The position
  written is always a **bit copy** of one canonical vertex, chosen by stable
  order (entity, piece ordinal, vertex index). No averaged or computed
  positions on a seam.
- Vertices are never welded. Each face keeps its own vertices with their own
  normals, UVs and materials; they only share position bits.
- An inserted vertex is collinear in its face, which is why the tessellator
  must keep collinear vertices (section 5).
- Use a spatial hash. State the complexity in the change.

*Built 2026-12-12.* Cells are 1 world unit. The snap visits at most eight
cells per vertex and each edge walks the cells along it: O(V + the sum over
edges of length / cell + the points in the cells visited). Only vertices a
face uses take part: a merge leaves its removed vertices in the list, and
they must not split the edges they were removed from.

### 7.4 (c) Coplanar merge: within one brush only

Decided 2026-12-12 from a loop-cut arch: its floor was four coplanar strips,
and step (b) would have put each strip's corners into both rooms' floors.

**Built, on by default: redundant edges within one piece.** Runs after (a) and
before (b), so (b) only sees vertices that carry shape.

- Two faces of the same piece merge when they share an edge, lie in one plane
  and have the same material and the same UV projection, compared exactly: no
  tolerance decides that two projections match.
- A vertex then leaves the piece when every face using it passes straight
  through it, the rule `BrushOps::DissolveEdge` applies while authoring.
- Merge order is stable (face index), so the result is deterministic.
- The authored record is never touched; the compiled view shows the result.

**Not built: merging across pieces.**

- Cells own whole pieces. A face merged across pieces has no single owner, so
  only a form bounded by the cell could exist.
- It changes material boundaries and lightmap charts.
- Step (b) puts back most of the vertices a merge removes wherever other
  geometry meets the face.

### 7.5 Profile switches

`CookProfile` gains its first parameters, a `BrushCleanup` block with
`RemoveHiddenFaces`, `MergeRedundantFaces` and `ResolveTJunctions`, all
defaulting true. In the
project file it is `brushCleanup` with those keys; an absent block or key
means the default, so existing projects load unchanged.

- The block travels in `DocumentCookRequest` and joins the cell step's
  fingerprint in `document/DocumentCookFingerprints.cpp`, so changing a switch
  re-cooks cells.
- The profile editor gets a toggle for each. Built-in profiles keep the defaults
  and stay read-only.
- **[check]** that `Project.cpp` round-trips a profile without dropping keys
  it does not know.

*Built 2026-12-12.* The check found that it does drop them: profiles read
and write only the keys they know. Deferred (`docs/deferred.md`). The
fingerprint needs no term of its own: the cell step hashes the cooked
triangles, so a switch or a material's opacity re-cooks cells exactly when
it changes what they hold. Cleanup warnings travel with the cook's
diagnostics, cache hits included.

### 7.6 Compiled view

Generalise the lighting preview's source into a "compiled" display mode in the
view instrument: the last cook's cells for the active profile, with or without
lightmaps, with the existing stale badge. The wireframe overlay must draw the
cooked triangles in this mode, or the view cannot show what cleanup did. It is
a snapshot of the last cook, not a live result.

The existing rule "preview equals cook" is restated in the cook doc: the
viewport shows stacks and cuts; cleanup only removes faces nobody can see and
adds seam vertices.

*Built 2026-12-12* as two View actions. **Compiled** swaps the live brushes
for the last cook's scene. **Baked Lighting** turns its lightmaps on and off,
and from the live view opens the compiled view lit. In the compiled view the
wireframe draws every edge of the cooked meshes, read from the files the cook
wrote, in amber. The stale notice now names the compiled view.

First look on screen: Compiled did nothing. Two causes. It only knew a cook
made since the editor started, so after a restart it was greyed out; and in
a Solid view lit cells look exactly like the live brushes, while the amber
edges drew only in Wireframe views. Now it shows the focus level's
published cook from disk (a level's `.smap`, or the zone's scene named in
the cooked world manifest, so world cooks count too). A cook from an
earlier session reads stale, since nothing says it matches the level. Solid
views draw the amber cooked edges over the surfaces as well.

Second look: still nothing, and the log said why. The preview parsed the
cooked scene as JSON text, but the cook has written a binary `.smap` since
the scene format changed, so every load failed. The engine now has
`LoadSceneSmap`, the editor-registry reader of a `.smap` beside
`LoadSceneJson`. A cook's new cell meshes also never reached the editor's
asset system until a restart rescanned the cache; `MountCookedScene` now
mounts a published scene with every cooked dependency it names, after
synchronous and background cooks alike, level or world. Confirmed working
on screen 2026-12-12.

## 8. Removing the spatial model (slice 3, needs the owner's yes)

Remove: the `space`, `shell`, `opening` and `generated_wall` components
(`document/SpaceComponents.h`), `brush/ShellGeneration.*`,
`document/SpaceWalls.*`, the Space tool, `authoring/OpeningEditorAdapter.*`,
the `Space*` files under `operations/`, their tests, and the follow-up that
rebuilds walls after each command.

Keep: `BrushVolume` and the `Volume` role (cutters use the role; triggers and
other volumes are planned), and Part A of `level-spatial-model.md` (operations,
change sets, drafts, the proposal tray), which knows nothing about spaces.

Work to trace before deleting anything:

- **Old scenes.** Scenes saved with these components must still load. Drop
  the components on load, keep every wall brush as a plain brush, and keep a
  former space as a plain volume. Add a fixture of an old scene. No Loss
  Function level uses them (checked 2026-12-11).
- **Links.** `document/LinkAuthoring.cpp` and
  `test/editor/WorkspaceLinkToOpeningTests.cpp` author a zone link from an
  opening. Find what the link needs from it and re-base that on a brush or a
  cutter. If the answer is not obvious, ask the owner.
- **Queries.** Reachability, crossings and floor plans read solid geometry
  and navigation and stay. Anything that answers "which space" goes. The
  proposal tray's count of space diagnostics goes with it.
- **The agent skill.** `.claude/skills/kyusu-level/` is rewritten around
  brushes, cutters and modifier stacks, so an agent authors the way the owner
  does. Its generated reference is held current by
  `kyusu_batch.SkillReferenceIsCurrent`.
- **Docs.** Mark Part B of `level-spatial-model.md` superseded by this plan,
  and fix `docs/editor/level-design.md` where it names the Space tool.

*Built 2026-12-12, with the owner's yes.* What went and what took its place:

- **Removed:** the four components, `ShellGeneration`, `SpaceWalls`, the Space
  tool and its drag interaction, `OpeningEditorAdapter`, the `Space*` files
  under `operations/` (`space.create`, `space.move`, `space.resize_face`,
  `opening.create`, `opening.move`, `shell.detach`, `shell.rebuild`,
  `space.propose`, `space.graph`, `level.diagnostics`, `deps`), the command
  stack's execute follow-up that rebuilt walls, the maintained-component
  rule, the proposal tray's diagnostics delta, `walls` in mutation answers,
  `wall_count` in `level.summary`, and the space fields of `view.context`.
  Names no longer have to be unique; an ambiguous `@name` is refused as before.
- **Old scenes.** `IsRetiredComponent` names the four keys; a scene carrying
  them loads without them and the next save leaves them out. The file itself
  is not rewritten on load. A former space keeps its `volume` tag, so it is a
  plain volume; its walls stay plain brushes under it. Fixture:
  `test/fixtures/retired_spatial_model/hall.sscene`
  (`DocumentPersistenceTest.AnOldSpatialModelSceneLoadsAsPlainBrushes`).
- **Links stand on a brush face** (the owner's decision). `LinkFaceOf` reads a
  face as a frame: origin at the middle of its bottom edge, +Y world up, +Z
  level and pointing away from the air the face borders: the outward normal
  on a volume or a cutter, against it on a solid brush (an inner room
  included), so the aperture's front always looks at the traveller. A face
  leaning more than about 10 degrees is refused (`link.face_not_upright`).
  `link.place_at` takes `brush_a`, `face_a`, `brush_b`, `face_b`;
  `dock.place_at` takes `brush` and `face`; Kyusu's face verbs are Mark Face
  for Link and Link to Marked Face.
- **New operations** so an agent authors as the owner does: `brush.box inner`,
  `brush.subtract`, and `entity.move` (the gizmo's move commits through the
  same `MoveEntities`).
- **Kept for now:** the `level.conventions` lengths nothing reads any more
  (`docs/deferred.md`).

## 9. Slices

Finish every slice before asking the owner to playtest. Each slice ends with
the build and focused tests passing; CI is currently red at configure for an
unrelated reason, so verify locally.

**Slice 1: Subtract end to end.**
Solver wrapper and the three gates; the tessellator option; the kernel and
polygon rebuild; `SubtractModifier`, serialisation, signatures, `RoleOf`; the
cut cache and its key term; material rules; the brush problem source, the
cutter tint and the row note; cook through the same read point.
Acceptance:
- a box through a wall gives a doorway in the viewport and in a cooked,
  loaded level, with collision and navigation through it;
- moving, resizing and deleting the cutter updates the wall, and the wall's
  record is byte-identical before and after;
- cook and viewport produce identical triangles for a cut brush;
- table-driven kernel tests: flush cutter, cutter inside (cavity), cutter
  containing the target, two overlapping cutters in both orders, concave
  cutter, open target refused, child of the cutter not cut;
- a measured cutter drag in a room-sized scene (about 500 brushes and 20
  cutters), with scenario, method and result recorded. Proposed bar: the cut
  and re-bake stay under 2 ms a frame in the profile preset.
  *Measured 2026-12-13* by `BrushCutDragBench` (`test/editor`, records when
  `SENCHA_BRUSH_CUT_DRAG_BENCH_OUT` names a file): twenty rooms of 25 brushes
  and one doorway cutter each; a frame is the transform refresh, the reach
  query, the cut and the draw set's re-bake up to the mesh handed to the GPU,
  whose upload is not counted. Profile preset, i7-13620H, pinned to one core
  while another build loaded the machine; the range of eight runs' medians:

  | Dragged | Brushes re-cut a frame | Median frame |
  |---|---|---|
  | nothing | 0 | 0.86-1.08 ms |
  | one doorway cutter | 2 (the wall and the cutter) | 1.31-1.60 ms |
  | one cutter in a room's corner | 4 | 0.95-2.04 ms |
  | all twenty cutters at once | 40 | 3.9-8.9 ms |

  So one cutter adds about half a millisecond to the pass over 520 entities
  that every frame makes, and the bar holds for it at the median. The corner's
  99th percentile reaches 2.1-2.7 ms, and twenty cutters dragged together are
  over the bar.

**Slice 2: Apply and authoring.**
The Apply command with undo and redo tests, including a shared record and a
cutter with children; cutters under Array and Mirror; the outline primitive;
the cutters view toggle.
*Built 2026-12-12.* Apply on an Inner cutter (a passage) does not delete it,
since it draws the passage: it bakes the rooms it opens and itself, and stays
as an ordinary brush. Baking one of two cutters through a wall leaves the same
shape cut by the other, triangulated another way.

**Slice 3: Remove the spatial model.** Section 8. *Built 2026-12-12.*

**Slice 4: Cook cleanup.**
Collection restructure with the byte-identical test; hidden faces;
T-junctions; the profile block and editor toggles; the compiled view.
*Built 2026-12-12.* Every acceptance item below has a test
(`test/brush/BrushCleanupTests.cpp`, `test/level_cook/BrushCleanupCookTests.cpp`,
`BakedLightingCookTest.ACutWallAndACleanedLevelBakeTheirLightmap`).
Acceptance:
- overlapping and flush brushes cook with no interior faces, and a face
  behind a non-opaque brush survives;
- every seam vertex pair is bit-identical, and no vertex was welded;
- each switch off, alone and together, gives a valid cook;
- a cut wall and a cleaned level both pass through lightmap bake.

## 10. Deferred

Write these into `docs/deferred.md` in the slice that creates them, and
report them in the handoff.

| What | Trigger | Consumer |
| --- | --- | --- |
| Intersect operation | a level needing a shape only intersection gives | Subtract modifier |
| A passage pushed through an open brush | a passage's end standing inside an open room | Subtract on an Inner brush |
| Cell-bounded coplanar merge | a cooked level whose brush or collision triangle count shows in a profile | cell cook |
| Per-brush cleanup opt-out | a covered face that must stay and that opacity cannot express | cleanup |
| T-junction resolve across zones | a visible crack at a dock | world cook |
| Cell size as a profile field | a profile that wants its own cell size | `CookProfile` |
| Restricting a cutter to chosen targets | a cutter that must pass through one brush and cut the next | Subtract modifier |

## 11. Constitution notes for the implementer

- Names are mechanical: subtract, cutter, cut, reveal. No room, sector, door
  or passage in any identifier.
- Transforms do not do IO. The kernel and cleanup take values and return
  values; opacity and budgets come in as data.
- One file per mechanism. Do not add to `BrushOps.cpp`.
- Editor state: cut results are derived and cached with explicit
  invalidation, never saved.
- Change paths that apply: editor interaction, assets (cook identity),
  persisted formats (modifier sidecar, project file, and the removal in
  slice 3).
- Update `docs/plans/sencha-level-editor/03-brush-representation.md`,
  `05-level-cook.md` (which also cites a stale `editor/kyusu/src/brush`
  path) and `docs/editor/level-design.md` in the slices that change them.
