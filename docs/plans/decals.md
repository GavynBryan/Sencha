# Decals

Date: 2026-12-22. Status: complete, 2026-12-24. Every ticket below is merged.
Scope: marks on surfaces, placed by a designer or left by play.

Written with a second reviewer, whose findings and what became of each are at the end. Code
was read at `a53436a6c`.

## What a player and a designer get

1. A designer puts a sign, a crack, grime, an arrow or a bloodstain on a wall, a floor, a
   corner or a prop. It wraps over the edges it covers.
2. Kyusu shows it while it is being placed, moved and resized.
3. It is lit exactly as the wall under it: baked light, shadows, probes, a torch carried past.
4. A shot leaves a hole that suits what it struck: metal, wood, stone. Blood and scorch too.
5. A mark on a crate moves with the crate, and goes with it through a portal.
6. Marks fade out. When there are too many, those of sparks and droplets go first, then the oldest, and a pile of holes in one
   spot makes room for itself before it costs marks elsewhere.
7. Sparks and droplets can leave marks where they land.
8. An artist can also model a decal into a mesh, by giving a face a decal material.

## The decision: a decal is geometry

The surface's own triangles are clipped to the decal's box. The pieces keep the surface's
position, normal and lightmap coordinates, take new texture coordinates from the box, and are
drawn by the mesh pass after every opaque surface and before the blended ones.

| Way | Why not |
|---|---|
| In the mesh shader, before lighting | Level cells merge a room's walls by material, so each wall pixel would test every mark in the room. Avoiding that needs clustered lists, whose recorded trigger has not been met (`docs/renderer/constraints.md`). The view block has 512 bytes left and the push block 12. Every unmarked pixel pays |
| Boxes that read the scene's depth | There is no lightmap coordinate to read, so a decal cannot match baked light. Linked views have no depth to read, so decals vanish in portals |
| Drawing the receiver again through a projector (`docs/renderer/texture-projection.md`) | Two hundred holes draw the room's walls two hundred times |

**What it cannot do:** change only the roughness or only the bumps of the surface under it, as a
wet patch would. A decal covers the surface with its own colour, bumps and shine.

### One clip, two moments

- **Placed decals are clipped at the cook**, once the cells have their final triangles and
  lightmap coordinates (after `EmitCellArtifacts`). The result is an ordinary `StaticMesh`
  entity. The game has no component, loader or system for a placed decal, and it streams with
  its zone.
- **Marks are clipped when they land**, by the same function.

### Who owns what

| Thing | Owner |
|---|---|
| Clipping a surface to a decal's box | `ClipToDecalBox`, a pure function over values, in `render/` |
| That a surface is a decal | the material: `"alpha_mode": "decal"` |
| Which list a queue item joins (opaque, decal, blended) | `RenderQueue::Add`, from the material |
| That decals draw after *all* opaque surfaces | `MeshForwardPass::DrawOpaqueThenDecals`, which takes every queue of a view at once |
| Order between decals | placed ones by the designer's order, then marks, oldest first. Never material, mesh or distance |
| Showing over the surface it lies on | the rasterizer's depth bias. The pieces are not moved off the surface: an opening's cut reaches 1 mm from its plane, and a raised decal would hang across a portal |
| The placed decal | `Decal`, an authoring component in the level editor. The cook strips it, as it does `Note` |
| The triangles a mark is clipped from | `StaticMeshCache`, beside the mesh, while the mesh is resident |
| Living marks and their GPU memory | `DecalMarks`, a World resource on machines that present, as `ParticleRuntime` is. Never replicated or saved |
| Drawing a mark | the receiver, in `RenderExtractionSystem::EmitStaticMesh`, so its pose, portal halves and lightmap apply. The mark brings its own bounds, and the section it lies on so that hiding the section hides it. Never drawn into an outline |

### What takes a decal

Opaque sections of static meshes. Not grates or glass (a mark would hang over the holes), not
surfaces a material shader moves, not other decals, not skinned characters.

- A **placed decal** lands on the level's still surfaces. One parented to an entity lands on
  that entity only, which is how a crate gets its stencil.
- A **mark with a target** lands on that entity and what is attached to it, and nothing behind
  it. It goes to the nearest point of the target that faces the hit, up to 1 m away, because
  another machine draws a moving crate up to a tenth of a second behind. On that other machine
  a hole in a spinning or very fast thing can land beside the true spot, or be missing.
