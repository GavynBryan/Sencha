# Pillar 3a — Brush Representation: Editable Polygon-Mesh Brushes

**Status**: Working plan (2026-06-14). Editor-internal; can proceed in parallel with
Pillars 1–2 once capacity allows. Its output feeds texturing (04-) and cook (05-).
**Owns Stage S4a.**

> Product decision (2026-06-14): a brush is an **editable polygon mesh** (face-vertex /
> half-edge solid, convexity NOT required), in the ProBuilder / Source 2 Hammer lineage —
> *not* a convex plane-set CSG brush. Editing verbs: **extrude, face delete, clip**; carve
> (boolean) is an explicit stretch the model must not preclude. Brushes are **first-class
> geometry**, not greybox throwaway, and **cannot be instanced by design** (each is unique
> level geometry; instancing comes from baking a brush to a static-mesh asset — 05-§bake-out).

---

## 1. Current state (what we replace)

The brush is a box. `BrushComponent { Vec3d HalfExtents }`
([editor/level/LevelScene.h:15](../../editor/level/LevelScene.h)); all geometry derives from
a transform + half-extents:

- `BrushState { Transform3f, Vec3d HalfExtents }`,
  `BrushGeometry::ComputeCorners` (8), `ComputeFaceGeometry` (6 axis-aligned faces),
  `ResizeFace`, `Translate`
  ([editor/level/BrushGeometry.h](../../editor/level/BrushGeometry.h)).
- Face handles & interactions assume 6 axis-aligned faces
  ([editor/level/editmodes/BrushFaceHandle.*](../../editor/level/editmodes/),
  [editor/level/interactions/BrushResizeDragInteraction.*](../../editor/level/interactions/)).
- Serialization: `TypeSchema<BrushComponent>` with one `half_extents` field; FourCC `BRSH`
  ([editor/level/LevelSerialization.cpp](../../editor/level/LevelSerialization.cpp)).
- Wireframe renderer draws 12 edges of the box.

A box cannot represent a clipped, extruded, or otherwise non-box solid. So the box brush is
a **placeholder**; this pillar replaces the *data model* and the verbs, while keeping the
editor's command/selection/handle *architecture* (which is sound).

---

## 2. The data model

### 2.1 Mesh representation: indexed face-vertex with adjacency on demand

A brush is a **closed, orientable polygon mesh**. We store an **indexed face-vertex** mesh
(compact, trivially serializable, cache-friendly) and compute **half-edge adjacency on
demand** for editing ops that need neighbor queries (extrude, clip, weld). We do **not**
persist a half-edge structure — it is a derived, in-memory acceleration built when an edit
session opens and discarded after.

```cpp
// editor/level/brush/BrushMesh.h  (new)  — the authored brush geometry
struct BrushVertex { Vec3d Position; };           // position only; UVs are per-face (04-)

struct BrushFace {
    std::vector<uint32_t> Loop;     // CCW vertex indices, outward-facing (>=3, planar-ish)
    Vec3d   Normal = {};            // cached; recomputed on edit (Newell's method)
    // Per-face material + UV projection live in 04- (FaceMaterial). Kept separate so this
    // doc stays geometry-only and 04- layers texturing on without touching topology.
};

struct BrushMesh {
    std::vector<BrushVertex> Vertices;
    std::vector<BrushFace>   Faces;
    // Invariants (validated): closed (every edge shared by exactly 2 faces), outward
    // normals, no degenerate faces, no unreferenced vertices. Non-convex allowed.
};
```

Notes:
- **Faces are polygons, not triangles.** A box has 6 quad faces, not 12 tris. This matches
  how designers think (Hammer/ProBuilder faces) and is what per-face texturing (04-) and the
  face-selection model want. Triangulation happens only at *render* and *cook* time.
- **Faces should be planar** for clean texturing; the editor enforces/repairs planarity after
  edits (project loop to best-fit plane, or split into planar sub-faces if an op produced a
  non-planar quad). Recorded invariant; checked in validation.