- A **mark with no target**, or whose target has no mesh, lands on what stands still at the
  point. A hit on the level already reaches other machines with no target
  (`AbilityCueLogWire`), so walls need nothing new.

### Marks: pieces in fixed slots

A mark is one to four **pieces**. A piece lies on one section of one receiver and has at most 32
vertices and 96 indices, so it fits one 2 KiB slot of a buffer the CPU writes directly. A bullet
hole is one piece; a splat in a corner is two or more. A mark's pieces age, fade and go
together.

Slots rather than a ring: any slot can be freed at any time, so a destroyed crate's
marks do not wait for older ones and nothing wraps. Slots rather than writing marks again each frame:
that memory is shared with particles, and a busy explosion would make the room's holes flicker.

A freed slot is not written again until the frames that drew it have finished
(`GpuFrameRetirement`). The pool holds that much spare, so in ordinary play a new mark never
waits:

> slots = most living pieces + new pieces a frame x frames in flight

When the window gives no image to draw to, frames are extracted but never begun, so nothing
finishes and the spare can run out. New marks then wait in the same queue as any others past the
frame's limit.

`DecalMarks` ages, frees, clips and writes once a frame at the start of extraction, before any
view reads it, against the live frame clock (`VulkanFrameService::GetRetirement`). A slot freed
there was last drawn by the newest frame already begun, which is what the stamp must say.

### Settled details

- **Sort:** placed before marks; then order (placed) or age (marks); then mesh and section. The
  cook writes decals of equal order into their mesh in document order, so ties on one surface
  draw the same way every time. Kyusu gives a new decal an order above those it overlaps.
- **A piece in the queue** is a slot number and an opacity on `RenderQueueItem`. It never merges.
  Opacity scales colour coverage and glow alike, or a fading scorch would keep glowing.
- **Indices** in a slot are already offset to it; the draw submitter does not change.
- **Too much for one slot:** a section spills into further slots, up to the mark's four.
  The packer shares corners that are equal bit for bit, as neighbours' cut corners are, or a
  slot's vertices run out at half its triangles.
- **What gives way.** Marks from particles are optional: where there is no room for all, in the queue, among
  the living or in a pile, they go before any other and take room only from one another.
- **One over another** means the same receiver, with centres nearer than half the smaller
  mark's width. It counts marks, not pieces.
- **`ClipToDecalBox`** takes the texture rectangle to map to, which is how a picture is chosen
  from a grid. A zero or non-finite normal, or a scale of zero or less, is `InvalidArguments`.
- **Age** runs on the clock particles use, so it stops with the game's pause.
- **A decal on a prop** cooks to a child of the prop, in its space, with its lightmap placement.
- **Material overrides:** hiding a section hides its marks. Changing its material does not.
- **A brush face painted with a decal material** has no wall behind it. The cook warns, naming it.

## Limits

All go in `docs/renderer/constraints.md` with the ticket that adds them. Each refusal is
counted, logged once at each end of a run of frames, and tested at its boundary.

| Limit | Default | Past it |
|---|---|---|
| Living pieces | 768, `decals.max_pieces`, which can be lowered live but not raised past what was set at start | the oldest mark goes, one from particles before any other |
| Marks over one another on a receiver | 4, `decals.max_overlap` | the oldest of that pile goes, one from particles before any other |
| New pieces a frame | 64, fixed: it sizes the spare slots; fewer if no slot is free | the rest wait, up to 128 marks, then are refused; those from particles wait last and are refused first |
| Pieces in one mark | 4 | the mark is refused: the box covers a surface too detailed for it |
| Slot memory | 1.75 MiB at two frames in flight, 2 MiB at four | fixed at start |
| Kept triangles | 32 MiB, `decals.max_receiver_bytes` | a mesh loaded past it keeps none and takes no marks until it is loaded again. Placed decals are unaffected |
| Decal instances | the frame scratch's Optional pool | decals go before a portal or the world does; a linked view short of room sheds them with its particles |
| Runs of one material at one order on one receiver, placed | 32, `kMaxMeshSections` | the cook makes another mesh; which of the two draws first is not promised |
| Marks from particles a frame | 32, `particles.max_contact_marks` | refused. Its own number: a blood spray cannot use up the sparks' `max_contact_effects` |