- **Vertices are welded** (shared corners are one index) so edge adjacency is well-defined and
  extrude/clip behave. Welding tolerance is a brush/editor setting.

### 2.2 The component

`BrushComponent` changes from `{ HalfExtents }` to hold (or reference) a `BrushMesh`. Because
**components must be trivially copyable** (archetype memcpy — [World.h:92](../../engine/include/ecs/World.h)),
and a `BrushMesh` has `std::vector`s, the brush **cannot store the mesh inline in an archetype
component**. Two clean options; we pick the second:

1. ~~Store the mesh in the component~~ — violates trivial-copyability. Rejected.
2. **Component holds a stable `BrushId` (a handle); the meshes live in an editor-side
   `BrushMeshStore` keyed by `BrushId`.** The component is `{ BrushId Id; }` — trivially
   copyable. The store is a resource on the editor `LevelDocument` (not an archetype
   component). This mirrors how the engine keeps heavy data out of components (mesh handles,
   not mesh bytes).

```cpp
struct BrushComponent { BrushId Id; };            // trivially copyable; archetype-safe

// editor/level/brush/BrushMeshStore.h
class BrushMeshStore {
public:
    BrushId   Create(BrushMesh mesh);
    BrushMesh*       Find(BrushId);
    const BrushMesh* Find(BrushId) const;
    void      Destroy(BrushId);
    // Serialization walks this store alongside the registry (see §5).
};
```

> This is a small but important correction the box model dodged (a `Vec3d` is trivially
> copyable; a mesh is not). Getting it right now avoids an archetype-corruption class of bug.

### 2.3 `BrushState` / `BrushGeometry` become mesh-based

`BrushGeometry`'s box math is replaced by mesh queries that the rest of the editor consumes
through the *same* shape of API (so handles/interactions change behavior, not architecture):

- `ComputeBounds(mesh)` — AABB over vertices.
- `EnumerateFaces(mesh)` — returns face descriptors (index, centroid, normal, loop corners)
  for selection/handles, now N faces of arbitrary polygon, not a fixed 6.
- Face/vertex/edge **picking** by ray (replaces AABB-face picking).
- Edit ops (§3) operate on `BrushMesh` and produce a new `BrushMesh` (value semantics →
  trivial undo: command stores before/after meshes, or a compact op-delta).

---

## 3. Editing verbs (the crude mesh toolkit)

Each verb is a **pure function** `BrushMesh → BrushMesh` (plus parameters), wrapped by an
undoable command (`EditBrushMeshCommand` storing before/after, consistent with the existing
command stack). Pure functions are unit-tested with zero UI.

| Verb | Signature (sketch) | Notes |
|------|--------------------|-------|
| **Create box** | `MakeBox(halfExtents) → BrushMesh` | The default brush; preserves today's UX. 8 verts, 6 quad faces. |
| **Resize face** | `ResizeFace(mesh, face, planePos, minThickness) → BrushMesh` | Generalized from `BrushGeometry::ResizeFace`; moves a face's loop along its normal, keeps the solid closed. |
| **Translate** | `Translate(mesh, delta)` | Whole-brush move stays on the entity transform; mesh is local-space. |
| **Extrude face** | `ExtrudeFace(mesh, face, distance) → BrushMesh` | Duplicate the face loop, connect with side quads, offset along normal. The verb that *needs* adjacency. |
| **Delete face** | `DeleteFace(mesh, face) → BrushMesh` | Opens the solid (becomes an open mesh — allowed for authoring; cook caps/handles open meshes, 05-). |
| **Clip** | `Clip(mesh, plane, keepSide) → BrushMesh` | Slice by a plane: cut edges at the plane, drop the discarded side, cap the new opening with a face. The Hammer clip tool. |
| **Carve (stretch)** | `Carve(target, tool) → vector<BrushMesh>` | Boolean subtract. NOT committed this branch; the model permits it (general meshes). Trigger in 00-§8. |