## Tickets

Each is one pull request, merged before the next begins. Each lists what it removes; a ticket
that cannot show its removals is not done. Every one passes `docs/code-checks.md` with no
complexity entry raised, updates the documents of what it touches, and takes the next module
ABI number if it changes an installed header.

### D1. One clip, and the dead projector goes (merged, #364)

- `ClipConvexPolygonInto` works on any vertex that can be interpolated, and moves to a public
  header.
- `ClipToDecalBox`: triangles and a box in; vertices, indices and bounds out. It turns away
  surfaces facing more than a given angle from the box.
- **Removes:** `TextureProjectionPolicy` (header, source, tests) and
  `docs/renderer/texture-projection.md`, 573 lines nothing but their own tests use. They were
  kept for decals, and decals do not need them. `PartBeside`, the second hand-written polygon
  clip (`FluidSurfaceGrid.cpp`), moves onto the one clip. `docs/renderer/extending.md` stops
  using a decal feature that never existed as its example.
- **Tests:** a wall, a corner, a sliver, a face edge-on, a mirrored transform, lightmap
  coordinates at the cut, a box that touches nothing. Fluid surfaces cook to the same bytes.

### D2. Decal materials (merged)

- `alpha_mode: "decal"`, through the loader, the writer and the Materials workspace.
- `RenderQueue` gains a decal list, with its own sort (above). Order is a
  new `StaticMesh` field, `decal_order`, 0 unless set, so it survives the cook and works on
  modelled decals too.
- `MeshForwardPass::DrawOpaqueThenDecals(queues)` replaces `DrawOpaque(queue)`: every queue's opaque
  surfaces, then every queue's decals. Kyusu draws a view from several queues, and a decal
  drawn with its own queue would be painted over by the next. Level thumbnails draw several
  queues too and move to the same call.
- One upload of the view's constants serves a queue's opaque surfaces and its decals. A second
  would cut the linked views the reserved memory holds from three to one.
- An opening cuts the decal list as it cuts the others, or a decal on a portal's wall would
  hang across it.
- Decals have their own pipelines, built at start with the rest so the first bullet hole does
  not hitch, including those for portal halves with and without hardware clipping.
- Decals cast no shadow and block no baked light. Outlines leave them out, and so do the debug
  views except overdraw, which counts them.
- **Works after it:** a decal modelled into a mesh.
- **Removes:** four places that choose an item's list themselves (`EmitMeshSections`, the
  animation viewport twice, the material preview) become `RenderQueue::Add`. `bool blended`,
  passed through seven functions of `MeshForwardPass`, becomes one named layer.
  `OverlayDepthBias` moves from the editor to `DepthState.h`, so lines, fills and decals share
  one bias.
- **Measured:** one, two and four layers of decal filling a 1920x1080 view, GPU time against the
  same wall with none. A decal lights its pixels again, so this is the cost a designer can run
  into; the numbers go in `docs/renderer/constraints.md`.
- **Tests:** order and merging, headless; an opaque item in a later queue does not cover an
  earlier queue's decal, in a viewport and in a thumbnail; the reserved memory still holds the
  main view and three linked ones; decals lost to a full scratch cost no portal. Golden images: grazing
  angle near and at 50 m, trim 1 cm off the wall, a decal across a portal opening with and
  without `SENCHA_CLIP_DISTANCE`, a decal seen through a portal.

**As built, four things differ from the text above:**

1. **Decals take a quarter of the shared bias's slope.** With all of it, a sign covered trim a
   centimetre proud of the wall from about 10 m away. With a quarter, the trim holds to about 25 m
   at 720 lines and 37 m at 1080 (`docs/renderer/depth.md`, "Winning a tie").
2. **The main view gives up its decals and particles before a linked view is dropped.** A linked view
   used to be admitted only beside all that the main view wanted. A room covered in decals would then
   have closed every portal in it. Particles are included because the two share one pool.
3. **Two sets of decal pipelines are built when first needed, not at start:** those for meshes drawn in
   part, and those for lights carried through links. The other layers' already worked so, and decals
   join them: the first link in view builds the first set for every layer at once, so no decal causes
   a hitch of its own. The ordinary ones, which a first bullet hole uses, are built at start.