Adjacency: ops needing neighbor traversal build a transient half-edge view over the
face-vertex mesh at op start (`BuildHalfEdge(mesh)`), operate, and emit a fresh face-vertex
mesh. The half-edge builder + its inverse are themselves pure and unit-tested.

### 3.1 Validation & repair

After every edit, run `ValidateAndRepair(mesh)`:
- Re-derive face normals (Newell), enforce outward orientation.
- Weld coincident vertices within tolerance; drop unreferenced.
- Reject/repair degenerate faces (<3 unique verts, zero area).
- Flag non-closed meshes (allowed during authoring, surfaced as a warning; cook decides).
- Re-fit faces to planes; split non-planar faces if needed.

A brush that fails repair is rejected with a clear editor message; the command does not
commit (no half-broken geometry enters the document).

---

## 4. Selection, handles, rendering

The existing selection/handle architecture (`SelectableRef`, `BrushEditSession`,
`BrushFaceHandle`, `BrushBodyHandle`, drag interactions) is **kept**; the geometry behind it
generalizes:

- **`SelectableRef`** gains sub-element addressing: select a **brush body**, a **face**, an
  **edge**, or a **vertex** (Hammer/ProBuilder modes). Extend `SelectableRef` with an element
  kind + index (the doc already anticipated "extend with registry tag"). Face id is now an
  index into `BrushMesh::Faces`, stable within an edit session.
- **Picking** (`PickingService`) replaces ray/AABB-per-box with ray vs. brush triangles
  (triangulate faces on the fly or keep a cached render mesh) for body/face hits, plus
  edge/vertex proximity picks in screen space for those modes.
- **Handles**: face handle drags map to `ResizeFace`/`ExtrudeFace`; body handle to
  `Translate`; new edge/vertex handles for direct manipulation (optional this branch — gate
  on time; resize+extrude+clip is the must-have).
- **Wireframe renderer** draws all face-loop edges of the brush mesh (was 12 box edges).
  Selection renderer highlights the selected element (face fill / edge / vertex).
- A **solid preview** (shaded, not just wireframe) is desirable so designers see real
  geometry; this is naturally the PIE bake (05-) or a lightweight editor solid pass. Gate on
  time; wireframe is the baseline.

---

## 5. Serialization (authored format)

The authored level JSON must round-trip arbitrary brush meshes, and must remain
**forward-compatible** so the cook step and any editor-unaware tool can pass it through
(pipeline.md Decision A's "keep the editor's save→load round trip intact").

- `TypeSchema<BrushComponent>` can no longer be one `half_extents` field. The brush's heavy
  data is the `BrushMesh` in the `BrushMeshStore`, keyed by `BrushId`. Serialize the
  component as its `BrushId`, and serialize the **store** as a sibling section of the scene
  (a `brush_meshes` block: `id → { vertices, faces[ {loop, material/uv (04-)} ] }`).
- Concretely: extend the editor's save/load (it uses engine `SaveSceneJson`/`LoadSceneJson`
  on its own registry) to also write/read the `BrushMeshStore`. The cleanest fit is a
  **document-level sidecar in the same JSON**: the scene's components carry `BrushId`s; a
  top-level `brush_meshes` map carries the geometry. Both saved/loaded by `LevelDocument`.
- Keep FourCC `BRSH` for the component's binary chunk; the mesh store gets its own chunk/
  section. Versioned, because the mesh format will evolve (edges/UV metadata).
- **Validation on load**: run `ValidateAndRepair`; a corrupt brush is reported, not silently
  accepted.

> Why a sidecar map keyed by `BrushId` rather than inlining the mesh per entity? It keeps the
> component trivially copyable (§2.2), it lets the cook walk all brush geometry in one place,
> and it mirrors the asset-ref-by-handle pattern the engine already uses. The authored JSON is
> still one file, still human-diffable (vertex lists diff cleanly on edits).

---

## 6. Stage S4a & gate