4. **Two golden images more.** `decal_far_out` is a decal in a tilted wall 2 km from the origin, because
   the smaller slope of point 1 leaves less to cover the rounding of positions that far out.
   `decal_glow` shows that a decal's glow follows its alpha, which glass's does not.

Measured: a layer of decals that fills the view costs 0.21 ms of GPU time, and four cost 0.82 ms
(`docs/renderer/constraints.md`, "Decals").

### D3. Placed decals in the cook (merged)

- The `Decal` component: material, size, depth, order, angle.
- One mesh entity per receiver and order. A decal on nothing is a cook warning naming it.
- Decals stay out of the light bake's occlusion geometry.
- **Removes:** the cook reads a prop's mesh from disk once for every copy placed, and again for
  every zone linked to it; and it reads brush materials through two readers (`SurfacesOf`,
  `MaterialSight`). Decals would be another reader of each. One table per cook reads each file
  once for all of them. `CollectLightmapPlacements` leaves the complexity baseline.
- **Tests:** cooked twice, the bytes are the same; a level with no decals cooks as before; a
  decal over a lightmap seam; one on a placed prop; one parented to a moving prop; a preserved
  light bake.

**As built, six things differ from the text above, or were left open by it:**

1. **What "still" means.** A mesh takes a level's decals unless physics moves it: a character, or a body that is not static, on it or on
   anything it hangs from. What an animation or a script moves counts as still. Its decals hang from it and move with it.
2. **A decal belongs to the nearest entity above it that has a mesh,** not only to its direct parent. Under one that has none, such as
   a group or a prefab's root, it lies on every still surface; if that moves, the decal is left out with a warning.
3. **A mesh on more than one zone's border** gets decals from its own zone only. A decal does not reach into the next zone.
4. **Three warnings and not one.** `decal.on_nothing` for a box that holds nothing to lie on, `decal.left_out` for a decal whose material,
   box or parent is at fault, `decal.crowded_order` for one order that needs more than one mesh on a surface.
5. **Meshes, lights and probe volumes hung from another entity were baked where their own transform says, not where they
   stand.** Decals on props would have shown it. Fixed with this ticket, in changes of their own.
6. **The figures the test host laid in `golden_decals` are now placed in that level,** and what layers cost is measured
   in `bench_decal_layers`. Those on links stay with the host, which lays their links and walls too.

Measured: a layer of placed decals that fills the view costs 0.09 ms of GPU time over a wall with baked light, and four cost 0.38 ms
(`docs/renderer/constraints.md`, "Decals").

### D4. Triangles kept for marks (merged)

- Loading a static mesh also builds, on the loading thread, a compact copy of the triangles that
  take decals, with a tree for finding the few near a point. A machine that presents nothing
  keeps none.
- Reloading a mesh keeps its handle, so the cache also counts reloads: that is how a mark knows
  its surface changed.
- **Removes:** `BakeBvh`'s private tree becomes one shared `TriangleBvh` that does not own its
  triangles, used by the light bake, Kyusu's live decals and marks. It stops reserving about
  four times the nodes it uses.
- **Tests:** box and nearest queries against brute force; bake output the same byte for byte;
  the memory limit at its boundary; reload and unload.
- **Measured:** memory and load time on Loss Function's largest level.

**As built, four things differ from the text above:**

1. **`TriangleBvh` still owns its triangles.** The tree inside it moved out as `BoundsTree`, which holds bounds and indices and
   knows nothing of triangles. `TriangleBvh` is that tree over a list of positions, and `MeshTriangles`, what a
   mesh keeps, is the same tree over vertices that share corners. Kept as a `TriangleBvh` with the rest beside it, the
   largest level's triangles would take 113 bytes each instead of 84. Nothing that uses `TriangleBvh` changed.
2. **Every section is kept, not only those that take decals.** Each placement of a mesh chooses its materials, so
   a mesh does not know. Questions name the sections they are about.
3. **Meshes built by code keep none unless the code gives them.** A brush shown in Kyusu is one, and Kyusu has its
   triangles already.
4. **The 32 MiB default stays,** now measured: the largest level keeps 0.28 MiB
   (`docs/renderer/constraints.md`, "Decals").

### D5. Placing on walls and ceilings (merged)

- Placing anything in Kyusu can follow the surface under the pointer, not only stand upright.
- **Removes:** the deferred entry "Placements standing on a surface". It is due with the first
  thing meant to hang on a wall, and it serves every prefab, so it is not hidden inside decals.