Work:
1. `BrushMesh`, `BrushMeshStore`, `BrushId`; component becomes `{ BrushId }`.
2. Pure verbs: `MakeBox`, `ResizeFace`, `Translate`, `ExtrudeFace`, `DeleteFace`, `Clip`
   (+ `BuildHalfEdge`/inverse, `ValidateAndRepair`). Unit-tested.
3. `BrushGeometry` mesh queries; picking; selection sub-element addressing.
4. Handles/interactions retargeted to the mesh verbs (resize, extrude, clip minimum).
5. Wireframe/selection rendering over arbitrary face loops.
6. Serialization: `BrushMeshStore` ↔ JSON sidecar; round-trip + repair.

**Gate (S4a):**
- Create a box, **extrude** a face, **clip** it with a plane, **delete** a face; the brush
  renders correctly each step.
- **Save and re-load** the level; the edited mesh round-trips byte-for-byte (after canonical
  repair) including the non-box topology.
- Pure-verb unit tests pin invariants: closedness preserved by extrude/resize/clip, vertex
  counts, outward normals, repair idempotence, half-edge build/inverse round-trip.
- No archetype corruption: brush components are trivially copyable; meshes live in the store.

---

## 6b. Progress log

- 2026-06-15 — **Phase 1: geometry kernel landed; 20 unit tests, full suite 899 green.**
  Pure, headless, math-only (no editor/UI deps) under [editor/level/brush/](../../editor/level/brush/):
  - `BrushId`, `BrushMesh` (+ Newell normals, centroids, bounds), `BrushMeshStore`.
  - Verbs in `BrushOps`: `MakeBox`, `Translate`, `ResizeFace` (normal-offset + min-thickness
    clamp), `ExtrudeFace` (cap + side walls), `DeleteFace`, `Clip` (Sutherland-Hodgman per
    face + cut-segment cap chaining). Each runs through `BrushValidateAndRepair`.
  - `BrushValidateAndRepair` + `BrushWeldVertices`: weld, drop unreferenced, drop degenerate,
    recompute normals, outward-orient (centroid heuristic — exact for convex/star-shaped),
    closedness report, idempotent.
  - `BrushBuildHalfEdge` / `BrushToFaceVertex` round-trip.
  - Tests (`test/brush/`, new `brush_tests` target): MakeBox closed/outward/6-quads; extrude
    keeps closed + correct vert/face counts; resize moves one face + clamps; delete opens;
    clip by axis plane (caps, 6 faces, 8 verts) and diagonal plane stay closed/outward; weld;
    repair orientation/idempotence/unreferenced/open/empty; half-edge twins + round-trip;
    store id semantics.
  - The box editor is untouched and still works — integration is Phase 2.
  - Known: outward-orientation is a centroid heuristic (per §7 risk); fine for the convex-ish
    brushes the verbs produce. A truly non-convex authored mesh may need per-face raycast
    orientation — revisit if/when carve (boolean) lands.
- 2026-06-15 — **Phase 2a: substrate swap landed (editor builds + launches; 899 green).**
  The data model is now the mesh kernel, with behavior unchanged (brushes are still authored
  and rendered as boxes — interactive mesh verbs are 2b):
  - `BrushComponent` is now `{ BrushId }` (trivially copyable; archetype-safe). The mesh lives
    in a `BrushMeshStore` owned by `LevelScene`. `CreateBrush` → `MakeBox` → store;
    `CreateBrushFromMesh` for restore/load; `SetBrushHalfExtents` rebuilds the box mesh;
    `SetBrushMesh` for future verbs; `TryGetBrushMesh` resolves id→mesh.
  - `BrushGeometry::TryGetState` derives the box from the mesh's local bounds, so every
    existing box handle/interaction (resize/move/create) keeps working unchanged.
  - **Serialization:** `SceneFieldCodec<BrushId>` persists the component's id; `LevelDocument`
    writes/reads a `brush_meshes` JSON sidecar keyed by `BrushId` (vertices + face loops),
    running `ValidateAndRepair` on load. The component carries the id, the sidecar carries the
    geometry — no fragile entity-matching.
  - `DeleteEntityCommand` saves/restores the `BrushMesh` (round-trips non-box geometry on undo).
  - Inspector shows the brush `id` as non-editable (BrushId is an `Unsupported` scalar in the
    runtime-field model) — correct: brushes are edited via handles, not the field list.
  - **Note (store ownership):** the plan placed `BrushMeshStore` on `LevelDocument`; it lives on
    `LevelScene` instead (the object already threaded through all brush code), with `LevelDocument`
    reaching it via `Scene.GetBrushMeshStore()` for the sidecar. Defensible; revisit if a
    document needs multiple scenes.
  - **Needs visual QA:** create a brush, save, reload — geometry should round-trip.
- 2026-06-15 — **Phase 2b (slice 1): mesh-edge rendering + verb invocation. 899 green,
  editor launches.** The verbs are now usable end-to-end and the true geometry renders:
  - **Wireframe + selection renderers draw the actual mesh** (every face loop, world-
    transformed) via `AppendBrushMesh`, instead of a bounding box — so extruded/clipped/
    face-deleted brushes render correctly. (`AppendBrush` stays only for the create-drag
    preview box.)
  - **`EditBrushMeshCommand`** (before/after `BrushMesh`) — the undoable wrapper for every
    mesh verb.
  - **Inspector "Brush Tools" section** (editor-owned, for the editor-only `BrushComponent`):
    Extrude / Delete Face (by face index) and Clip X/Y/Z, each running the real `BrushOps`
    verb through `EditBrushMeshCommand`. This exercises the whole chain — create box →
    extrude/clip/delete → render → undo → save/reload — i.e. the S4a gate's behavior.
  - **Interim, not final UX:** face selection is an index slider, not click-to-select; clip
    is axis-aligned through the local origin, not an interactive plane. The box face *handles*
    (resize/move drag) still operate on the box-derived state and are correct only for box
    brushes — once a brush is non-box, edit it via Brush Tools, not the drag handles.
  - **Needs visual QA:** create a brush → Brush Tools → Extrude/Clip/Delete → confirm it
    renders, undoes, and survives save/reload.