- **Tests:** floor, wall, ceiling and slope; turning about the surface; a shelf placement that
  did not ask for it is unchanged.

### D6. Placed decals in Kyusu

- The Level workspace places, moves, turns and resizes decals. The solid view shows them live
  through D1's function; the compiled view shows the cooked ones.
- Kyusu warns on a decal that lies over more others than D2's numbers can afford.
- `decal_order` holds between Kyusu's two queues, brushes and placed meshes. Today each queue's
  decals are ordered among themselves only.
- Kyusu says when it leaves decals undrawn for want of frame scratch. Today only the game does.
- **Removes:** `SceneRenderQueueBuilder::BuildMeshQueue` walks placed meshes twice in copied
  loops, one for static and one for skinned, and decals would be a third. One walk serves all,
  and the function leaves the complexity baseline.
- **Tests:** undo, cancel, escape and focus loss while dragging; a decal follows when the brush
  under it moves; only decals whose surface changed are clipped again; live and cooked triangles
  agree.

**Built in two parts, D6a and D6b.** Showing decals and placing them do not need each other, and each is a review of its own.

#### D6a. Live decals in the viewports (merged)

The live view, the one order over both queues, the log of lost decals, the warning, and the one walk. Tests: a decal
follows whatever becomes of its surface; only those that changed are clipped again; live and cooked triangles agree.

**As built, six things differ from the text above, or were left open by it:**

1. **`decal_order` was wrong in the pass and not in Kyusu.** `MeshForwardPass::DrawOpaqueThenDecals` promised that a later queue's
   decals cover an earlier one's. It now draws the decals of all its queues in one order, so when scratch runs short the highest orders of all of them go.
2. **The renderer logs lost decals, not the mesh feature.** Every host's features draw from one frame scratch through one
   `Renderer`, so one report there covers the game, viewports, thumbnails and previews, once.
3. **The rules left the cook.** What a decal lies on, and how cuts become meshes, are shared functions; the cook and
   the live view each supply the surfaces.
4. **Brush triangles are a `MeshTriangles`,** kept with the brush's baked mesh, and not a `TriangleBvh`.
5. **The warning is judged by boxes,** and not by triangles, at more than three others at one place: four layers are what D2 and D3 measured. It
   is not the cook's `decal.crowded_order`, which is about sections and not cost.
6. **Changing a decal marks the compiled view out of date.** Moving a placed mesh still does not, as before.

#### D6b. The placing tool (merged)

Placing, turning and resizing in the viewport. Tests: undo, cancel, escape and focus loss while dragging.