- 2026-06-15 — **Phase 2b (slice 2a): mesh-face picking + click-to-select; box-axis face
  system retired. brush_tests 20/20, editor builds + launches.**
  - `BrushGeometry` face API is now **mesh-based**: `BrushFaceGeometry` carries
    `{FaceIndex, world Normal, world Center, world Corners}` (was box `Axis/Sign/PlanePosition`);
    `EnumerateFaces`/`TryGetFace` return world-space mesh faces with `Ref.ElementId` = the
    `BrushMesh` face index.
  - **Picking** uses ray-vs-face-polygon (Möller–Trumbore over a triangle fan) instead of
    face AABBs, so clicking selects the actual mesh face of any (box or non-box) brush. The
    selection renderer highlights that face's loop.
  - **Brush Tools** now act on the **clicked face** (the `BrushFace` selection's element id),
    falling back to the slider when only the body is selected.
  - **Retired the box-axis face system:** deleted `BrushFaceHandle`, `BrushResizeDragInteraction`,
    and `EditBrushCommand` (the box-only resize-drag); `BrushEditSession` now builds only the
    body (move) handle. Face editing flows through click-select + Brush Tools.
  - **Needs visual QA:** click individual faces of a box and an extruded brush → the correct
    face highlights; with a face selected, Extrude/Delete acts on it.
- 2026-09-13 — **Non-destructive modifier stacks (Mirror, Array).** The sidecar entry is
  now a brush *record*: `{ vertices, faces, soft_edges, modifiers? }`, with the store
  (`BrushMeshStore`) keyed by `BrushId` holding `BrushRecord { Mesh, Modifiers, Revision }`
  and a lazily cached evaluation per record. `BrushComponent` is unchanged; snapshots,
  duplication, instancing, prefab projection, and the sidecar carry the record as one unit.
  Evaluation is `piece set -> modifier -> piece set` (`BrushEvaluation.h`): Array is N
  placements of one mesh, Mirror mints one reflected mesh per distinct input mesh
  (`MirrorModifier.h`), placements are translations only, and reflections are baked into
  meshes so no renderer meets an improper transform. Mirror keeps each face's projection and
  flips the folded U axis about the face's own span only when the projection's handedness
  against the face normal flips, so the copy shows the source's image un-reflected with the
  same up (`MirrorFaceProjection`, `FaceMaterial.h`). A checked piece budget stops evaluation
  before an overflowing modifier: the cook uses the compile-time hard limit, the viewport a
  cvar (`editor.brush.preview_piece_budget`) that may only lower it. Every viewport consumer
  walks `ForEachVisibleBrushPiece`; face picks on a copy select the source face
  (`SourceFaceFor`), edge/vertex picks stay on the source; `SourceWorldBounds` and
  `EvaluatedWorldBounds` are distinct. Merge flattens every participant's evaluated pieces
  into a brush with an empty stack. Inspector rows come from `BrushModifierEditorAdapter`.
- 2026-12-11 — **Subtract modifier (brush cuts).** A brush whose stack holds an enabled
  `SubtractModifier` is a cutter: `EditorScene::IsCutter`, and `RoleOf` answers Volume for
  it, so it is drawn as air (violet; its edge in the problem colours when a cut it takes
  part in fails) and never cooks. Every visible solid brush in the same scene document that
  a cutter's pieces overlap has the union of those pieces subtracted, except the cutter's
  own descendants; there is no order to manage. `BrushCuts` caches each cut per entity on a
  hash of both records, both transforms, visibility and the policy, and that hash joins
  `BrushPlacementKey`, so retained layers redraw when a cutter moves. The kernel is
  `SubtractFromBrush` (`BrushSubtract.h`) over `SolidBoolean.h`, the only file that may
  include the solver (Manifold; `cmake/CheckSolidBooleanIsolation.cmake`). Surviving faces
  keep their material and vertex bits; a reveal takes the cutter face's material seen from
  behind, or the target's largest face's material when the cutter face is unpainted. A
  failed cut leaves the whole brush as authored and reports a `SolidBooleanStatus` to the
  Problems panel. A cut has a triangle budget: the hard limit for the cook, and
  `editor.brush.preview_cut_budget` in the viewport. Subtract is the stack's last entry.
  Plan: `docs/plans/brush-subtract-and-cook-cleanup.md`.
- 2026-12-12 — **Inner cutters join rooms.** Rooms (Inner brushes, faces inward) drawn flush
  stay separate rooms. An Inner brush with Subtract is a connector: `RoleOf` answers Solid,
  it reaches every room and Inner cutter whose bounds it overlaps or touches, and opens
  them; they open it in turn, so its faces outside them draw the passage. An outward cutter
  reaches only outward solids it overlaps. The kernel treats every mesh as the volume it
  encloses: an inward target's solid is everything outside it, so its cut is the union of
  its inside with the cutters', of which it keeps only its own faces.
- 2026-12-15 — **Inner brushes that share a plane draw it once.** Each brush is solved alone,
  and the solver lets the first solid of a union keep a face two share, so a passage pushed
  into a room with level floors drew two. Who draws is now an input of the kernel,
  `SubtractCutter::DrawsShared`: the room before the passage, and of two passages the one with
  the lower persistent id, or the child where one hangs from the other, since a cutter never
  cuts its descendants. A room has no such exemption: it opens a passage parented to it. `BrushCuts` decides it and folds it into the cut's hash. A face
  sharing a plane and a facing with a cutter's face is cut by itself, as an open brush's faces
  are, and loses what the cutter draws of it. Faces pressed together, facing opposite ways,
  still both go. For a face cut this way `kSubtractSnap` is measured from its own plane, so
  sloped faces off the grid count as shared too. Two rooms that overlap without a passage
  still each draw all their faces.
  Cutting shared faces alone costs a drag of one passage between two rooms, floors level, 1.12 ms a
  frame against 0.93 ms before; with nothing level, 0.94 against 0.90 (`BrushCutDragBench`,
  profile preset, one pinned CPU).
- 2026-12-12 — **Open brushes meet passages only.** An open brush (a lone face, or a brush
  with a face separated) has no inside: a passage trims each of its faces as the front of a
  slab behind it, and a face lying flush against the passage opens only the passage face it
  lies on. A violet cutter skips open brushes. Which cutters took something away is read
  from the solved boundary (a cutter's triangles sharing a vertex with the kept target),
  never from a boolean per cutter.
- 2026-12-12 — **Apply, Array and Mirror cutters, outlines.** Apply Cut bakes one cutter's
  cuts (`MakeApplySubtractCommand`, `BrushCuts::CutBy`): each brush it cuts gets its own
  record, flattened and cut by that cutter alone, with an empty stack, detached first when
  shared. An outward cutter is then deleted, its children reparented where they stand; a
  passage is baked too and stays, an ordinary brush. Array or Mirror above Subtract makes a
  row or a pair of cutting solids. The Brush tool's Outline variant builds a prism
  (`BrushOps::MakePrism`, which the cylinder is a case of) from corners clicked on the
  creation plane. View → Cutters hides how cutters are drawn; they still cut.
- 2026-12-12 — **A cut body is edited as authored.** A cut reshapes the mesh the source
  piece draws, never the record. Element ids, the source world elements and the source
  bounds name the record's mesh (`BrushEvaluated::Source()`) at the source piece's
  placement, so picking, handles, pivots and edits agree whatever cuts the brush and in
  whatever order the facts were first asked. A selected or hovered face is stroked and
  filled on the evaluated faces it became, retained on `BrushEvaluatedMeshesSignature`. In
  Edge and Vertex modes a body whose source piece is reshaped also draws the record's
  edges (`EditorTheme::AuthoredEdge`), the shape a drag edits. Edge and vertex picks rank
  by screen distance, then by depth along the pick ray where the cursor meets the element,
  then by `BrushPickRequest::Prefer` (the selection's primary body), so a cutter's edge
  lying on its target's goes to the body being edited. `BrushBakeCache` keys an entity
  that draws its own evaluation (a cut, a room's walls) apart from its record's other
  placements (`BrushBakeKey::Owner`), so the two never take turns re-baking.
- 2026-09-13 — **Modifiers name relationships, not transforms.** Mirror's plane is derived
  from the brush origin by default (`MirrorPlaneSource::Origin`: move the origin, the copy
  moves; only a `Custom` plane is rebased across a re-origin), or from the bounds center.
  Array is bounds-relative by default (`ArrayPlacement::RelativeToBounds`: step = the
  repeated set's extent along a local axis + gap, so widening the source keeps copies
  touching); `ConstantOffset` is the advanced raw form. Both resolve against the piece set
  the stage consumes, so Mirror → Array repeats the mirrored pair. Each evaluation records a
  `BrushStageResolution` (input bounds, resolved plane or step) that the viewport and
  labels draw from. Entries saved with a bare plane or offset load as Custom /
  ConstantOffset. The inspector is one "+ Add Modifier" popup over `BrushModifierKinds()`
  with per-row enable/reorder/remove and an Advanced disclosure for the alternate modes.
- **Done (pieces drawn as instances):** an evaluation names its distinct meshes
  (`BrushEvaluated::Meshes`, each with a content signature and local bounds) and every
  piece indexes one. The Solid viewport bakes each distinct mesh once, in the brush's own
  frame, into a `BrushBakeCache` keyed by that signature and shared by every open
  document, and emits one draw instance per piece at its world placement; the opaque sort
  makes the placements of one mesh under one material a single instanced run. A Count,
  Spacing or transform edit bakes nothing; a mirror plane edit bakes the one reflected
  mesh. Residency follows existence, not visibility. Picking runs one ray traversal with a
  tight per-piece box reject, the selection wireframe enumerates edge topology once per
  distinct mesh, and `EvaluatedWorldBounds` rotates each distinct mesh once. Cook, bake
  and export still flatten world-space geometry.
- **Done (retained draw set):** each document keeps a `BrushDrawSet`, one record per
  visible brush entity (baked meshes, every piece's world matrix and vertex-tight bounds,
  edge topology, a digest), rebuilt only when the entity's `BrushPlacementKey` (record
  revision, evaluation budget, world transform) or its bake fingerprint changes. The
  solid queue and brush shadow casters are emitted from it only when it changes; the
  Wireframe body draws each mesh's edges as an instanced line list over the retained
  placements (`SceneWireframeRenderer`, `EditorInstancedLinePipeline`); the selection
  renderer retains a selected body's wide-line segments under the same key. An unchanged
  frame recomputes no per-piece geometry. `editor.select <id>` exists so the selected
  case can be measured from a script.
- **Done (brush facts, three layers):** the rule is that no editor subsystem walks
  evaluated pieces to reconstruct persistent geometry-derived facts. *Evaluation facts*
  (`BrushEvaluated`) carry provenance (`Origin`, `ProducedBy`, `SourcePiece`; per mesh
  `MintedBy`/`MintedFrom`), evaluated-to-source element maps (`Identity`, table, none),
  and per-mesh edge topology. *Placement facts* (`EditorScene::PlacementFacts()`) retain
  per entity the piece placements, piece and union bounds, source bounds and source world
  elements, keyed by `BrushPlacementKey` and validated on every access, so a same-frame
  read after a command is exact; picking, pivots, hover, grid and bridge edits, and the
  selection renderer query them. *Render facts* (`BrushDrawSet`, `BrushBakeCache`) add
  GPU handles, materials and instance rows. `BrushRecord` carries `TopologyRevision`,
  `PlacementRevision` and `MaterialRevision` beside `Revision`, minted from content
  signatures, so an Array count edit rebuilds placements only and a material edit
  rebakes only. A selected body's copies and a selected face's fill and outline draw
  instanced per distinct mesh; the source piece keeps the wide stroke.
  `BrushWorkCounters` tallies interactive reconstruction and intentional flattening per
  frame (`editor.brush.counters`); an idle scene reads zero. `editor.select` and
  `editor.mode` script selection for measurement.
- **Remaining (Phase 2b, slice 2b — drag handles):** per-face drag handles that *move/extrude
  a face along its normal* (the interactive drag math, ortho + perspective), an interactive
  clip-plane tool, and edge/vertex sub-element handles. UX polish over the now-working,
  click-driven verb substrate — built with drive-testing since it is pure interaction.

## 7. Risks & mitigations

- **Robustness of mesh ops** (extrude/clip on awkward input) is the classic ProBuilder-class
  hazard. Mitigation: pure functions with a thorough unit corpus (degenerate, near-coplanar,
  thin, concave cases); `ValidateAndRepair` as a hard gate; ops reject rather than emit
  broken geometry.
- **Planarity drift** of polygon faces after edits. Mitigation: re-fit/split in repair; cook
  triangulates per-face anyway.
- **Selection-id stability** across edits (a face index changes when topology changes).
  Mitigation: selection is resolved within an edit session; after a topology-changing op,
  re-resolve selection to the nearest surviving element (Hammer behavior). Do not persist
  raw face indices across structural edits as if stable.
- **Scope creep toward full DCC modeling.** The verb set is deliberately crude (Hammer-level).
  Anything past extrude/delete/clip(/carve-stretch) is out of scope; record triggers, don't
  build.
- **Open meshes from face-delete** complicate the cook. Mitigation: cook policy for open
  meshes defined in 05- (cap, or emit single-sided with a warning); authoring allows them.