**As built:** there is no decal tool. Decal is a kind of the Entity tool, and what is special about placing one is a row of data
([placement.md](../editor/placement.md#what-a-component-asks-for)). The decal about to be placed is one more in the live view's
list. A decal material dropped on a surface places a decal. A brush that a negative scale mirrors now reports its faces as looking out, so
a decal on one does too. **Removes:** the collider's and the world dock's own copies of a handle drag's preview, commit and cancel.

### D7. Marks (merged, #419)

- `decal.mark`, a data asset: material, picture variants in a grid, size range, depth, roll,
  lifetime, fade. `DecalMarks`, and marks drawn with their receiver. A console command leaves
  one where the player looks.
- A mark goes when its receiver dies (which covers a zone unloading, and a crate carried to
  another zone keeps its holes) or its mesh is reloaded.
- **Removes:** the hand-kept queries of `RenderExtractionSystem`, `ShadowCasterExtractionSystem`
  and `StraddlingMeshTable` move to `CachedQuery`, two of them named in the deferred entry. The
  older `Extract` overload, which nothing calls, goes. The pass finds the geometry of an item,
  static, posed or mark, in one function instead of three steps of `RecordItem`.
- **Tests:** each limit at its boundary with one and four frames in flight; a crowd of marks dying
  in one frame while new ones land; a run of frames with no image to draw to; a receiver destroyed, hidden in part, reloaded, unloaded or
  moved to another zone; a crate half way through a portal; a mark across two receivers; pause.
- **Measured:** 768 pieces on one wall, then the same seen through portals: time per frame and
  per piece, on the CPU and the GPU, none dropped. **Budget:** with all 768 in the main view, 0.5 ms
  of CPU and 1 ms of GPU at 1920x1080 on the development machine. Each piece is one draw. Over
  budget, this ticket also gathers indices per frame so neighbours share a draw, and moves
  opacity to the vertices so fading ones can.

**As built, these things differ from the text above, or were left open by it:**

1. **The slots are two buffers,** one of vertices and one of indices, as every mesh has, and not one for both.
2. **They are made at the first frame,** for what `decals.max_pieces` says then, so a game's own setting is in before memory is taken.
3. **A character struck in the body takes nothing.** A target with a skinned mesh whose bounds hold the point drops the mark, rather than
   putting it on the armour or the wall near it.
4. **`decals.max_pieces` may be lower than what one mark needs.** That mark is not left, and counts as one that went for want of room.
5. **More went than was listed.** The particle system's own code for a live limit and for logging one at each end is now shared
   (`RegisterLiveLimit`, `LogReachedLimits`), and four rules about what takes a decal came to the engine from Kyusu instead of being written again.

**Measured:** 0.15 ms of CPU and 0.08 ms of GPU for 768 pieces in the main view, so pieces are not gathered into shared draws and
opacity stays with the instance. The table, and the cost through portals, is in `docs/renderer/constraints.md`, "Marks".

### D8. Marks from play (merged, #422)

- `decal.place(mark, point, normal, target, seed, scale)`, a cosmetic verb beside `vfx.emit`,
  with `target` optional as `audio.play` has it. A surface row of a cue names it, which is how
  metal and wood differ.
- **Removes:** two rules for whether another machine can be told of an entity. Ability cues know
  that one never replicated has no name and send none. The cosmetic relay cannot tell that from
  "not named yet": it waits half a second, then drops the whole effect, as it does today for a
  sound played on such an entity. One rule serves both; an optional target that can never be
  named is sent as none, at once. The check that a vector is finite, written four times in the
  engine, goes to `math/` rather than being written a fifth.
- **Tests:** a crate moving at 5 m/s, on the shooter's machine and on another; a wall behind a
  crate stays clean; a hit on the level, relayed; a sound on an entity that is never
  replicated is heard on both machines; a machine that presents nothing.

**As built, these things differ from the text above, or were left open by it:**

1. **The relay's encoder takes the verb's definition,** not its name, as only the definition says which arguments may be left out.
   The bytes sent are the same: "none" already had a code. An argument is left out only where it is declared
   `SENCHA_OMIT_UNREPLICATED`, because for the camera's verbs no entity means every view.
2. **A full queue of marks is a refusal with a reason,** `too_many_waiting`, beside `not_a_mark` and `not_a_decal_material`, and the
   console command says the same words. So `LeaveDecalMark` takes the asset's path and finds the definition itself.
3. **A seed of 0 picks by the point struck,** so a response, which has no seed to give, does not leave the same picture every time.
4. **A mark on another machine starts its life when it lands there,** not when the shot struck. The relay presents nothing older than a
   second, and a verb is not told its age.
5. **Finite checks:** the copies for a `Vec2d`, `Vec3d` and `Quatf` went to `math/IsFinite.h`. Those for a `Vec4`, a matrix and
   a box each have one user and stay with it.

### D9. Marks from particles (merged, #425)

- An emitter names a `contact_mark`, as it names a `contact_effect`.
- **Removes:** the deferred entry "Decals left by particle contacts". Contact effects and
  contact marks share one admission function in `EmitterStep`, each with its own limit.
- Ships example data for bullet, scorch and blood in the demonstration content, and corrects
  the roadmap's decal lines.
- **Tests:** each limit at its boundary while the other has room; serial and worker steps leave
  the same marks.

**As built, these things were left open by the text above:**

1. **A limit on what particles ask for was not enough.** 32 a frame, for a few seconds, would still have pushed every bullet hole
   out of the 768 pieces. So marks have a priority, and those of particles give way everywhere (`docs/renderer/decals.md`, "Which
   gives way"). The cost of it: where holes that never fade hold all the room, particles leave nothing.
2. **`contact_chance` governs both,** so the particle that plays a splash is the one that leaves the spot.
3. **Hoshi edits `contact_mark` but does not show marks.** Its readout says so. What it would take is in the deferred entry
   "Contact effects in Hoshi's preview".
4. **Nothing in the template plays the blood.** A surface kind belongs to a material or a collider, and no character there has one that
   bleeds. The effect and the mark are there to copy, and a test plays them.

### Order

D1, D2 and D4 come first either way. Then D3, D5, D6 give designers decals, and D7, D8, D9 give
play its marks. The two halves do not need each other.

## Compatibility

- **Module ABI:** games rebuild after most of these tickets.
- **Levels:** D2 adds one field to `StaticMesh`. Old levels load, with order 0. Component
  schemas are in the cook key, so every level cooks again once.
- **Materials:** `.smat` gains one word. An older engine refuses a material with it. `.smesh`
  does not change.
- **Threads:** D4 builds on the loading thread and commits on the owner. Everything else runs on
  the owner.

## Left out, recorded in `docs/deferred.md` by the ticket named

| Left out | Trigger | Ticket |
|---|---|---|
| Decals that change only shine or bumps | the first wet or polished patch | D2 |
| Decals projected onto the scene's depth, for markers that keep moving | a game that needs a glowing ring or danger zone sliding over uneven or detailed ground | D2 |
| Marks on skinned characters | the first game that wants blood or damage on a body | D7 |
| Exact marks, on other machines, on spinning or very fast things | a multiplayer game where players shoot at them | D8 |
| Marks that survive their zone unloading, or a save | a game where returning to a room should show them | D7 |

**One existing entry stays open, with the owner's agreement.** "Editor viewports on the scene view
content" is due when a change must reach both the game's views and Kyusu's, and by its letter D2
is one. The entry asks for the viewport's whole scene half to be rebuilt on the game's objects.
D2 instead makes the one rule decals need, "after all opaque surfaces", a single call both use,
and narrows the entry's trigger to a new *pass* that both must draw.

## Where this is likeliest to go wrong

1. **Depth bias.** Too little flickers at a grazing angle; too much shows through thin trim. The
   numbers are the editor lines' until D2's golden images say otherwise, and Intel and AMD
   hardware is not here to check.
2. **A burst on one frame.** The number of pieces is bounded, but finding receivers for marks
   with no target walks the still meshes once, and neither that nor one clip on a large cell is
   measured until D7.
3. **Many draws.** 768 pieces are 768 draws in each view that sees them, up to nine views. D7
   measures it, on this machine only; older integrated graphics is where it would show first.
4. **D7 is the largest ticket** and adds more than it removes. Its removals are real, but the
   mark pool is new machinery that the feature needs.

## What the review changed

The first draft was rejected; this one was approved with changes, all made below.

| Finding | Outcome |
|---|---|
| A ring frees nothing until frames finish, and cannot free its middle | Accepted. Slots with stated spare replace the ring |
| Marks in a ring cannot share a draw | Accepted. The claim is gone; one draw a piece, measured in D7 |
| Decals inside the opaque half break Kyusu, charge the essential scratch, and reach outlines and debug views | Accepted. Own list, own pipelines, Optional pool |
| ...and hosts should call a separate `DrawDecals` | Changed. One `DrawOpaqueThenDecals` over all queues, so no host can get the order wrong |
| The designer's order is lost in the cook | Accepted. `decal_order`, above material in the sort |
| Marks need their own bounds, section and never an outline; marks over two receivers were unspecified | Accepted. Pieces |
| `decal.place` needs its target | Accepted, optional |
| ...with the hit stored relative to the target | Changed. The nearest facing point of the target needs no new data on the wire |
| Contact marks starve contact effects; kept triangles have no limit | Accepted. Own limits |
| Reload keeps the handle; a prop can change zone | Accepted |
| D6 was too large | Accepted. Now D7 and D8, and wall placement is its own D5 |
| ...and should change the ABI only once | Refused. That means adding fields before anything reads them |
| Pile-up limit, tree memory, `PartBeside`, repeated mesh reads, Materials workspace, documents | Accepted |
| Do not merge `FluidSurfaceDraws` with live decals | Accepted. They are kept current by different things |
| Frames with no image can use up the spare slots; the live limit could be raised past them | Accepted |
| Decals must share the view's constants, be shed with particles, and be cut at openings; thumbnails draw several queues | Accepted, in D2 |
| The nearest-point rule misplaces marks on spinning or fast things on other machines | Accepted as a stated limit, with a trigger |
| D8's removal was decoration | Accepted. The relay's naming rule replaces it |
| Details an implementer would have to guess | Accepted. "Settled details" |
