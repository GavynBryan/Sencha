# Deferred work

Work deliberately left for later. Each entry names what was deferred, where the
code lives, and the concrete trigger that makes it due. When a trigger lands,
do the work and delete the entry.

## Shadow maps projected from world positions past 10 km

- **What:** the shadow passes multiply world positions by a light's view-projection without
  subtracting the light's position first, and the forward pass places receivers from 32-bit world
  positions.
- **Where:** `engine/shaders/shadow_depth.vert.glsl`, `PlaceInSpotShadow` in
  `engine/shaders/shadow_sampling.glsli`, and the matrices from `MakeSpotShadowView`,
  `MakePointShadowFaceViewProjection` and `MakeLightImageShadowView`. Measured in
  `docs/renderer/shadows.md`, "Far from the origin".
- **Impact:** none measured to 10 km. At 50 km a shadow's edge can stand half a texel from where it
  would at the origin, and shimmer by that much as its light moves; a third of the normal offset
  is used.
- **Trigger:** when a map's play space is laid out past 10 km from its origin, or when a
  `ShadowTwin` run fails; the twins hold 50 km to a looser bound than 2 and 10 km. Make the products light-relative, after `EyeRelativeViewProjection`, and carry the
  forward pass's positions from the eye, or the receiver's own rounding remains.

## Attributes every player is sent

- **What:** an attribute reaches only the client that owns the entity, and so does a character's velocity, so a sound whose
  pitch follows one (`pitch_follows` with `attribute.fraction` or `physics.speed`) keeps its own pitch for everyone else. A tint or light a graph drives from `attribute.fraction` does reach them, as the
  authority sends the number.
- **Where:** `AttributeWire` in `engine/include/attributes/AttributeSetWire.h`, whose every field is `OwnerOnly`, and
  `KinematicState` in `engine/include/movement/components/CharacterFacts.h`.
- **Impact:** in a joined game a regenerating door reddens for everyone, and its hum and hits climb for the host alone.
- **Trigger:** the first networked playtest of a level with such a door, or anything else that must show an attribute of
  what a client does not own, such as an enemy's health. Let an attribute's declaration say it is sent to everyone, as
  `GameplayTagRegistry::SetReplicatedToAll` does for tags. It changes the wire format and its protocol number.

## Which exit an agent's decision took, by the profile's own count

- **What:** a bound state lists its exits without those of `from_any_state` that it leaves out, so an outcome's exit is
  no index into the profile. `ExitMet` leaves out the same ones again to find the exit an author wrote.
- **Where:** `ExitMet` in `editor/decision_editor/src/decision/DecisionLab.cpp`, and `AddExit` in
  `engine/src/logic/decision/DecisionStateGraph.cpp`.
- **Impact:** none today; a test holds the two together. Changing the engine's rule alone would light the wrong arrow.
- **Trigger:** the next change to the module ABI that touches `BoundDecisionExit`, or playback of an agent's decisions on
  its map (`docs/plans/enemy-behaviour.md`, 6.8), which must name exits too. Let the bound exit carry where it was written.

## Continuous sensor trajectories

- **What:** sensor observations query exact endpoint shapes and cast the linear
  displacement using the final orientation. They do not reconstruct slides,
  stair steps, multiple character substeps or angular motion. Moving sensors
  are sampled at their new pose rather than swept through activators.
- **Where:** `engine/src/physics/SensorShapeQuery.cpp`,
  `CharacterMover::ObserveSensors` and `PhysicsWorld::ObserveBodySensors`;
  the supported contract is in `docs/physics/sensor-overlaps.md`.
- **Impact:** fast linear character/body crossings are covered; a curved path
  can differ from its chord, and an angular or moving-volume crossing between
  samples can be missed. Endpoint occupancy and ordinary Enter/Stay/Exit
  remain exact. This is not a continuous-trajectory guarantee.
- **Trigger:** content requiring detection along a curved, angular or moving
  sensor trajectory, such as a fast sliding actor or a sweeping volume. That
  consumer needs bounded motion-segment observation at the backend movement
  boundary, retaining the same Jolt world and overlap lifecycle.

## What a hit on the far half of a body does to it

- **What:** a ray, a sweep or an overlap that strikes the half of a body past a link names the body, with the place
  and the direction as they are where it was struck. What is done with them takes the body to be there too: a hit
  region is looked for at the body's own pose and not found, an effect that pushes along `EffectSource::Direction`
  pushes a body the wrong way when the link turns, and a splash that needs sight looks toward where the body is.
- **Where:** `ProjectileSystem::Strike` and `ProjectileSystem::Splash` (`engine/src/projectile/ProjectileSystem.cpp`),
  `HitRegionResolver::Resolve`. `RaycastHit::SticksOutOf` names the end of the link it was struck through, as
  `CarryReachOf` uses it; sweeps and overlaps do not say it yet.
- **Impact:** a crate halfway through a portal takes the plain damage of a shot from the far side, and may miss a blast.
- **Trigger:** the first effect that pushes a dynamic body by its source's direction, or a dynamic body with hit regions.

## Contacts a link does not make

- **What:** three meetings are not solved. A body that reaches through a link and meets itself.
  Two bodies that stick out of the far ends of two different links and meet there. A vehicle's
  wheels on a body that sticks out of an opening.
- **Where:** the pairs are in `LinkContactFinder::CollectPairs` and `AddPair`
  (`engine/src/physics/LinkContactFinder.cpp`). Wheels are cast by the backend's own tester in
  `engine/src/physics/DrivenVehicle.cpp`.
- **Impact:** a long beam passes through its own end where a link lets out close to where it goes
  in. Two crates pushed out of two portals in one corner pass through each other until one has
  crossed. A car drives through a crate that pokes up out of a floor with its wheels, and is
  stopped or lifted by its chassis alone.
- **Trigger:** a level with the two ends of a link within a body's length of each other, or two
  openings that close together, and a road over a floor opening. A body with itself needs a
  constraint of its own, between it and the world: the backend has none between a body and itself.
  Two far ends need both bodies carried to the place they meet. Wheels can use the image of the
  entry above, if what presses on it goes to the real body.

## A character's collision profile at a link's exit

- **What:** `CharacterHasRoomAt` asks whether a character fits at a link's exit with a query
  on every channel, not with the character's own filter. A character whose profile passes
  through a body is still refused an exit that body stands in.
- **Where:** `SolidAround` in `engine/src/movement/CharacterRoom.cpp`, behind
  `CharacterHasRoomAt` and the searches for room in front of an exit and on its rim.
- **Impact:** none for a character that names no profile, which meets every default body.
- **Trigger:** the first character whose profile does not meet World or Prop, or the first
  body near an aperture that does not meet Character, such as a clip for props or shots
  (physics overhaul Stage 3). Pass the character's filter into the query then.

## Channels of the static collision around a link

- **What:** the triangles of a link's local collision sets keep whose they are and what they are made of, but
  not the channels of the body they came from. A set is on World and meets all but World. A prop that a wall lets
  through is stopped by that wall while the prop is at a link beside it.
- **Where:** `PhysicsWorld::CollectStaticTriangles` and `LocalCollisionSets::MakeSet`.
- **Why not now:** a set is one body and channels are a body's, so a side needs a set for each filter
  among its walls, and a crossing body has to name several.
- **Trigger:** a wall within a link's reach whose collision profile is not World's, such as a barrier for characters
  alone, or one that `SetCollisionFilter` switches while the game runs.

## Live edits of a character's capsule

- **What:** `CharacterMoverPool` reads `CharacterController`'s radius, slope limit, step height, ground snap,
  skin, mass and push strength when it makes the mover. An edited `Profile` is followed, and a crouch changes the
  height through `CharacterMoverPool::SetHeight`; an edit of anything else does nothing until the mover is made again.
- **Where:** `CharacterMoverPool::ApplyChangedProfiles` in `engine/src/physics/CharacterMoverPool.cpp`.
- **Trigger:** the first effect or tool that writes one of those on a character in play. A wider capsule may not
  fit where it stands, so whether it waits, as a rise from a crouch does, or is pushed out has to be chosen then.

## Animation decision log depth

- **What:** the runtime plan (`docs/plans/animation-runtime.md`, decision
  history) asks for a global cvar setting the decision log's ring depth.
- **Where:** `AnimDecisionLog` in `engine/include/anim/AnimDecisionLog.h` is a
  component with a fixed 64-record ring (`kAnimDecisionLogCapacity`). A
  runtime depth needs the records out of relocatable component storage, into a
  registry-owned ring addressed from the component.
- **Trigger:** a recording of play that reports overwritten
  decisions the investigation needed, or a consumer that wants a log
  on many entities at once and cannot afford 64 records each.

## Default decision log on character entities in dev builds

- **What:** the runtime plan says dev builds keep a short decision log on every
  Character-tier entity. Today a log is added by content, by the editor
  preview, or by `anim.trace <entity>`.
- **Where:** tiers are presets in the animation editor
  (`editor/animation_editor/src/authoring/AnimationRigRecipe.h`), not a runtime
  property, so the runtime has nothing to key the default on.
- **Trigger:** the rig or scene format gaining a declared per-entity diagnostic
  setting, or the decision-log depth work above, which settles how a short ring
  is stored.

## Engine-wide participation LOD tiers

- **What:** the animation runtime plan places its server participation tiers
  beside "the existing participation LOD tiers", which are proposed but not
  built. Animation's server skip is its own rule today: a machine that does not
  draw skips a rig whose binding proves it drives no gameplay and whose pose no
  simulation reads (`ComposedFor`).
- **Where:** the proposal is `docs/action-adventure-core-runtime.md` §C and
  `docs/plans/engine-roadmap.md`; the animation rule is in
  `engine/src/anim/AnimRigCompositionSystem.cpp`.
- **Trigger:** the first engine participation tier landing. Animation's skip
  then becomes a consumer of that tier rather than its own predicate.

## Animation editor surfaces

- **What:** the purpose-built surfaces the animation workspace still lacks
  after its move to lenses, cards and sheets. Missing: tag-set scenario inputs
  (the Facts card says a tag container is not driven); a slot-map precedence
  view (the Rules card lists the rows resolving a behavior, not how rows of
  several maps rank); a blendspace layout editor (the pad drives the axis
  facts, the layout edits as the blendspace's sheet); the take-A ghost drawn
  where the character stood rather than at the origin; a composed-motion view.
- **Where:** `editor/animation_editor/src/authoring/` (the lens cards and the
  pad's model), `editor/common/src/presenters/PlanePad`.
- **Trigger:** the animation editor UX polish pass that follows the editor
  consolidation.

## Layer weight fades

- **What:** a layer's weight steps when its weight rule changes; it does not
  fade over time.
- **Where:** layer weights resolve in `engine/src/anim/AnimContentSystem.cpp`
  and are applied by the pose pass.
- **Trigger:** the first rig whose upper layer visibly pops in or out, or the
  UX polish pass.

## Game components a prefab must be spawned whole for

- **What:** Kyusu reports a prefab that can never spawn because it carries a
  component the game spawns whole (`Projectile`, `ContactLine`) and has more than
  one entity at its top. The rule is the engine's `SpawnedPrefabComponents` set;
  a game module's own components cannot join it, because the module boundary
  carries no such classification.
- **Where:** `engine/include/app/SpawnedPrefabComponents.h`;
  `editor/level_editor/src/workspace/SpawnedPrefabChecks.cpp`.
- **Trigger:** a game module component whose prefabs are spawned through
  `NetPrefabSpawner` or a root-owned `SceneSpawnService` request; it needs a
  module ABI change to declare the classification.

## Levels the game opens only by name

- **What:** Play cooks the scenes content names by `asset://` reference and
  every scene under `prefabs/`; a level that game code opens by a name in code is
  not found, so it is played stale unless it is cooked or played by name.
- **Where:** `editor/level_editor/src/project/LoadableScenes.cpp`;
  `docs/editor/level-design.md`, "Play".
- **Trigger:** a level change reached by name at run time (a level transition or
  a level list) in a template or game.

## Picking up another program's edits before save

- **What:** material and data documents take a file changed on disk while
  they are clean and hold off a change while they have their own; the level
  document does not notice until it is saved, when the conflict is refused and
  settled by keeping one side. Level files are not among the watched sources.
- **Where:** `DocumentSource::FileChangedOnDisk`; `LevelDocumentSource` in
  `editor/level_editor/src/workspace/`; the watched extensions in
  `editor/kyusu/src/app/ProjectSession.cpp`.
- **Trigger:** level files (`.sscene`, `.sworld`) being watched, for example
  by a scene-reload workflow.

## Sanitizers and benchmarks in CI

- **What:** the `asan` and `tsan` presets and the gated benchmarks run only by
  hand; CI runs neither.
- **Where:** `.github/workflows/ci.yml`, `CMakePresets.json`,
  `scripts/bench_animation.sh` (`test/runtime/AnimBench.cpp`,
  `test/editor/AnimationPreviewBench.cpp`) and the other gated benches.
- **Trigger:** a performance or memory-safety regression gate wanted in CI.

## Unsaved-document prompt polish

- **What:** closing, renaming or deleting an unsaved document asks Save,
  Discard or Cancel one document at a time with plain wording, and window focus
  loss still cancels typed text that has not been committed.
- **Where:** `editor/common/src/prompts/DocumentPrompts.*` (the questions; the
  shell's `PromptDialog` presents them).
- **Trigger:** the UX polish pass.

## Gameplay events on behaviors reached without a request

- **What:** the plan's invariant 12 forbids Gameplay-scope events (clip marks or
  lifecycle bindings) on behaviors reachable without a request. Binding does not
  enforce that half: gameplay events are produced only by the authority, and the
  remediation's requirements include gameplay events surviving a carry, which
  happens between fact-selected cyclic behaviors. Blendspace samples are required
  to share one gameplay track.
- **Where:** `AnimSelectorBinding.cpp` (`Validate`, beside the Reconstruct and
  root-motion pairings) and `docs/plans/animation-runtime.md`, invariant 12.
- **Trigger:** the owner's ruling on whether fact-selected behaviors may carry
  gameplay events.

## Animation performance pass

- **What:** the review's Phase D, left out of the correctness ticket: validating
  each rig's binding once per tick through a bindings epoch rather than once per
  run of equal handles in each system (`AnimRigRunCache` is where the epoch
  lands); an optional-column accessor on `Query` so systems stop reading
  same-chunk components through `TryGet`; rig-sized per-layer state in place of
  eight-layer arrays; selector gate digests over only the slots selectors read;
  per-behavior row ranges; skipping layers that contribute nothing to a pose; a
  release-mode check on archetype rows wider than a chunk; evicting
  `AnimRigBindings` entries for rigs no longer resident (a released rig's key is
  never looked up again, so this is memory, not correctness); World resource
  lookups hashing a type name, which a single-entity World such as the editor
  preview pays per system per tick; and a logic-tick bench for Simple and
  Character entities, which comes first.
- **Where:** `docs/plans/animation-runtime-review.md`, findings P1-P6 and P8,
  and "Remediation plan", phase D.
- **Trigger:** the performance and cleanup ticket that follows, and before any
  scene with hundreds of rigged entities ships.

## Hand-rolled generational pools

- **What:** `HandlePool<Tag, T>` (`engine/include/core/handle/HandlePool.h`) is
  the one generational slot container; presentations use it. Older owners
  still keep their own slots, generation counters and free lists.
- **Where:** `VulkanBufferService`, `VulkanShaderCache`, `RenderTargetStore`, and
  `UiSurfaceTargetRenderFeature`'s bindings.
- **Trigger:** the next change to how any of them allocates, resolves or frees
  a handle moves that owner onto `HandlePool` in the same change.

## A target texture per viewer

- **What:** a target texture is one picture per name, so every material naming
  `target:health` shows the same health. Two local players each holding a rifle
  would see the same screen. The route is a material per viewer, substituted
  into each viewer's view model through a mesh override, each naming its own
  target.
- **Where:** `TargetTextureTable` (`render/TargetTextures.h`), and Loss
  Function's `HealthTankHud`, which draws the local player's health.
- **Trigger:** split screen, or a second local view of any kind. The engine has
  one local subject and one active camera today.

## Mips for a target texture seen from afar

- **What:** a target texture has one level, sampled linearly. Close up, as on a
  view model, that is right; a screen seen across a room minifies it and
  shimmers.
- **Where:** `UiTextureTargets::BindingFor`'s target description.
- **Trigger:** the first target texture shown on a prop placed in a level, where
  it can be seen from a distance. Generate the chain after a redraw, which is
  rare, rather than every frame.

## Per-window scale of view handles

- **What:** every authored surface takes its own window's scale, but the
  Level's in-view handle sizes (dial knobs, hit radii, stroke widths) read one
  process-wide `EditorUi::UiScale`, the primary window's; a Level detached to
  a display of another scale sizes its handles for the primary's.
- **Where:** `EditorUi::Px` in `editor/common/src/ui/EditorUiStyle.h`, read by
  `FaceCarveTool`, `ClipTool` and `ViewportDialPlacement`; set in
  `KyusuApp::UpdateShells`.
- **Trigger:** a mixed-DPI setup where a detached Level's handles read at the
  wrong size; the fix carries the window's scale on `ToolContext`.

## Frame scratch after the level closes

- **What:** a session that opens a level sizes the per-frame GPU scratch at
  64 MB at configure time (`KyusuApp::OnConfigure`); it stays that size after
  the Level workspace closes, since the scratch ring is fixed for the run.
- **Where:** `GpuFrameScratch`, `EngineGraphicsConfig::FrameScratchBytesPerFrame`.
- **Trigger:** a memory budget pass over the editor, or the scratch ring
  gaining a resize at a frame boundary.

## Level document dirty state is a flag

- **What:** `LevelDocumentSource` reports changes from the documents' dirty
  flags, so undoing back to the saved point still reads as changed, where the
  other sources derive it from the journal position.
- **Where:** `editor/level_editor/src/workspace/LevelDocumentSource.cpp`,
  `EditorDocument::MarkDirty`.
- **Trigger:** a report of a spurious save prompt after undoing to the saved
  state, or the level document gaining a saved-step marker in its
  `CommandStack`.

## One frame capture at a time

- **What:** `FrameImageCapture` holds one pending request, so arming a second
  capture (another presentation, or another frame) before the first is
  written replaces it.
- **Where:** `engine/include/graphics/vulkan/FrameImageCapture.h`,
  `Renderer::CaptureFrame`.
- **Trigger:** an unattended run that needs two windows, or two frames,
  captured in one process.

## Inset and bevel as gestures in the view

- **What:** an inset or bevel is staged from the selection card and tuned by
  its setting there (distance, width, segments), then applied or cancelled.
  Dragging in the view to set the distance, with the wheel for segments, is not
  built.
- **Where:** `editor/level_editor/src/workspace/ElementVerbs.cpp` stages them
  through `PendingElementEdit`; a gesture would drive the same setting.
- **Trigger:** the owner's walkthrough at the explorers checkpoint, or the
  first report that tuning an inset from the card is slower than dragging it.

## Selection actions listed under cards outside the Level

- **What:** a selection looked at through the context wheel has its actions on
  the wheel and the palette, never in a pile under its sheet. Only the Level
  has the wheel, so the other workspaces' cards (Animation's lens and document
  cards, Data's asset sheet, the Materials texture card) still
  list `WorkspaceSelectionFacet::Actions` under their rows.
- **Where:** `ShellWindow::PublishSelection` lists them unless the facet is
  `OnRequest`; the context wheel is `actions/ContextMenuModel`, opened by
  `LevelWorkspace` on Space.
- **Trigger:** any other workspace taking the context wheel, which then sets
  `OnRequest` and moves its actions there, or a component of those cards
  naming its own actions the way the Level's components do.

## Adapter-drawn components across a multi-selection

- **What:** several selected objects are edited as one, except a component
  whose adapter draws its own rows (a brush's modifier stack, the world dock
  and gate adapters): across two or more holders it shows a note and is
  edited one object at a time, because two stacks or lists have no one stack
  to show.
- **Where:** `ComponentPropertySource::Nodes` and `SoleHolder` in
  `editor/level_editor/src/authoring/ComponentPropertySource.cpp`;
  `IEditorComponentAdapter` in `EditorComponentAdapter.h`.
- **Trigger:** an adapter whose rows mean the same thing on every holder --
  a single setting rather than a list -- which would then say it presents
  several together, or a designer asking to apply one stack to many brushes.

## A graph's settings shown as an enemy's are

- **What:** a tactic's or a place's setting shows its default until it is
  changed, is lit once it is, and has a verb that leads back. A logic graph's,
  on a step that starts one or on a placed graph, is empty at its default and
  emptied to go back. Both are called alike, and a value typed into either is
  brought within its limits, but only the first says beside a value already
  stored why it no longer fits.
- **Where:** `editor/common/src/vocabulary/AuthoredSettingRows.cpp` (graphs) and
  `editor/common/src/data/ParameterRows.cpp` (data documents); what they share
  is `editor/common/src/vocabulary/AuthoredParameterInput.h`.
- **Trigger:** the next change to what a setting's row shows or does, or a
  placed graph that stops running because its graph narrowed a limit. One
  function then lays a setting out, and a graph's steps and
  `LogicGraphEditorAdapter` take its verb (`ActInspector`).

## Previewing a material on the selected faces

- **What:** picking a material on the Shelf (M) does not show it on the
  selected faces before committing; a click puts it in hand and Enter, a double
  click or CHOOSE applies it as one step.
- **Where:** `editor/level_editor/src/workspace/MaterialExplorer.cpp` is handed
  each pick; a preview would be a pending edit through the command stack's
  pending scope, cancelled by the next pick or when the Shelf goes.
- **Trigger:** the owner's walkthrough at the explorers checkpoint, or a report
  that choosing a material takes trial applications and undos.

## Turning a placement by a key while it is placed

- **What:** a prefab placed with the Place tool turns by its yaw setting (the
  tool card's 0/90/180/270), not by a key while the ghost hovers; one dragged
  from the Shelf into the view lands unturned, because the drop repeats the
  tool's surface-then-grid pick instead of placing through the tool.
- **Where:** `editor/level_editor/src/document/tools/PlaceTool.cpp`;
  `LevelWorkspace::DropAsset`.
- **Trigger:** the owner's walkthrough at the explorers checkpoint, a designer
  placing many turned props, or `claude/place-preview` landing: it hands the
  drop to the tool as a carry and resolves both.

## Reordering and reparenting by dragging in the outline

- **What:** the World explorer parents the selection under its primary
  (Ctrl+P) and clears parents (Alt+P), but rows cannot be dragged onto another
  row or between rows to reparent or reorder, as the ImGui hierarchy allowed.
- **Where:** `editor/level_editor/src/workspace/WorldExplorer.cpp` (a choice
  naming a drop target), `MakeReparentEntitiesCommand`'s reorder form, and the
  shell's outline rows.
- **Trigger:** a designer ordering siblings, which no action can do today.

## A picture of the shadow atlas

- **What:** a selected light's card reads its shadow tier (and any downgrade),
  its slot's state and how full its pool and the spot atlas are, and a light the
  budget left unshadowed is a problem. The ImGui lighting panel also drew the
  atlas itself, every live tile at its place and size with its guard band and
  age; nothing draws that picture now.
- **Where:** `editor/level_editor/src/workspace/LightingDiagnostics.cpp` reads
  the same `ShadowResidencyReadout`; the deleted drawing is
  `LightingPanel::DrawAtlasMap` in commit 95a45376. A picture would be a host
  image or view marks, not a new readout.
- **Trigger:** an atlas packing or tier downgrade that the card's tier and pool
  lines cannot explain, met while tuning shadow budgets or the allocator.

## A texture cartridge for the slot in hand

- **What:** the Materials workspace sets a texture slot by choosing among the
  source textures on the Shelf from the card's field, and inspects a texture by
  opening it from the Shelf. The plan's cartridge -- the texture the focused
  slot holds, in the lower right, with the Shelf a click away and a pick
  loading it into that slot -- is not built.
- **Where:** `editor/material_editor/src/MaterialWorkspace.cpp` would offer a
  resources facet (`WorkspaceResourceFacet`, the Level's cartridge) for the
  focused texture slot of `MaterialProperties`; the shell already presents it.
- **Trigger:** the owner's walkthrough of the Materials workspace, or a material
  with several texture slots being filled one after another.

## Engine content on the Shelf

- **What:** the Shelf lists the project's content roots only. An asset field
  whose candidates include engine-provided content (the engine's authored
  assets mounted beside the project) offers those candidates nowhere: the
  pick shows the project's files among them and NONE. The UI Preview's
  document library stays its own outline (D) for the same reason -- most of
  what it previews is the engine's and the editor's own UI.
- **Where:** `ShellWindowServices::ContentRoots` (from `KyusuApp::ContentRoots`)
  feeds `Shelf::Rescan`; `ShellWindow`'s sheet pick hands the field's
  candidates to `ShelfPick::Only`; `UiPreviewWorkspace::BuildLibrary` adds the
  editor and engine roots.
- **Trigger:** a field whose only sensible choice is an engine asset, or a
  designer opening engine content from the Shelf. The Shelf would then take
  read-only roots, shown as their own top-level folders, and the UI Preview
  library would fold into it.

## References kept current while the Shelf is up

- **What:** the reference index reads the project's documents again only as
  the Shelf rises (changed ones only: 0.2 ms after the first read, which took
  47 ms for 242 files in a debug build). A file saved while the Shelf stays up
  or pinned shows its old uses until the Shelf rises again. UI documents
  (`.rml`, `.rcss`) and legacy `.sworld` files name what they use by relative
  path, not `asset://`, and are not read.
- **Where:** `editor/common/src/project/ReferenceIndex.cpp` (`Refresh`), called
  by `Shelf::Rescan`; `ScanUiSource` (cook layer) already reads UI documents'
  references.
- **Trigger:** a pinned Shelf showing stale uses after an edit, a project whose
  first read is a felt hitch on raising the Shelf (then the first read moves to
  `AsyncTaskQueue` and commits at the frame boundary), or a person looking
  for what uses a stylesheet.

## Emptying the project's trash

- **What:** a file trashed from the Shelf goes to `<root>/.trash/<step>/` so
  Ctrl+Z can bring it back, and nothing ever empties that folder. Leaving the
  journal (closing Kyusu) leaves the files there for good.
- **Where:** `editor/common/src/project/ProjectFileSteps.cpp` (`Trash`);
  `.trash` is a hidden folder (`VisitContentFiles`), so no cook, import or
  watcher sees it.
- **Trigger:** a project whose trash is a felt size, or a person asking where
  trashed files went. Then the trash empties what no journal step can reach
  any more (on exit, or a Shelf verb), or hands files to the OS trash.

## Moving a file an open material or data document names

- **What:** a material or data document writes the references it read back as
  it read them, so the Shelf refuses to move a file one of them names while it
  is open: saved after the move, it would name the file where it was. A level
  settles every name through the registry when it saves, and moves freely.
- **Where:** `MaterialWriter` (texture slots) and `DataDocument::Write` (the
  working root as read); `DocumentSource::KeepsNamesAsRead`, which
  `MaterialDocumentSet` and `DataDocumentStore` answer by default.
- **Trigger:** a person stopped by the refusal with a material or rig open, or
  either writer settling its references (`AssetRegistry::Current`) for another
  reason; then their sources stop keeping names as read.

## Carrying a tile from the shelf's window into another

- **What:** the Shelf in a window of its own opens what it holds in the
  workspace's window, but a tile dragged from it cannot be let go over another
  window's view or fields: a drag lives in the document it began in, and each
  window has its own.
- **Where:** `editor/common/src/shell/Shelf.cpp` (Carry, `TakeDrop`) and
  `ShellWindow` (`shell_sheet_drop`, `DropAsset`); the engine's per-window
  authored UI contexts (`engine/src/ui/UiRuntime.cpp`).
- **Trigger:** a person working with the Shelf on a second display who wants
  to drop from it, which then needs a drag the application holds across
  windows rather than one document does.

## Mesh stand-ins

- **What:** a missing material or texture stands in as the pink and black
  checker (`docs/assets/pipeline.md`, Decision P). A missing static or skinned
  mesh still fails its load, so the scene field naming it fails as before.
- **Where:** a kind opts in with `AssetKindRegistration::StandIn`
  (`engine/include/core/assets/AssetKindRegistry.h`), registered in
  `RuntimeAssets` (`engine/src/assets/runtime/RuntimeAssets.cpp`) from
  `engine/include/assets/runtime/AssetStandIns.h`.
- **Why not now:** what a missing mesh is has product consequences a material
  does not: its bounds decide culling and placement, its sections choose the
  entity's materials (so a plain cube would draw in the entity's own material,
  not conspicuously), and collision cooked from it would collide with a shape
  nobody authored.
- **Trigger:** content that ships a scene whose mesh can go missing (a renamed
  or deleted model in a project), or the owner choosing the mesh stand-in's
  shape, its material, and whether it collides.

## Same-named stylesheets in different UI packages

- **What:** two packages that each carry a stylesheet under the same virtual
  name (both `menu.rcss`, with different rules) share one: the document engine
  caches a sheet by the name it was linked by, so the second package's
  documents are styled by the first's. Found while writing
  `UiInput.AReleaseOverAnotherSurfaceEndsTheDragItBelongsTo`, whose two
  packages now name their sheets apart.
- **Where:** the runtime's file interface over package blobs
  (`engine/src/ui/UiRuntime.cpp`, how a package's blobs are named to RmlUi);
  the fix is to qualify each blob's name by its package so identity follows the
  package, not the leaf name.
- **Why not now:** no shipped content collides (the editor's documents share
  one kit, whose sheets are the same files), and qualifying names touches how
  links resolve, the cook's dependency records and hot reload of a shared sheet.
- **Trigger:** a game or the editor shipping two packages whose stylesheets
  share a name but not their rules, or the authored-UI hot reload work touching
  how blobs are named.

## A trigger pulled and released inside one frame

- **What:** a gamepad trigger bound as a button is judged against its threshold
  once per rendered frame, on the frame's resting position, so a pull and release
  that both happen between two frames produces no edge. Button transitions are
  logged in order and never lose a tap; analog positions are not.
- **Where:** `UpdateAnalogThresholds` in `engine/src/input/InputActionResolve.cpp`
  reads `InputFrame::GamepadAxes`, which holds positions only. An axis event log
  beside `InputFrame::Transitions` would let attribution replay crossings in order.
- **Trigger:** a measured lost trigger tap (a semi-automatic weapon on a trigger
  that drops shots at the frame rates players run).

## Bodies that go on pushing a dilated character

- **What:** the backend compares a body's velocity, which is in the world's time, with
  the character's, which is in its own. A blow is settled in the world's time
  (`TakeBlows`), but a crate that goes on pushing a hastened character at 5 m/s then
  moves it at 5 m/s of its own time: 10 m/s at twice the speed.
- **Where:** `CharacterMover::Move`, `CharacterContacts::Push` and `EndMove`.
- **Impact:** a hastened character is carried too fast by what leans on it, and a slowed
  one too slowly. Standing on what moves is right: locomotion scales that itself.
- **Trigger:** the first content that hastens a character near loose bodies. The listener
  every character already may have can give the backend each body's velocity in the
  character's time (`OnAdjustBodyVelocity`); the ground velocity it reports then has to be
  turned back.

## Ending an ability on an authored event

- **What:** `cancel_on` entries that end a running activation when an authored
  event is published from a source the entry names (the plan's "authored event
  from a source filter", `docs/plans/abilitykit-2.md` §3.5). Conditions,
  `target_lost` and the always-on triggers are delivered; this one is not.
- **Where:** `AbilityPass::Sweep` (`engine/src/abilities/AbilityPass.cpp`) and the
  condition kinds in `abilities/AbilityDeclaration.h`; events come through
  `AuthoredEventDispatcher`, which drains once per fixed tick after fixed logic.
- **Why not now:** the drain runs after the ability pass and is not journaled or
  replicated, so whether such a cancel is seen the next tick, is authority-only, or
  is predicted from a client's own events is a design choice no consumer has made;
  no planned content (the normative charge, CTX modes, Vector abilities, Overclock)
  ends on an event.
- **Trigger:** the first ability content that must end when an event is published
  (a stagger announced by a hit, an interrupt published by a logic graph), which also
  decides the timing and prediction rule above.

## Showing a predicted commit's costs as pending

- **What:** plan §5.2 has a client show what a guess would pay as a display overlay
  keyed by activation, cost group and pulse, cleared when the authority's word
  arrives. A guess validates its commit and pays nothing; no overlay is kept.
- **Where:** `AbilityPass::Commit` (`engine/src/abilities/AbilityCommit.cpp`), which
  knows the groups a guess would pay.
- **Trigger:** the first HUD that shows a predicted pawn's ammo or energy, which is
  what reads the overlay.

## Shots at the half of a character past a link

- **What:** the half of a character that sticks out of the far end of a link is met by other characters and by nothing
  else: a shot, a sight line or a beam aimed at it there passes through. Aimed through the link, it strikes.
- **Where:** `QueriedLayers` (`engine/src/physics/PhysicsQueries.cpp`) leaves out the images of characters. One that is
  struck has its hit regions at the near end, so `HitRegionResolver` needs the point carried back through the link
  (`RaycastHit::SticksOutOf` names it), and a filter with `IncludeCharacters` off has to know such an image.
- **Why not now:** a character is half way for a few ticks, and nothing has asked for it.
- **Trigger:** a game where one can hide half way through an opening.

## Agents that steer around each other

- **What:** a navigation agent steers for its route alone. Two that walk at each other stop, and a crowd on crossing
  routes jams: of 64 agents in the determinism scenario 9 arrived, where over 48 do when they pass through each other.
  Content gives them a collision profile that does (`docs/physics/collision-channels.md`, "Profiles").
- **Where:** `NavAgentSystem`'s steering (`engine/src/navigation/`).
- **Why not now:** no content needs a crowd that keeps its distance.
- **Trigger:** enemies or companions that must not overlap each other.

## Locomotion facts for a pawn this machine only receives

- **What:** a remote pawn's locomotion animation reads facts its machine is not
  sent: velocity and support state are owner-only fields of `KinematicState` and
  `SupportState`, and only tags declared `replicate_to_all` reach it. Its
  locomotion selection therefore runs on stale facts (plan D18), and on no ground, as no
  mover of this machine moves it. Ability cues,
  presentation animation and authoritative animation requests do reach it, and are
  what AbilityKit's remote acceptance covers; remote locomotion quality is not
  claimed.
- **Where:** the facts' replication policy in
  `engine/include/movement/components/CharacterFacts.h`, and the fact providers that
  read them (`docs/gameplay/animation.md`, "Facts").
- **Trigger:** the first remote pawn whose locomotion must read right on another
  machine, such as Loss Function's deathmatch, which also decides whether facts are
  sent, derived on the receiver from interpolated motion, or both.

## Spatial queries

- **Parallel candidate evaluation.**
  - *Code:* `engine/src/spatial/candidates/`.
  - *What's missing:* runs are serial and owner-thread only. Running them in parallel needs a concurrent-read path through ECS queries (`World::QueryDepth`, `Query`'s lazy archetype cache), per-worker scratch, and a non-allocating dispatch.
  - *Trigger:* a measured per-tick evaluation cost over ~1 ms in a real encounter.
- **Native candidate operations from game modules.**
  - *Code:* `engine/include/spatial/candidates/CandidateCatalogs.h`.
  - *What's missing:* the catalogs hold only the engine's operations. Game questions go through the `authored_query` measure.
  - *Trigger:* a game needs a native batch measure that `authored_query` is too slow for. The catalogs' names and contract revisions make this an addition, not a redesign.
- **Top-N bound pruning.**
  - *Code:* `CandidateEvaluator::RunCriterion`.
  - *What's missing:* skipping expensive measures on candidates that can no longer reach the top N, returning exactly what unpruned evaluation returns.
  - *Trigger:* profiling shows expensive measures spent on hopeless candidates.
- **Clearance measure.**
  - *What's blocking it:* `PhysicsQueries::SweepShape` and `OverlapShape` build a backend shape on every call, and `OverlapShape` fills a `std::vector`, so per-candidate use would allocate. Navigation's build profile already guarantees standing room against static geometry.
  - *Trigger:* `PhysicsQueries` accepts cached shapes and caller-owned output.
- **Multi-tick evaluation scheduler.**
  - *What's missing:* a budgeted scheduler that calls the same `Evaluate` on a subset of callers per tick.
  - *Trigger:* measured per-tick cost of real encounters exceeds budget.

## Sight candidate selection

- **What:** a spatial candidate query for sight. Every sensor is tested
  against every target for range and cone each tick, O(sensors x targets)
  before any ray; the per-observer ray cap bounds rays, not this. In a
  crowd of 64 observers that are also targets, these tests are about 5% of
  sight time; the rest is rays, which stop growing per observer at the cap.
- **Where:** `SightScan::Run` in `engine/src/perception/SightScan.cpp`, which
  gathers targets once per tick in id order.
- **Trigger:** `SightStats::Candidates` in a representative encounter putting
  the perception system over its ~1 ms share of the fixed tick, measured with
  `frame.trace.output`. Distance-ordered ray grants belong with it if far
  targets in view crowd out near ones.

## Tool commits through the level target

- **What:** decision D5 of `docs/plans/level-spatial-model.md`: every mutation
  is a change set through the level target, so a designer's tool and an
  agent's operation edit alike. The move gizmo's transform commits and the
  Brush tool do; the rest of the tools still commit their own
  commands. The clip tool already shares its cut with `brush.clip`
  (`brush/BrushClipCut`), and the delete and duplicate verbs share their
  branch rules with `entity.*` (`document/EntityBranches`); only their
  commits remain.
- **Where:** `BrushManipulationSink` (`CommitMeshes`, `CommitMesh`,
  `CommitSplits`, `CommitDuplicate`), the carve, clip and edge-cut tools,
  `PendingBridgeEdit` (`DeferredCreateBrushCommand`), and the selection verbs
  in `editor/level_editor/src/workspace/SelectionActions.cpp`.
- **Trigger:** each tool moves the next time its commit path is changed.

## Command labels

- **What:** the level spatial model plan (M1) asks for undo steps to carry
  labels, so an accepted proposal reads as its label in the undo history.
  `ICommand` has no label, and nothing shows undo history: the tray lists
  proposals, not steps, so a label would have no reader.
- **Where:** `editor/common/src/commands/ICommand.h` and `CommandStack`;
  `ApplyChangeSetCommand` would carry the proposal's label.
- **Trigger:** an undo history display, or an "Undo <what>" menu label.

## Cross-zone reachability moves onto the cross-zone planner

- **What:** `world.reachable` and `world.bypasses`
  (`editor/level_editor/src/operations/WorldReachability.cpp`) walk a world
  zone by zone themselves: within a zone with `NavCollectReachable`, between
  zones through the authored docks and links (an opening's mouth reached on one
  side, its landing projected on the other, both asked of the engine's
  `NavApertureMouth` and `NavApertureLanding`). That is zone-graph search, which the
  roadmap's hierarchical cross-zone planner (`docs/plans/engine-roadmap.md`,
  Track A item 6) will own. Its design is not settled, so the analysis does
  not wait for it.
- **Where:** `WorldReachability.cpp` (`Walk`, `LinkCrossing`).
- **Trigger:** the cross-zone planner lands. The analysis then asks it rather
  than walking docks itself, keeping its sure and possible scenarios, gate
  assumptions and one-way drops. Spatial world links are already walked like
  docks (`docs/zone/links.md`, "Reachability"); the planner takes them over
  with the docks.

## A changed buoyancy wakes no sleeping body

- **What:** `FluidBuoyancy` reads `RigidBody::Buoyancy` each tick and the simulation keeps no
  copy, so a body asleep in fluid stays where it is when the field changes. A changed
  `GravityScale` does wake its body, because the simulation's own value is there to compare.
- **Where:** `engine/src/physics/FluidBuoyancy.cpp`, `RigidBodyBinding::SyncToPhysics`.
- **Impact:** a prop made to float or sink while it sleeps moves only after something wakes it.
- **Trigger:** a verb or a game that changes `buoyancy` at run time. Then push it through the
  binding as the gravity scale is, so one comparison wakes the body for either.

## Fluid volumes as navigation areas

- **What:** an agent plans through a fluid volume as through air. A `FluidVolume` marks no
  area on the navigation mesh.
- **Where:** `DocumentNavigationCook.cpp`, which passes no area volumes to the cook today.
- **Impact:** a walker given no way to swim takes the bottom of a pool as its floor.
- **Trigger:** the first agent that has to avoid fluid, or prefer it.

## Navigation agents under water

- **What:** an agent that swims stays at its float depth. It is steered across the ground and
  never up or down, so it neither dives to a goal under the surface nor rises from one.
- **Where:** `NavAgentSystem.cpp` and `NavTraversal.cpp`, which leave `MovementIntent::WishRise`
  at zero.
- **Impact:** an agent whose profile swims does not reach a place on the bottom of a pool.
- **Trigger:** the first agent that has to dive.

## Kinds of sound read from content

- **What:** content can say what kind a sound is (`perception.stimulus`) but cannot ask
  what kind was heard; a game reads `Observation::Kind` in C++. The debug overlay does not
  show it either.
- **Where:** `perception/PerceptionVocabulary.h` and `PerceptionPanel.cpp`.
- **Impact:** a reaction to a kind of sound takes code.
- **Trigger:** the first authored reaction to a kind of sound.

## Splines through an opening

- **What:** a spline lives in one space, so a track ends at a world link's opening.
- **Where:** `docs/plans/splines.md`, "In the world".
- **Consumer:** `SplineFollower`, ticket 4 of that plan.
- **Trigger:** the first level whose platform or track carries on through an opening.

## Queries kept per world by hand

- **What:** `CachedQuery` (`ecs/CachedQuery.h`) keeps a query and makes it again for another
  world. Movement uses it; other systems write the same lines themselves.
- **Where:** `SightScan`, `ObservationMemorySystem`, `MeshOverrideSystem` and `LightWalk`.
- **Impact:** the same few lines in four places.
- **Trigger:** the next change to one of those systems; it moves over with the change.

## Navigation agents

From `docs/plans/navigation-agent.md` (section 11). The agents themselves are
described in `docs/navigation/runtime.md`, "Agents".

- **Binding traversal kinds to executors from data.**
  - *What:* today a game module calls `RegisterNavTraversal`.
  - *Trigger:* the first content that binds a kind without module code, likely
    the roadmap's data-authored enemy.
- **Facing the direction of travel.**
  - *What:* the follower writes no facing; `LookOrientation` with `AimFacing`
    owns rotation.
  - *Trigger:* the first NPC content whose body must face its motion, or a
    third-person template, which needs the same thing for the player.
- **Telling a change behind an agent from one ahead of it.**
  - *What:* `NavValidateRoute` reports only that a dependency changed, so a
    change to a tile already walked past stops the agent for a replan.
  - *Where:* `NavValidateRoute` (`navigation/NavigationQuery.h`) and the sweep in
    `NavAgentSystem.cpp`.
  - *Trigger:* a measured stop or repath rate from changes behind agents in real
    content.
- **A parallel follow pass.**
  - *What:* steering runs serially.
  - *Trigger:* the follow pass measured over ~1 ms in a real encounter.
- **Cross-zone orders through links.**
  - *What:* an agent with `CrossesZones` goes through docks to an entity or a
    point in another zone (`docs/navigation/runtime.md`, "Through docks"). A
    world link between two zones gives neither zone a navigation link, so no
    route crosses one; only a link within one zone is routed
    (`WorldLinkNavLinks`, `docs/navigation/runtime.md`, "Through a world link").
    Two smaller gaps stay with it: an agent in the persistent partition fails
    with `NoZone`, and the dock chosen is the one on the way through the fewest
    docks, with no in-zone path cost per hop.
  - *Where:* `FirstDockToward` (`zone/DockRoute.cpp`) and
    `TargetZone` in `NavAgentSystem.cpp`.
  - *Trigger:* the cross-zone planner (roadmap Track A item 6) for links: it
    takes a cross-zone link's two frames from the cooked manifest and crosses
    it with the same executor, `kNavCrossThroughLink`. An agent in the
    persistent partition given an order, or a route measurably longer than a
    dock path with more hops, for the rest.
- **Navigation for a client-predicted pawn.**
  - *What:* click-to-move for the local pawn. The authority re-derives a pawn's
    intent from its actions, so the order itself would have to travel.
  - *Trigger:* a game that navigates the local pawn.
- **Partial routes.**
  - *What:* "get as close as you can" to an unreachable point;
    `NavStatus::Partial` is declared but nothing returns it.
  - *Trigger:* a consumer that cannot use a reachable stand-in found with
    `NavCollectReachable` or candidate evaluation.
- **Choosing again a place an agent could not get to.**
  - *What:* a decision does not tell a walk that failed from one that arrived. An
    agent held by something navigation does not know (a body without
    `NavigationGeometry`) fails its order as `Stuck` after about three seconds,
    then may choose a place behind the same body and walk against it again. The
    second choice also starts `decision.option_seconds` over, so a tactic that
    wears off with time does not. Ruling the tactic out is no cure: it comes back
    after `unavailable_seconds` and finds the same place.
  - *Where:* `NoteEnded` and `Execute` in
    `engine/src/logic/decision/DecisionAgentSystem.cpp`.
  - *Undecided:* how far round a failed place is avoided, for how long, by one
    agent or its whole group, and what ends it early.
  - *Consumer:* any enemy among loose bodies. Loss Function's Praying Man walked
    against a shut gate until the gate was given `NavigationGeometry`.
  - *Trigger:* enemies in a place with solid bodies that navigation is not told of,
    such as crates.
- **`nav.agent.goto <agent> aim`.**
  - *What:* sending an agent to the point under the local player's aim.
    `goto ... me` and explicit points exist.
  - *Where:* `engine/src/navigation/NavAgentConsole.cpp`; it needs the physics
    world's `PhysicsQueries::Raycast`.
  - *Trigger:* the first hands-on session that wants it.

## Engine-scope borrowers of the run scope

- **What:** a few engine-scope objects keep pointers into run-scope owners
  between the end of `Engine::Run` and `Engine::Shutdown`. The default render
  pipeline's features hold the content stack's mesh and material caches, and
  scheduled systems (input mapping, responses, navigation agents)
  hold its `DataAssetCache`; responses hold its `AssetRegistry` too. None dereferences them after the run; ASan runs of every exit
  path are clean. The shell and the authored UI feature were the cases that did,
  and are now released by `Run` (`docs/architecture/engine-lifetime.md`).
- **Where:** `DefaultRenderPipeline` (`engine/src/app/DefaultRenderPipeline.cpp`),
  `RegisterInputSystems`, `RegisterResponsesSystem`, and the systems
  `EngineSchedule::Shutdown` tears down in `Engine::Shutdown`.
- **Trigger:** the first teardown hook in any of them that touches what it
  borrows. That makes the borrow a real use-after-free, so the borrower is
  released in `Run`'s teardown in that change.

## Approach direction for sensor responses

- **What:** a sensor response cannot ask which way its activator crossed the
  volume (a one-way gate). A sensor sample reports occupancy transitions, not a crossing
  direction, and reading the activator's velocity afterwards would be a second,
  movement-specific source of the same fact.
- **Where:** `SensorOverlaps` (`engine/include/physics/SensorOverlaps.h`) and the
  cast in `engine/src/physics/SensorShapeQuery.cpp`, which knows the
  displacement that produced an Enter.
- **Trigger:** the first content needing a one-way trigger. The direction
  belongs on the sensor occurrence, as a vector field of the `sensor.*`
  events' payload, which a response then reads as a port.

## Which closed zone holds a reference's target

- **What:** a reference whose target is in no loaded document names the zone it
  is in only when its holder records one (`ReadEntityReference`'s `expected`);
  otherwise it reads "Not in a loaded zone" with the identity. The editor keeps
  no index of the identities in zones it has not loaded.
- **Where:** `ReadEntityReference` in
  `editor/level_editor/src/authoring/EntityReferences.cpp`.
- **Trigger:** a designer needing to find a reference's target in a closed zone
  when its holder records no zone -- a response command aimed at an entity in
  another zone is the first likely one. A world link passes its recorded zones
  as `expected` and does not need it.

## Turning a trigger's direction in the view

- **What:** a trigger draws an arrow for every direction its commands are given;
  the direction is edited in the inspector, not by dragging the arrow.
- **Where:** `ResponsesEditorAdapter::BuildViewport`; a dial or handle would
  commit through the same `SetVerbSequenceValue` step.
- **Trigger:** the owner's walkthrough of trigger authoring, or a designer
  asking to aim a bumper in the view.

## Verbs a mod's content may not run

- **What:** any response, and later any logic graph, may name any verb, `save.delete` and
  `application.quit` among them. Nothing marks a verb as one that only the game's own content runs.
- **Where:** `VerbDefinition` in `engine/include/authored/VerbRegistry.h`, checked where a binding
  compiles; which content is a mod's is known to the mounts of `docs/plans/deployment-packaging.md`.
- **Impact:** a downloaded level can delete a player's saves.
- **Trigger:** the first build that mounts a mod from outside the game (P14 of that plan). Mark the
  verb in its contract and refuse the binding when it loads, not when it runs.

## Naming and bounding a query's answer by annotation

- **What:** a generated query's result has no key and no limits. Loss
  Function's `lf.ctx.spread` declared its answer `spread`, at least 0, by hand;
  generated, it answers an unnamed `float`. No consumer reads a query result's
  key (an ability op names its own local), and nothing checks a result against
  a bound, so only the reference shows the difference.
- **Where:** the annotations in `engine/include/authored/AuthoredAnnotations.h`
  (`SENCHA_RESULT` and `SENCHA_MIN`/`SENCHA_MAX` read on verbs and parameters,
  not on a query's return) and `sencha-component-codegen`.
- **Trigger:** an editor that offers a query's answer by name or range, such as
  a response inspector reading a query source (above).

## Captured payload size

- **What:** a kept event holds its payload as `AuthoredValue`s, which carry a
  string and a vector beside the scalar and so take 88 bytes each. An event is
  held once however many wait on it, and warmed, nothing allocates.
- **Where:** `AuthoredOccurrence::Payload`
  (`engine/include/authored/AuthoredOccurrence.h`).
- **Trigger:** a producer whose events wait in their thousands, or a memory
  budget pass over the simulation.

## Predicting a firer's own projectile

- **What:** a client sees its own projectile only when the authority's arrives,
  a round trip plus the interpolation delay after the input. Nothing guesses a
  launch.
- **Where:** `ProjectileSystem::Launch` (authority only) and `Present`; the
  prediction pattern to follow is `PredictionJournal` beside
  `docs/gameplay/abilitykit.md`, "Prediction".
- **Trigger:** a game shipping projectile combat at internet latency. Guess the
  launch in the predicted ability pass as a local, unreplicated copy of the
  prefab flown on the command timeline; match it to the authority's projectile
  by instigator and launch tick when that arrives, and retire the guess. The
  guess strikes nothing.

## Region scaling for a second game

- **What:** what a region counts for is the game's own hit scale query, which Loss Function answers
  from its `DamageModel` data. The engine names no region and has no table of its own.
- **Where:** `StrikeDelivery::Scale`; `hit_scale_query` on a projectile and on `strike.trace`.
- **Impact:** none while one game uses it: each game writes the query once.
- **Trigger:** a second game that wants the same region-to-scale table. Then the table moves into
  the engine as data, and the query reads it.

## A span through a world link

- **What:** a `Span` runs straight between its two ends, so one that passes through a world link
  is drawn only on the near side, not as one mesh on each.
- **Where:** `span/Span.h`: `PlaceSpans` stops every span at the first aperture it passes from
  the front (`SpanReachBeforeLinks`), whatever made it: a beam to a point, a target or along an
  aim, or a contact line. A beam's end effect is held there too. `strike.trace` puts its `cue`
  where its ray leaves the shooter's side, so a tracer drawn from it stops at the aperture as well.
- **Impact:** a beam aimed through a portal is drawn to the aperture and no further; nothing of
  it shows on the far side.
- **Trigger:** the first level with a world link in which somebody holds a beam. Then a span takes a
  list of points, as a link passage gives them, and draws one mesh per leg.

## A cosmetic verb an ability invokes, on machines that do not run it

- **What:** an ability's `invoke` of `audio.play` or another cosmetic verb is
  presented by the authority and by the client predicting that ability, and by
  no other machine. An ability's cues reach every machine, and are the way for
  it to present.
- **Where:** `AbilityPass::Operate` (`abilities/AbilityPass.cpp`), which leaves
  `VerbInvocationSource::RelayToPeers` unset, since a relayed verb would be
  presented twice by the predicting client.
- **Trigger:** content that cannot use a cue for this. It either refuses such an
  `invoke` when the ability is declared, or relays it to every machine but the
  predicting one.

## The push of an effect reaction on a predicting client

- **What:** `EffectReactionSystem` runs on the authority, so its push reaches a
  client that predicts its own pawn only as a correction, which may snap. Its
  shake is sent (`NetCosmeticRelay`).
- **Where:** `logic/EffectReactionSystem.h`; prediction corrections in
  `docs/gameplay/responses.md`.
- **Trigger:** the first networked session where a remote player is shoved. It
  measures whether the shove snaps, and carries it in the predicted motion if it
  does.

## An event for each effect application

- **What:** content cannot answer an effect landing through `responses`; only
  `EffectReactionSystem` reads the application log.
- **Where:** `effects/EffectApplicationLog.h`.
- **Trigger:** the first content that must answer an effect rather than a
  strike, such as a sound for a heal. It declares an `effect.applied` event and
  decides which attribute's change its payload carries.

## Lag-compensated projectile contacts

- **What:** a projectile's contacts are decided against the authority's present.
  A target the firer saw at an interpolated, older pose is struck where the
  authority has it now.
- **Where:** `ProjectileSystem::Sweep`.
- **Trigger:** the same as hitscan lag compensation in `docs/plans/networking.md`:
  combat at internet latency where players notice. It needs a per-tick history of
  character capsules and body poses to sweep against.

## Bouncing and homing projectiles

- **What:** a contact strikes, passes through or stops a projectile; nothing
  reflects it or steers it.
- **Where:** `ProjectileSystem::Fly`.
- **Trigger:** a grenade that should skip off walls, or a seeker. A bounce is a
  third contact outcome (reflect the velocity about the normal, scaled by a
  restitution, while bounces remain) that strikes nothing; homing turns the
  velocity toward a target entity by a rate.

## Projectile poses on the wire every snapshot

- **What:** a flying projectile's `LocalTransform` changes every tick, so it is
  sent in every snapshot, though its path between contacts is fully described by
  its launch state.
- **Where:** `ProjectileFlight` and the replication change store.
- **Trigger:** projectile counts where snapshot budget is the limit. Replicate the
  segment (origin, velocity, start tick, gravity) once per contact and evaluate
  the pose on the receiver, with the root's transform left out of replication
  for those entities.

## Attachment placement over visible partitions only

- **What:** `PlaceAttachments` walks every attachment in the World each frame.
  Only the destroy drain and the holder check need the whole World; placement
  itself is needed only where a zone is visible. An unposed root also rebuilds
  its bind pose once per attachment per frame.
- **Where:** `PlaceAttachments` in `engine/src/attach/Attachment.cpp`, called from
  `FramePhase::ExtractRender` in `engine/src/app/EngineFramePhases.cpp`.
- **Trigger:** a level with many dormant zones whose attachments show in a
  frame profile, or a measured placement pass over the 0.25 ms budget.

## A surface that shows its fluid's flow

- **What:** a volume's `flow` carries what is in it, and nothing on its surface shows which way.
- **Where:** `sencha_fluid_surface.frag.glsl` draws a surface from its material and the view, and is
  told nothing of the `FluidVolume` it belongs to.
- **Missing prerequisite:** values of one drawn mesh that its material's shader reads.
- **Trigger:** a level with a current the player has to read. Until then a level can show it with
  particles or floating props.

## Waves that meet what stands in a fluid

- **What:** the waves on a fluid turn back at the edge of its surface and at a solid patch on it, and run through a post,
  a crate or a swimmer.
- **Where:** `FluidRippleMask` (`engine/src/graphics/vulkan/FluidRippleMask.cpp`) marks as water all that the surface's
  mesh covers, but for the meshes `FluidRippleExtraction` lists as solid.
- **Missing prerequisite:** a cheap answer to where solid things cut the level plane. A brush standing in a volume could
  be cut out of its surface at the cook; what moves has to be drawn each time it does.
- **Trigger:** a level whose water has pillars or moored boats the player watches the waves around.

## Shadows and outlines of a mesh its shader moves

- **What:** a material shader's vertex stage moves a mesh in the forward pass alone. Its shadow, its outline and the
  debug views draw it where it was authored.
- **Where:** `MeshForwardPass::MaterialVertexStage` chooses the stage; `ShadowDepthPass` and the outline mask
  have one vertex shader each.
- **Trigger:** the first moved mesh that casts a shadow, such as foliage in the wind. The one that moves now, a fluid's
  surface, casts none, and an outline around the level plane reads as around the pool.

## A linked view of another fluid

- **What:** a room seen through a world link takes the main view's fluid: submerged, the far
  room is fogged as if the fluid went on through the link, and from a dry room a flooded one
  is seen clear.
- **Where:** `FluidViewSystem` (`engine/src/app/FluidViewSystem.cpp`) holds one look for the
  presented view, and linked views run no post effects.
- **Trigger:** the first level that joins a dry room to a flooded one by a link. The look then
  belongs to each linked view, applied where its picture is drawn into the main one.

## Refraction in Kyusu's viewports

- **What:** a fluid's surface bends nothing in a viewport, as with `render.refraction` off. Everything else of it
  draws as in game.
- **Where:** `RecordSceneThenDisplay` (`editor/common/src/render/SceneThenDisplay.cpp`) gives blended draws the
  scene's depth and no copy of its colour; the copy would be one more target of `ViewportTargetCache`.
- **Trigger:** someone tuning how far a material bends the view, who has to play to see it.

## Authored post effects

- **What:** a transient post effect's weight is driven from C++ every frame, on whatever clock
  its writer picks, and `PostEffectContribution` carries its own `Held`/`Session` lifetime and
  `RemainingWallSeconds`. Camera shakes and mesh tints already have an authored envelope and cosmetic
  verbs (`presentation/EffectTiming.h`, `CameraShakeVerbs`, `MeshTintVerbs`); post effects have neither. A standing look, such
  as a level's bloom, is authored already, as [presentation settings](renderer/presentation-settings.md);
  this is about effects that come and go.
- **Where:** `engine/include/render/post/PostEffectContributions.h`,
  `engine/src/camera/CameraShakeVerbs.cpp`.
- **Impact:** a fade or a hit flash is C++ in the game, not data a designer tunes.
- **Trigger:** a second game effect that wants an envelope rather than a weight its own
  code drives. Give the contribution an envelope (attack, hold, release on wall or
  simulation time) and add a cosmetic verb, sharing `EffectTiming` where the
  clocks agree.

## A scale on a lasting effect's duration

- **What:** a lasting effect's length is its definition's `seconds`, with nothing
  at the application to lengthen or shorten it. `scale` multiplies magnitudes only.
- **Where:** `ApplyEffect` (`engine/src/effects/EffectSystem.cpp`), `effect.apply`
  (`engine/src/effects/EffectVerbs.cpp`).
- **Trigger:** a game choosing a length by difficulty, which Loss Function plans
  for its seizure effect (`assets/effects/prayer_seizure.sdata`). Add an optional
  `duration_scale` to `effect.apply`, default 1, without touching `effect.hold`.

## Contact lines on other machines

- **What:** a contact line lives on the authority only, so a client neither draws
  one nor knows its tip.
- **Where:** `engine/src/line/ContactLineSystem.cpp`.
- **Trigger:** the first game shipping a contact line in a networked session.
  Replicate the line's root as a prefab, as `ProjectileSystem` does, with its stage
  and instigator as a wire component like `ProjectileFlight`.

## Cook-time generation of anchored navigation links

- **What:** anchored links are hand-authored. The cook could sample walkable
  borders, pair them within rope range and validate clearance, emitting the same
  `NavLinkRecord`s.
- **Where:** `cook/src/assets/cook/NavigationCook.cpp`, `navigation/NavMeshSnapshot.h`.
- **Trigger:** the first level needing more anchored links than is reasonable to
  place by hand. Nothing at runtime changes: routes already read the records.

## Smoothing the view over a step

- **What:** the character mover climbs a ledge up to `StepHeight` (0.35 m) in
  one tick, and a first-person camera parented to the body rises with it, so the
  view pops up a stair rather than gliding.
- **Where:** `engine/src/physics/CharacterMover.cpp` decides the step and reports
  nothing about it; a presented camera effect beside `CameraBob`
  (`camera/CameraBobState.h`) would ease the view back down over the step.
- **Trigger:** content with stairs or ledges a player walks up in first person.
  That needs the mover to report the height it stepped on the tick it stepped
  (a neutral component like `StrideCycle`), and the camera effect to read it.

## Strides of characters a machine does not simulate

- **What:** `StrideCycle` counts from `KinematicState::Velocity`, which is
  owner-only on the wire, so on a client every other player's stride stands
  still: their rigs placed by `StrideCycle`, and any camera following them,
  would not step. Their footfalls are not heard either: `FootfallSystem` reads
  the same stride, and support, which a client does not receive.
- **Where:** `StrideCycleSystem` (`engine/src/movement/StrideCycleSystem.cpp`).
- **Trigger:** a spectator or third-person camera on a remote pawn, or a remote
  rig placed by its stride. Counting from the presented position's motion over
  the ground, rather than from velocity, serves both without sending anything.

## A step taken again after a correction

- **What:** a character put back to an earlier tick and run forward again, as a prediction correction does, can take
  a step on another tick than it did the first time. A restore finds what the capsule touches afresh, at a finer
  tolerance than the sweep that found it before. Measured on stairs with a small bevel on the nosing: 347 of 3,612
  tries ended elsewhere, by at most 2.4 cm, and none on a plain riser. 321 of them did before stairs looked ahead the
  way a character walks; the 26 it added are under 3 mm.
- **Where:** `CharacterMoverPool::RestorePosition` and `CharacterMover::Move` (`engine/src/physics`).
- **Trigger:** corrections seen at stairs in networked play, or a replay that has to end on the same bits there. What
  a mover touched would then have to be saved and restored with its position.
- **Consumer:** networked play in Loss Function.

## Steps made of box colliders

- **What:** a character walking straight at a step 0.29 to 0.32 m high that is a box collider stops at its
  foot for good on a quarter to a half of tries: 36 of 144 at 0.29 m, 37 at 0.30, 73 at 0.31 and 70 at 0.32,
  and none at 0.28 or 0.34. The same step in a level's mesh is always taken.
- **Where:** `BoxShape::GetSurfaceNormal` in the backend. At an edge the box answers with whichever of its
  two faces rounding picks. When that is the top, `CharacterVirtual` holds the character off by a contact
  that is nearly a wall and counts it as a floor, so it never tries a step. Nothing the engine passes in
  decides it.
- **Trigger:** content with a step, a kerb or a low crate of that height as a box collider. Make the backend
  answer for an edge by the contact's own normal, or give such a step a mesh.
- **Consumer:** that content; levels' brushes are meshes.

## Leaving the ground, sliding, and striking a wall

- **What:** `FootfallSystem` notes steps and landings. Nothing notes leaving the ground, the start or end of a slide
  (`Steep`), or striking a wall, and a step up is not even reported by the mover.
- **Where:** `FootfallLog` (`engine/include/movement/FootfallLog.h`). The first two come from `SupportState` as a landing
  does; a wall is velocity lost along a contact normal, which `CharacterMoverPool::Sweep` knows and does not keep.
- **Trigger:** the first sound, animation or rule that needs one of them.

## Editor shell windows following their window's view

- **What:** Kyusu's shell windows size their three surfaces by hand every frame
  instead of following their window (`UiService::CreateWindowSurface` and
  `SetWindowView`). They lay out at a scale of the editor's choosing
  (`ChooseUiScale` over the user's UI scale preference), not the window's
  display scale, and the engine already publishes the primary window's view
  with the display scale, so two owners would publish one window's view.
- **Where:** `ShellWindow::Update` in `editor/common/src/shell/ShellWindow.cpp`;
  `Engine::PublishWindowView`; `docs/ui/architecture.md` §13.
- **Trigger:** a UI scale setting the engine's window view carries (a player's
  interface scale on the options page), at which point the editor sets that
  preference instead of scaling its own surfaces, publishes views only for the
  windows it owns, and creates its surfaces as following ones.

## Changing level inside a network session

- **What:** `LevelChange::Request` refuses while a session runs once a level
  is loaded, because a peer is told which map to load only when it is admitted
  (`NetSession`'s announced map) and would stay on the old level. The first
  load is admitted, which is how `map` works for a client and for a host that
  began hosting first.
- **Where:** `engine/src/app/LevelChange.cpp`; the announcement in
  `engine/src/app/EngineFramePhases.cpp`.
- **Trigger:** a co-op game that changes level, rests or restores a save with a
  second player connected. Then announce level changes to admitted peers and
  release and request their bodies through the same change.

## Saving what was created at run time

- **What:** a save keeps the local participant's body root as a patch against
  its prefab (`sencha.bodies`), the runtime records held by the world and by
  that body (`sencha.held`), the run-time entities a zone keeps
  (`KeptWithZone`, each in the zone's `gained` list, a prefab spawn as its
  source and a patch, anything else whole), and the records held by authored
  and kept holders in their zone's `held` list, each with what it holds. It
  does not keep what a body's or a kept spawn's children carry (they come back
  as their prefab authored them), another participant's body or what it
  holds, the children of a kept entity that is not a prefab spawn, or a
  run-time entity nothing marked (a spawned NPC); such an entity in a zone is
  destroyed unrecorded when the zone unloads.
- **Where:** `save/EngineSaveSections.cpp`, `save/HeldRecordSaves.cpp`,
  `world/held/HeldRecords.cpp` (`ParkHeldRecords`),
  `runtime/spawn/SceneSpawnOverlay.h`, `zone/ZoneStateMemory.cpp` and
  `zone/ZonePackageImporter.cpp` (`MakeGainedMembers`), `app/LevelChange.cpp`.
- **Trigger:** a body or a kept spawn whose children carry state a player
  would miss (a turret's head aimed, a lit fuse on a child), a dropped item
  with a visible scene (see "A dropped item's world scene"), or a second
  player restored in co-op.
  Then give a kept member's and a body's children patches of their own, keyed
  by their place in the prefab.

## Replication change store copies every live entity each publish

- **What:** `ReplicationChangeStore::Update` copies every live `EntityState`,
  with its per-component byte and generation vectors, into `LiveEntities` on
  every publish, then sorts it. Measured on the profile preset, before the
  composition port: about five allocations and 0.18 us per replicated entity
  per publish, whether or not anything changed
  (`docs/plans/evidence/entry-entities/results.md`; `scripts/bench_replication.sh`
  measures it again).
- **Where:** `engine/src/net/ReplicationChangeStore.cpp` (`Update`, the
  `LiveEntities` rebuild), `engine/include/net/ReplicationChangeStore.h`.
- **Trigger:** a measured publish cost or allocation budget that replicated
  entity counts exceed: a scene, or inventory replication under the D3
  relevance filter, whose publish no longer fits its frame budget. It is not a
  dependency of definition composition or of inventory.

## Reloading an asset that now names one not loaded yet

- **What:** a load waits for what its asset depends on before it commits
  (`AssetPreloader`). A reload does not: when the changed file names an asset that is
  not resident, the reload's commit loads that one there and then, reading its file on
  the owner thread. Every kind that depends on others does this, materials included.
- **Where:** `AssetSystem::StageReload`, and the commits that load another asset:
  `DataAssetLoader`, `MaterialAssetLoader`, `SkinnedMeshAssetLoader` and
  `AnimationClipAssetLoader`. The waiting itself is `AssetPreloader::OnAssetStaged`.
- **Impact:** a hitch on the frame after such an edit. Reloads come from the hot
  reloader, which a shipped game does not have, and from stand-in retries, which run
  only after the registry changes.
- **Trigger:** content that changes while a shipped game runs, such as a mod mounted
  after start (P14 in `docs/plans/deployment-packaging.md`), or a reload hitch someone
  notices in Kyusu. Then commit a reload through the preloader's waiting.

## Authoring an ability variant in the Ability Workbench

- **What:** the Ability Workbench reads and edits a definition's own data, so
  it does not take an ability that extends or includes another
  (`AbilityWorkbench::Ability`).
  - Kyusu shows such a variant in the generic document sheet, as it composes
    and with provenance.
  - Op arguments are not described by the ability schema, so that sheet has no
    row for a variant's patched argument.
  - The variant has no strip, element views or live preview.
- **Where:** `editor/ability_editor/src/authoring/AbilityWorkbench.cpp` and
  its element, argument and preview views, all of which read `AbilityData()`.
  The composed value and provenance are on `DataDocument` (`ComposedData`,
  `CompositionResult`), and sparse writes are in `data/DataPatch`.
- **Trigger:** the first ability variant authored as content, or the
  AbilityKit work that brings variants to the workbench.

## What an object added beneath a placed prefab cannot keep

- **What:** a brush authored under a placement's member is kept while the scene
  is open, but a save writes the entity without it and the log says so. A
  placement's `add_entities` hold components only, and a brush names a mesh in
  the scene's own sidecar.
  - For the same reason such an entity is no longer hidden or locked once the
    scene is composed again.
  - Writing it changes the scene format: the resolver has to read the mesh from
    the document that placed it, and the cook has to follow.
- **Where:** `StripDocumentLocal` and `KeepBrush` in
  `level/src/document/SceneInstanceProjection.cpp`; the
  resolver's `EmitAddedEntities` in `level/src/scene_source/SceneComposition.cpp`.
- **Trigger:** the first prefab or level that builds onto a placed prefab with
  brushes, or that needs an object added there hidden or locked.

## A fragment included onto a prefab's own entity

- **What:** a fragment may go only onto an entity the prefab inherits.
  Aimed at one of the prefab's own entities, it is refused with
  `fragment_target`.
  - Supporting it means saving that entity as the difference from what the
    fragment supplies, not whole, which the local save path does not do.
  - Until then, a prefab that wants a fragment on its own root extends a base
    that owns the root.
- **Where:**
  - the resolver: `ComposeLayers` in
    `level/src/scene_source/SceneComposition.cpp`;
  - the local save: `EditorDocument::BuildSceneSource`.
- **Trigger:** the first prefab that includes a fragment without extending a
  base.

## Selections in the undo history across a rebuild

- **What:** a selection step records entity handles. Composing a scene again, or undoing a delete, makes the
  entities under new ones, so undoing to a selection from before that selects nothing. The edits themselves find
  their entities by identity. Found by reading, not reproduced.
- **Where:** `SelectCommand` and `SelectionSnapshot` in `editor/common/src/selection/`, which knows no scene;
  `EntityByIdentity` in `level/src/document/`.
- **Fix:** a selectable that carries its identity beside its handle, resolved by the workspace that owns the scene.
- **Trigger:** the next change to what a `SelectableRef` holds, or a report of a selection lost after an undo.
- **Consumer:** anyone who edits a variant and then changes what it is built from.

## Prefab harvest pins

- **What:** Kyusu rebuilds a derived prefab's patches from a diff of live state
  against the composed base. A value pinned equal to the base's (so a later
  base change does not reach it) is dropped. Data definitions keep it, because
  their patches are edited, not diffed. A keyed list's order is kept: a
  reordered list is harvested whole (`PatchFrom`).
- **Where:** `SceneInstanceProjection::Harvest` and its
  `PatchFromBaseline` (`level/src/document/SceneInstanceProjection.cpp`).
- **Trigger:** the first prefab that must keep a value its base later changes.

## Recomposing resident children while their base is edited

- **What:** while a base prefab is edited in Kyusu, children of it that are
  resident but not open keep their old composition until the base is saved.
- **Where:** `SceneSourceCache` invalidation and `SceneInstanceProjection`
  rebuilds in `editor/level_editor/src/document/`.
- **Trigger:** a live-preview workflow in which a base and its placed children
  are on screen together while the base is edited.

## Ability Workbench rows for cost provider arguments

- **What:** a cost group's `resources` show their provider and arguments as
  plain data. An op's arguments are laid out from the verb's or query's contract
  (`editor/ability_editor/src/authoring/AbilityArguments.cpp`); a resource's are
  not.
- **Where:** `AbilityArgumentProperties` reads `AbilityOpContractOf`, which knows
  ops only.
- **Trigger:** the first cost provider content authors use, which is
  inventory's item provider (composition Stage 4). The provider is declared
  since inventory landed; no content authors an item cost yet.
- **Consumer:** item-cost abilities (an arrow per shot, a bottle per drink).

## Rows for every condition of an ability

- **What:** the card of a condition in an ability has rows for `tags`, `hit` and
  `input` only. The eleven other kinds (`attribute`, `local`, `entity`,
  `phase_ticks`, `pulse`, `query`, `compare`, `target_lost`, `all`, `any`, `not`)
  are shown in words and edited in the file. An op's or a transition's `when` has
  no rows of any kind: it is read on the strip, added by the fix a problem offers,
  and otherwise edited in the file.
- **Where:** `MakeSchema` in `engine/src/abilities/AbilityDefinitionData.cpp` lists
  the three, and gives an op and a transition no `when`. A response's conditions have rows for most of these already
  (`editor/common/src/vocabulary/AuthoredConditionRows.h`), but an ability writes
  several another way, so they take an adapter or one form for both.
- **Trigger:** the next ability authored in Kyusu with such a condition, or the
  next change to what an ability's conditions may be.
- **Consumer:** every ability with a guard, a continuation on an attribute or a
  condition on a transition.

## The point of a cue that names no place

- **What:** a cue with neither `at` nor `targets` has (0, 0, 0) for its `point`,
  not where its actor is. A presentation that reads `point` for it is shown at
  the origin of the level. Kyusu says so on the cue's card.
- **Where:** `AbilityPass::PlaceOf` in `engine/src/abilities/AbilityPass.cpp`.
  Giving the actor's place changes what each such cue says in the cue log and a
  record's pulse cues, and whether a mispredicted one is shown twice has to be
  decided with it.
- **Trigger:** the first cue presentation that is used both with a place and
  without, or a report of a cue shown at the origin.
- **Consumer:** sounds and effects of an ability's own cues, such as a release or
  a charge, that are also given at a hit.

## Totals of counters under a name

- **What:** `counter.value` reads one counter. Nothing sums the counters whose
  names lie under a tag, such as every `star.*` for a gate that needs seven
  stars from any course.
- **Where:** `logic/CounterVocabulary.h`; names are gameplay tags, so
  `GameplayTagRegistry::IsDescendantOf` already answers "under".
- **Trigger:** content that gates on a sum across names. Then add
  `counter.total {name, holder?}` summing the holder's counters at or beneath
  the name.

## Clearing many counters at once

- **What:** counters are set one at a time; nothing clears every counter under
  a name or of a holder.
- **Where:** `logic/CounterVocabulary.cpp`.
- **Trigger:** a quest that resets its own state, a new-game-plus, or a run
  that starts over. Then add `counter.clear {name, holder?}`, publishing
  `counter.changed` for each counter it unsets.

## Journals and objectives

- **What:** counters hold quest stages, but nothing presents them: no journal,
  objective list or text keyed by a counter's value.
- **Where:** `docs/gameplay/counters.md`; presentation would read
  `HeldRecordIndex` revisions or subscribe to `counter.changed`.
- **Trigger:** a game that shows the player its quests or objectives.

## A thumbnail of the last presented frame

- **What:** a save's thumbnail is what the game's `SavedGameSummaryDefinition::Thumbnail`
  returns at capture. The engine cannot give it the picture a player expects,
  the last presented frame: a capture runs at the zone-residency step, before
  rendering, and the renderer has no readback.
- **Where:** `save/SavedGames.h` (`SetSummary`), the renderer's frame
  presentation.
- **Trigger:** a game whose load menu draws thumbnails. Then add a readback of
  the last presented frame that a thumbnail callback can encode, as a
  rendering item; the save side takes the bytes as it does now.
- **Consumer:** Loss Function's load menu.

## Counters that outlive a save slot

- **What:** every counter belongs to one save. Nothing holds progress shared by
  every slot of a profile: an unlocked costume, a finished-once flag.
- **Where:** `save/HeldRecordSaves.cpp`; held records have one root per save.
- **Trigger:** a game with unlocks that carry across save slots. Then give the
  profile a root of its own, saved beside the slots rather than in them.

## What a death without a save keeps

- **What:** a death with no save restarts the level from authored content
  (`LevelChange`). Counters the world holds survive it unless the request is a
  `LevelChangeRequest::NewGame` (a run that starts over). Counters a body holds always go with the released body. A game that
  restores its last save on death gets both back as saved.
- **Where:** `app/LevelChange.cpp`, `world/held/HeldRecords.cpp`.
- **Trigger:** a game whose death must keep a body's counters without a save
  (a counter of deaths). Then let the released body's records move to its
  participant, or to the next body, through the same request field.

## Counter changes on a client

- **What:** `counter.changed` is published where the verb ran, on the
  authority. A client is sent the counter's record but no event; a client HUD
  reads `counter.value` or watches its holder's `HeldRecordIndex` revision.
- **Where:** `logic/CounterVocabulary.cpp`, `world/held/HeldRecordIndex.h`.
- **Trigger:** a client presentation that must react to a counter changing
  rather than poll it, such as a co-op HUD popup when a star is collected.

## A held record revision per kind

- **What:** `HeldRecordIndex` keeps one revision per holder, moved by any
  record beneath it. A body's counter changing (a kill count) moves the body's
  revision, so the equipment pass re-walks a wearer's entries when a record is
  waiting for one, and a game's view of the body's entries rebuilds.
- **Where:** `world/held/HeldRecordIndex.cpp` (`BumpFrom`),
  `equipment/EquipmentSystem.cpp` (`Rebind`).
- **Trigger:** a profile in which counter writes on a holder show in the
  equipment pass or an inventory view's rebuilds. Then keep a revision per
  record kind beside the holder's, using the kind records are keyed by.
- **Consumer:** the equipment rebind and an inventory screen of a body that
  also holds per-player counters.

## A dropped item's world scene

- **What:** `Inventory::Drop` makes a bare pickup with a transform holding the
  entry. Nothing spawns a visible scene for it. A pickup `inventory.drop`
  keeps stays with its zone (`KeptWithZone`), written whole, since it is no
  prefab spawn; a scene spawned for it as a child would be lost at the first
  save, since a whole member keeps no children.
- **Where:** `inventory/Inventory.cpp` (`Drop`); the branch's definition field
  `world` (a scene by asset path) was left out because nothing spawned it; a
  pickup that is itself a spawn of that scene is kept as its source and a
  patch (`docs/gameplay/saves.md`, "What a zone gained").
- **Trigger:** a game whose dropped items are seen and picked back up in the
  world. Then give definitions a world scene spawned as the pickup's
  presentation, saved as its source and a patch.

## A definition section a layer registers

- **What:** `item.definition` is one schema inventory owns. It carries
  equipment's `equip` and `grants`, and a game's facts only as typed
  properties of one value each. Structured game data (a list of recipes, a
  table of upgrade costs) cannot live in the item's own file.
- **Where:** `inventory/ItemDefinitionData.cpp` (`MakeSchema`, `Compile`),
  `assets/data/DataAssetTypeRegistry.h`, which seals a registered schema.
- **Trigger:** the first structured game data that must live in the item's
  own file, or a second layer besides equipment that needs engine-read fields
  on an item. Then let the data type registry accept amendments to a
  registered schema, and move `equip` and `grants` into equipment's section.

## Predicting gives and transfers

- **What:** only the authority changes an inventory or what is worn; a client
  sees a give, take, transfer, equip or unequip when the snapshot carrying it
  arrives. (An owner does predict a press of what its equipment grants.)
- **Where:** `inventory/Inventory.cpp`, `equipment/Equipment.cpp`; the
  prediction journal abilities use (`abilities/AbilityPredictionJournal.h`).
- **Trigger:** a networked game whose inventory screen must answer a move
  before the round trip, such as a co-op shooter's quick swap.

## Weight, volume and grid rules

- **What:** a container admits by tag (`Accepts`) and entry count
  (`Capacity`). Item properties and `ItemPropertyTotal` (`inventory.total`)
  give the measure, so carried weight can be read and gated on, but no
  container refuses an entry past a weight, and nothing places an entry on a
  grid.
- **Where:** `inventory/Inventory.cpp` (`Admission`, `HasRoom`).
- **Trigger:** a survival game whose containers refuse past a carry weight,
  or an RPG with a grid inventory. Then a container carries
  `limit { property, max }`, consulted by `Admission` through
  `ItemPropertyTotal`.

## Inventory change events

- **What:** nothing announces that an inventory changed. Native code watches a
  holder's `HeldRecordIndex::Revision`; level data cannot react.
- **Where:** `inventory/Inventory.cpp`, `world/held/HeldRecordIndex.h`.
- **Trigger:** a HUD that pops up on a pickup, or a response that answers an
  item arriving. Then publish `inventory.changed {holder, definition, count}`
  from the operations, as `counter.changed` is.

## Possessions that outlive a body

- **What:** an entry held by a body goes when the body is destroyed (its held
  records settle away). A death without a save loses them; nothing drops them
  as a corpse's loot or keeps them for the next body.
- **Where:** `world/held/HeldRecords.cpp` (a departed holder's records),
  `inventory/Inventory.h` (`ItemChangeClass::Forced` moves).
- **Trigger:** a game whose death drops what the body held (a corpse run) or
  keeps it for the respawned body without a save. Then move the body's entries
  with a forced transfer before it is released.

## Shared containers

- **What:** `MayUseItem` lets an actor use what it holds, however deep. A
  container several actors use, such as a party's bag or a co-op team's stash,
  answers no to all but its holder.
- **Where:** every site that asks who holds an entry, not `MayUseItem` alone:
  `MayUseItem` (`inventory/Inventory.cpp`), which every use, item cost and equip
  asks; the walks over what a holder holds, which share `ForEachItemEntry`
  except `HeldEntries` in `Equipment::Cycle` and the rebind scan in
  `equipment/EquipmentSystem.cpp`; `ItemHolder` in the move admission, the
  former-holder lookup and the default `user` of `inventory.use`; and relevance
  anchoring, which sends an entry to its root holder's owner only.
- **Trigger:** a co-op or party game whose players draw from one bag. Then put
  the sharing rule in `MayUseItem` and `ForEachItemEntry`, move the two
  remaining walks onto it, and anchor a shared container's entries to every
  sharer.

## Placing an entry at a position, and dropping part of a stack

- **What:** `Inventory::Transfer` takes no position and `Inventory::Drop` no
  count. A give or a move appends to the container's order; nothing places an
  entry in a hotbar slot or a grid cell, sorts a container, or drops three
  arrows of twenty.
- **Where:** `inventory/Inventory.cpp` (`Transfer`, `Drop`), `HoldRecord` for
  the position.
- **Trigger:** a hotbar, a sort or a grid inventory. `inventory.entry` searches
  in the container's order and promises nothing about when an entry arrived, so
  it stays true when this lands; content that means "the entry just given"
  already reads the give's result.

## Authoring a container's contents from the container

- **What:** Kyusu authors "this chest holds 3 arrows" as an entity with
  `ItemEntry` and `Held`, whose holder is picked from a list of the document's
  identified entities. There is no "add item" on the chest itself, and no
  picking the holder in the view; a large level makes the list long.
- **Where:** `editor/level_editor/src/authoring/HeldEditorAdapter.cpp`,
  `GameplayVocabularyAdapters.cpp` (the item rows).
- **Trigger:** the owner's walkthrough of authoring a stocked chest, or a level
  whose holder list is too long to read. Then add a container verb that makes
  an entry held by it, and picking in the view.

## Keyed list deltas

- **What:** a replicated list resends by position, so a removal from the
  middle resends every element after it. Sending removed keys and changed
  elements avoids that, at the price of a tombstone per removed key held until
  every peer confirms it, as removed components are.
- **Where:** `ReplicationOwedFields` and the change store's list stamps
  (`engine/src/net/ReplicationChangeStore.cpp`), the list grammar in
  `engine/src/net/ReplicationCodec.cpp`.
- **Consumer:** `AbilityGrants`, whose revoke closes the gap.
- **Trigger:** a measured session where resends after middle removals exceed
  a tenth of an owner's bytes.

## Slot tables as replicated lists

- **What:** `ActorTimeLeases`, `ActiveAbilities` and
  `AnimRequestSet` stay fixed slot tables on the wire and in the change store;
  grants, equipment, tags and attributes cross as replicated lists. The cue log is
  a list on the wire, but one always as long as its ring, so its image is as large
  as a table's: about 1.3 KB an actor.
- **Where:** `time/ActorTimeLeasesWire.h`,
  `abilities/ActiveAbilitiesWire.h`, `anim/AnimRequestWire.h`, and
  `ReplicationCodec<AbilityCueLog>` in `abilities/AbilityCueLogWire.h`.
- **Consumer:** `ActorTimeLeases` first, then the cue log.
- **Trigger:** the replication bench or a session profile after the port
  showing these images as the largest remaining share of `Update`. After the
  port `EntityReplicationBench` measures images at 71% of `Update` at 1,000
  grant-holding actors, with these two tables 1,000 of the 1,216 B an actor
  carries (`docs/plans/evidence/replicated-lists/results.md`); their share of
  the time is not measured per component yet, which is the first step.

## A predicted replicated list

- **What:** a codec component is never predicted, so a list is never held in
  `PawnStateReplay`'s fixed shadow bytes or rolled back; the owner predicts
  with its grants, tags and attributes and keeps guesses in `ActiveAbilities`.
- **Where:** `net/ClientPrediction.h`, `prediction/PawnStateReplay.cpp`.
- **Consumer:** none yet.
- **Trigger:** a list the owner must simulate between snapshots. It needs
  variable-size shadow state.

## A list too large for one snapshot

- **What:** a replicated list never spans snapshots, because an entity is the
  unit of acknowledgement and is sent whole; a component whose widest encoding
  exceeds `kNetDefaultSnapshotBytes` is refused at startup (`ListTooLarge`).
  A collection that cannot fit one snapshot is entities (held records), not a
  list. Not planned.
- **Where:** `ReplicationLayout::AddErased` (`engine/src/net/ReplicationLayout.cpp`).
- **Consumer:** none.
- **Trigger:** a bounded value list that cannot be entities and exceeds
  `kNetDefaultSnapshotBytes`.

## A list declared once in a component's field description

- **What:** a list's scene form, save form and wire form meet at a by-value
  type written by hand (`AbilityGrantList`, `EquipmentRecordList`). Declaring
  the list on the handle member, its element a described struct, needs from
  the field-description work: a wire form per field kind taking
  `ReplicationWireContext` (tags, named ids, entities and `PersistableRef`,
  the last two not named ids), a described struct not tied to an offset in a
  row, a list kind (element, optional key member, most elements; scene form a
  JSON array composed by `MakeKeyedListRecordSchema`), and
  `RuntimeFieldsOf<T, SchemaPurpose::Replication>` stopping at a list as it
  stops at a `PackedScalarGroup`. This is the one entry for the list kind;
  the field-description work does not own it.
- **Where:** `core/metadata/TypeSchema.h`, `net/ReplicationLayout.h`,
  `abilities/AbilityGrantsSerializer.cpp`, `equipment/EquipmentStateWire.h`.
- **Consumer:** the first list component whose element is plain described
  fields.
- **Trigger:** field descriptions able to carry a wire form for entities and
  `PersistableRef` and a list kind. The replicated list field is built, and a
  named id already carries its wire form (`ReplicatedNamedLeaves`), so a list
  whose element is named ids and plain scalars needs only the list kind.

## More than thirty-two slots in a layout

- **What:** a record's slots are a 32-bit mask, so a layout has at most
  `kMaxEquipmentSlots` (32) slots and a wearer at most 32 records. Neither
  record storage nor the wire bounds it: the records cross as a replicated list
  declared at `kEquipmentRecordCapacity`.
- **Where:** `equipment/EquipmentLayout.h`, `EquipmentRecord::Slots`.
- **Trigger:** a layout that needs a thirty-third slot. Then widen the mask to
  64 bits and raise the capacity; the wire follows the constant.

## Effect grants are matched against every grant the target holds

- **What:** each pass, every grant entry of every lasting effect is looked for
  among its target's grants, and every effect-held grant is checked against its
  effect's entries: work proportional to effect grants times grants held on
  that actor, every tick, though nothing changed. Measured at 64 grants an
  actor (`docs/plans/evidence/actor-caps/results.md`).
- **Where:** `SyncEffectGrants` and `RevokeEndedEffectGrants` in
  `engine/src/abilities/AbilitySystem.cpp`.
- **Trigger:** a World where many actors hold tens of effect-held grants each
  (the evidence's full-room row is the shape), or the pass nearing the 1 ms
  mark. Then resynchronise an actor only when an effect on it began or ended.

## Tracing equipped grants that tie on an action

- **What:** two equipped grants whose slots tie on an action's top priority
  are not recorded when they are equipped. A press still reports
  `BindingAmbiguous`, so the tie is visible only when it is pressed.
- **Where:** `DeclareWornGrantEntries` in
  `engine/src/equipment/WornGrantEntries.cpp` knows every slot binding an item
  can be worn with; `Equipment::Equip` knows the pair at equip time. The
  ambiguity rule is in the press selection in
  `engine/src/abilities/AbilitySystem.cpp`.
- **Trigger:** a Kyusu check of a layout's bindings, which wants the same
  pairs, or the first content in which two slots share an action and a
  priority.

## Deriving a zone's equipped records as it loads

- **What:** the first equipment pass after 200 equipped NPCs arrive took about
  1.2 ms on the composition branch's profile build, because each record's
  derivation scans every `ActiveEffect` to find what it owns: records times
  effects. It is a one-tick cost at zone load; the steady pass was 75 µs
  (`docs/plans/evidence/equipment-overlay/results.md`).
- **Where:** `Maintained` and `Derive` in `engine/src/equipment/Equipment.cpp`;
  `FindEffectsOwnedBy` in `engine/src/effects/EffectSystem.cpp`.
- **Trigger:** a zone whose NPCs' adoption is measured above a frame's budget
  in the profile preset, or content that equips more than about 200 NPCs in
  one zone. Then keep an index of lasting effects by owner in the effect pass
  state, or spread a zone's adoption across ticks.

## One-shot effects when an item is equipped

- **What:** an item's `equip.effects` are maintained for as long as it is
  worn, so they must be Infinite. Nothing runs once at the moment of equipping
  or unequipping: a heal on putting a ring on, a sound, a curse that lands
  when a helm is first worn.
- **Where:** `inventory/ItemDefinitionData.cpp` (the equip fields),
  `Equipment::Equip` in `engine/src/equipment/Equipment.cpp`.
- **Trigger:** the first item that should do something once when worn. Then add
  `equip.on_equip` and `equip.on_unequip` Instant effect lists applied by the
  apply step, with the entry as their source, and decide whether a restore or
  a derivation replays them (it should not).

## Attribute bounds in an equip requirement

- **What:** an item's `equip.require` is a tag query on the wearer. Nothing
  refuses an equip on a stat ("requires Strength 16").
- **Where:** `inventory/ItemDefinitionData.cpp` (schema, compile, resolve),
  `EquipRequirementMet` in `engine/src/equipment/Equipment.cpp`.
- **Trigger:** the first game that refuses an equip on a stat or a level. Then
  add `require.attributes`, a keyed list of `{ key, attribute, require }` with
  `ValueBounds` (`math/ValueBounds.h`), and one struct in `attributes/` for the
  tag query and the bounds together, held by the item and by a slot.

## A requirement on a layout slot

- **What:** a requirement belongs to an item. A slot opened by progress (a
  third ring slot) cannot require anything of its wearer.
- **Where:** `EquipmentSlot` in `equipment/EquipmentLayout.h`,
  `ResolveEquipmentSlots` in `engine/src/equipment/Equipment.cpp`.
- **Trigger:** the first slot unlocked by progress. Then put the same tag query
  on `EquipmentSlot`, checked by `EquipRequirementMet`'s rule.

## Asking whether an equip would be admitted without doing it

- **What:** `Equipment::Equip` checks everything before it changes anything,
  but only as part of equipping. Nothing answers "could this be worn" without
  wearing it.
- **Where:** `Equipment::Equip` in `engine/src/equipment/Equipment.cpp`.
- **Trigger:** the first inventory screen that greys out what cannot be worn.
  Then split the check out of `Equip` into a const function both call.

## A second layer that takes part in moving an entry

- **What:** `ItemMoveAdmission` is one World resource with one `Admit` and one
  `Moved`. Equipment installs it through `InstallItemMoveAdmission`, which
  leaves another layer's admission in place and answers false, and the engine
  refuses to start a game whose equipment does not hold it. Two layers cannot
  both take part.
- **Where:** `inventory/Inventory.h`, `InstallEquipmentMoveAdmission` in
  `engine/src/equipment/EquipmentSystem.cpp`, the kit check in
  `engine/src/app/Engine.cpp`.
- **Trigger:** a second layer that must refuse or follow a move, such as a
  quest item that cannot be dropped. Then make the resource a list asked in
  order.

## Tool surfaces limited to the kits a game installs

- **What:** Kyusu and the Ability Workbench install every kit
  (`InstallEveryKitVocabulary`), so they list inventory and equipment
  components, verbs, queries and cost providers for a game that installs
  neither, as they already do for movement and physics. A runtime World
  installs only what its game asks for, and its verbs answer `Unavailable`.
- **Where:** `engine/src/app/EngineVocabulary.cpp`; the three editor hosts
  (`EditorDocument.cpp`, `VocabularyCatalog.cpp`, `AbilityPreviewSession.cpp`).
- **Trigger:** content authored for an uninstalled kit more than once (the
  content stack's "installs no inventory" warning in a real project), or the
  owner finding Kyusu's lists noisy for a game without inventory. Then the
  editor asks the loaded module which kits it installs and offers only those.

## The level's own reading of the project's vocabulary

- **What:** what a project's code can be told to do is read twice in Kyusu.
  Data, Abilities and graphs share one World of it (`ProjectVocabulary`), rebuilt
  when the project's content changes. A level's responses ask the World of the
  level itself, which also holds its entities and reads the declared names once,
  when the level is opened. So a tag or an ability declared and saved while a
  level is open is offered to a graph at once, and to a response only when the
  level is opened again.
- **Where:** `EditorDocument.cpp` (what fills a level's World) and
  `ResponsesEditorAdapter.cpp`, which hands it to the shared rows.
- **Trigger:** a name that one offers and the other does not, met in authoring, or
  the next adapter of a level that authors values or conditions. Then the level's
  rows are given the project's vocabulary and keep their World for entities alone.

## Owner-only fields a former owner keeps

- **What:** when ownership of an entity moves, the peer that lost it keeps the
  owner-only values it was last sent (a wearer's record sources). They are
  stale handles: entries are anchored to their holder, so the peer is no longer
  sent them and `ResolvePersistableRef` rejects a dead one.
- **Where:** `ReplicationOwedFields` in
  `engine/src/net/ReplicationChangeStore.cpp`.
- **Trigger:** the first content that moves a wearer's ownership (possession).
  Then send the gated fields' default image to the peer that lost ownership.

## Authoring a waiting record, and equipment from the entry

- **What:** Kyusu fills a wearer's slot by choosing an entry the wearer holds
  in the wearer's inspector. It cannot author a `hold` slot waiting with no
  source, choose which further slots a multi-slot item takes (it takes what an
  equip would), or equip from the entry's own inspector; and the choice list
  is every fitting entry in the document that the wearer holds.
- **Where:** `editor/level_editor/src/authoring/EquipmentStateEditorAdapter.cpp`.
- **Trigger:** the owner's walkthrough of equipping a guard in Kyusu, or the
  first content that authors a waiting slot (an empty quiver) or an item whose
  second slot must be chosen.

## Abilities and animation in progress across a load

- **What:** a load restores where characters are, how they move, what they
  were alerted to and told to do (`docs/gameplay/saves.md`, "Characters and
  actors"), but not what they were in the middle of. Ability records have no
  saved form, so an attack, a reload, a charge or any long action ends and is
  started again by whoever decides it; an NPC decides again within its
  decision interval. A toggled or held ability (a cloak, a sprint) is off after
  a load, and the effects it held through its lease end with it, since they are
  owned and not kept (`docs/gameplay/saves.md`, "Lasting effects"). Animation
  playback has no saved form either, so everything starts from its idle pose
  and blends.
- **Where:** `abilities/ActiveAbilities.h` (the records, which also hold a
  predicting client's guesses), `anim/` playback state.
- **Trigger:** a game with a toggle a player expects a quickload to keep (a
  cloak, a sprint), or a long action whose restart is visible. Then give
  ability records and animation playback saved forms, with an answer for a
  predicting client's guesses.

## A kept effect's time across a change of tick rate

- **What:** a save keeps a lasting effect's time left as ticks of the rate the
  game ran at (`AppliedEffects`, `remaining_ticks` and `ticks_to_period`), so a
  save loaded by a build with another fixed tick rate gives each effect that
  many of its own ticks: longer or shorter in seconds.
- **Where:** `engine/src/effects/AppliedEffects.cpp`, `RestoreEffect` in
  `engine/src/effects/EffectSystem.cpp`.
- **Trigger:** a game that changes its fixed tick rate between releases while
  old saves must keep loading. Then write time left in seconds, converted with
  the capturing tick length, in a new member read beside the old.

## System memory with no saved form

- **What:** what a system keeps in memory rather than on an entity has no
  saved form unless it registers a section, so it is gone after quitting. The
  engine's own that a player could notice are saved with the entities they are
  about (cooldowns, waiting responses, running graphs); a game system's is up to it.
- **Where:** `SavedGames::RegisterSection`.
- **Trigger:** a game system whose memory a player can reset by quitting and
  reloading. Then give it a section, writing time left rather than an absolute tick
  (`docs/gameplay/saves.md`, "Ticks").

## The frames before a restored body lands

- **What:** a restored level's actors act from the frame their zone is
  published, and the body and source-spawned members land a few frames later.
  An order or a sensor naming the body waits for it (`PendingReferences`,
  "occupied" seeds), but an NPC can take a step or a decision in the gap, and a
  response or a graph that was saved with the body as its instigator can run and
  find nobody. A game holds its cover until `RestoreStatus()` reports `BodiesRestored`.
- **Where:** `engine/src/participant_spawn/ParticipantBodySpawns.cpp`, the zone
  import in `engine/src/zone/ZonePackageImporter.cpp`.
- **Trigger:** a game that cannot cover the gap. Then hold a restored level's
  actors still until its bodies are restored.

## A game-extended list of save roots

- **What:** whose body and held records a save keeps is fixed to the local
  participant: `sencha.bodies` and `sencha.held` capture `LivingBodyOf` the
  local participant, `RestoredBodies` has one slot and the body spawn takes it
  for the local participant only, and a write with a bodiless local
  participant fails. The file is already keyed (`sencha.bodies` is
  `{"local": {...}}`); only the API is single-slot. Not built: a World
  resource of keyed roots, a body per participant root, a participant taking
  its saved id by key, and a per-root answer to "a write with no body".
- **Where:** `engine/src/save/EngineSaveSections.cpp`,
  `engine/include/participant_spawn/RestoredBodies.h`,
  `engine/src/participant_spawn/ParticipantBodySpawns.cpp`,
  `SavedGames::WriteRefusal` in `engine/src/save/SavedGames.cpp`.
- **Trigger:** a restore or level change admitted inside a network session
  (see "Changing level inside a network session"), so a co-op game can save a
  second player's body; or a game whose participant has no body and saves.
  Its consumer is co-op, and it also covers the other-participant part of
  "Saving what was created at run time".

## A capture spread over frames

- **What:** a zone capture skips entities and gained members whose rows did not
  change (`docs/gameplay/saves.md`, "Capture at scale"), but when every entity
  of a zone changed at once (5,000 props all moving) each is written and diffed
  in the one capture, on the owner thread. Not built: diffing a few changed
  entities per frame ahead of the capture, so a save or detach has little left.
- **Where:** `engine/src/zone/ZoneStateMemory.cpp` (`RecordPatches`).
- **Trigger:** the level-state bench's "every prop changed" capture over 8 ms
  (`docs/plans/evidence/level-state/results.md`), or a save or detach seen in a
  profile. Its consumer is a physics-heavy level. The bench measured 11.9 ms
  when the filter landed (10.7 ms before it), so the figure is past the
  trigger; building this waits on the owner's call.

## Capture off the owner thread

- **What:** a capture reads the World through every serializer's `Save`, so it
  runs on the owner thread. A serializer whose saved form follows its row
  (`IComponentSerializer::SavedFormFromRowAlone`) could write from copied bytes
  on a worker instead. Not built: copying changed rows out and writing them on
  the async lane.
- **Where:** `engine/src/zone/ZoneStateMemory.cpp`,
  `engine/include/world/serialization/IComponentSerializer.h`.
- **Trigger:** serializers that write from copied bytes, wanted for a capture
  that spreading over frames does not bring under budget.

## A cook warning for ids shared between level files

- **What:** two level files copied from one share authored ids. Waiting held
  records are scoped by level, so they never cross, but a bare `PersistableRef`
  from an entity that outlives a level (a body, a world record) to a level
  entity resolves by id against whatever is live and could find the twin.
  Nothing holds such a reference today, and no cook pass sees every level.
- **Where:** `level/src/cook/WorldCook.cpp` (the world cook
  checks only within a world).
- **Trigger:** the first component on a body or a world record that references
  a level entity by `PersistableRef`.

## Exporting only the levels entered since the last write

- **What:** a write copies every level's encoded zones (pointers) and encodes
  the resident ones that changed. A game of many levels pays the walk over every
  zone record per write.
- **Where:** `ZoneStateStore::ExportDurable`, `engine/src/zone/ZoneStateStore.cpp`.
- **Trigger:** a write measured above a millisecond on the owner thread in a
  many-level game.

## State kept for content that no longer exists

- **What:** a level renamed or removed between releases leaves its record in
  every save; it is carried forever, since nothing tells a missing level from
  one not yet visited.
- **Where:** `engine/src/zone/ZoneStateStore.cpp`, `engine/src/save/SavedGame.cpp`.
- **Trigger:** a shipped game that renames levels between releases.

## A verb op's result kept in an ability local

- **What:** a response's sequence names a verb's result and reads it in a later
  command; an ability's verb op cannot. An ability op already stores a query's
  answer in an entity local, so this is one more destination kind for a verb op.
- **Where:** `engine/src/abilities/AbilityPass.cpp` (`Operate`, the `Invoke`
  case) and the ability op's compiled form.
- **Trigger:** the first ability that must name what one of its ops made.

## Results for verbs beyond give and take

- **What:** `inventory.give` and `inventory.take` declare their entry as a
  result; no other verb declares one. Each further result is one declaration
  and one write through `VerbInvocation::Result`.
- **Where:** the verb's declaration and implementation; `inventory.transfer`,
  `projectile.launch` and `effect.apply` are the likely next.
- **Trigger:** a sequence that needs to name what one of those verbs made.

## Completing a verb or query command's names and keys

- **What:** the console completes a command's name and, for its first
  argument, a cvar name; it has no per-command completion, so `verb` and
  `query` do not offer the catalog's names or a verb's argument keys.
- **Where:** `engine/src/core/console/ConsoleCompletion.cpp` and
  `ConsoleCommandMetadata` (`core/console/ConsoleTypes.h`), whose layout a game
  module compiles against; `engine/src/app/VocabularyCommands.cpp` would supply
  the names.
- **Trigger:** the next module-ABI change to the console's command metadata, or
  a developer asking for it; then give a command an argument-completion
  function and have `verb` and `query` offer the live catalog.

## A client's console forwarding a verb to the server

- **What:** `verb` refuses an `AuthorityOnly` verb on a client, so a developer
  connected to a dedicated server cannot give an item from the client's console.
- **Where:** `engine/src/app/VocabularyCommands.cpp` (`RunVerbCommand`).
- **Trigger:** a developer who must give items while connected to a dedicated
  server without access to its console.

## Named ids inside nested structs and lists

- **What:** a named id (`docs/core-systems-map.md`, "Named-id fields") has a
  scene form only as a component's own member. One nested inside a described
  struct member goes through `WriteArchiveValue`, which has no form for it, and
  a list of named ids is the list field kind ("A list declared once in a
  component's field description").
- **Where:** `SceneComponentSerialization::SaveField` and `LoadField`
  (`world/serialization/ComponentSerializer.h`), and `WriteArchiveValue`
  (`core/serialization/Archive.h`), which takes no World.
- **Consumer:** the first component that holds a named id inside a struct.
- **Trigger:** that component; then route nested members through
  `SceneFieldCodec` with the World, as a component's own members are.

## Names as text in navigation components

- **What:** `NavAgent` holds its build profile, and `NavLink` its traversal, as `InlineString`, resolved at
  run time, where a named-id field would hold 4 bytes and be checked at load.
- **Where:** `navigation/NavAgent.h`, `navigation/NavLinkComponent.h`.
- **Consumer:** none waiting.
- **Trigger:** the next change to either component; convert its name then.

## Effect names in projectiles and contact lines as ids

- **What:** `Projectile` holds its hit, scaled and splash effects, and
  `ContactLine` its effect, as `InlineString<192>` (576 of a projectile's
  bytes, 192 of a line's), resolved at the first launch. As named-id fields
  they would be 4 bytes each and checked at load, as their tags now are.
- **Where:** `projectile/Projectile.h`, `line/ContactLine.h`,
  `ProjectileSystem::Resolve`, `ResolveLine` (`ContactLineSystem.cpp`), and
  `EffectRegistry` (`effects/EffectRegistry.h`), which has `Find` and `GetName`
  but no reserve and no wire key, while content names an effect before its
  asset is declared.
- **Consumer:** an arena shooter's projectile counts.
- **Trigger:** `EffectRegistry` moving onto `NamedDefinitionRegistry`, or a
  projectile-count profile where chunk size shows; then give `EffectId` a
  definition vocabulary and convert the fields.

## Removing an authored entity in the same patch as component edits

- **What:** a placement drops a source entity with `suppress`, a list beside
  its `patch`, while a component goes as `<component>: null` inside it. Writing
  entity removal as `"<path>": null` in `patch` would retire `suppress` and
  leave one member for every edit a placement makes.
- **Where:** `SceneInstanceRecord::Suppressed`
  (`level/src/scene_source/SceneSourceDocument.h`), the resolver's
  `ApplyOverrides` and the harvest's suppression.
- **Consumer:** none yet.
- **Trigger:** a plan that needs "this authored entity is gone" in the same
  patch document as component edits.


## Opening and closing a world link at run time

- **What:** a spatial link is active whenever both apertures are resident and
  valid; nothing can shut one. `DockGateBinding` gates a dock, and nothing gates
  a link.
- **Where:** `ResolvedLinks::Rebuild` (`engine/src/zone/ResolvedLinks.cpp`),
  `DockGateBinding` (`engine/include/zone/WorldConnectionComponents.h`).
- **Trigger:** the first content that gates a link. Generalise
  `DockGateBinding` to name a link as well, with a link closed while its gate
  is shut, rather than adding a second gate.

## Sight through a link

- **What:** sight is a range and cone check and one straight ray, so an observer standing in front of an
  aperture is unaware of a target seen through it. Hearing follows links.
  `ObservationMemory` holds world positions, and a relocation empties the
  relocated entity's memory.
- **Where:** `SightScan::Run` (`engine/src/perception/SightScan.cpp`); plan
  `docs/plans/spatial-portals/06-replication-and-presentation.md`, section 7.
- **Trigger:** the first authored encounter that needs an agent to see
  through a link. Then test the target's image carried through the mapping
  (`ApertureMapping` from the observer's side) for links near the observer
  only, its line checked with `RaycastThroughLinks`, and record the observation
  in the observer's space.

## A view under a part that joined its body late

- **What:** a camera under a part with a transform history of its own, attached to a body that had
  already crossed links, carries a `RelocationSerial` behind its root's. `ViewRighting` compares the
  two, so the body's next crossings wait and the view does not right itself on time; past
  `LeanFollower::kMostCrossings` it stands at once, counted and logged. Older than the righting of
  bodies. Found by reading; no shipped camera hangs that way. On a client, a part of a mirrored body
  that keeps a history and is not itself replicated never gets its body's serial, so a view under it
  is not righted at all.
- **Where:** `ViewRighting::QueueCrossings` (`engine/src/camera/CameraRightingState.cpp`) and
  `RelocationSerialOf` (`engine/include/world/relocation/RelocationSerial.h`).
- **Trigger:** a camera put on a turret, vehicle seat or carried prop that can cross a tilted link.
- **Consumer:** Loss Function's vehicles.

## What a peer newly sees of an entity it already knows

- **What:** an entity that becomes anchored to a peer after that peer has been introduced to it does not send it
  the owner-only values it can now see, unlike an ownership move. And an authored entity destroyed for a peer by
  relevance does not come back until its zone is imported again. The first was found by reading, not reproduced.
- **Where:** `ReplicationIntroduces` and its callers (`engine/src/net/ReplicationChangeStore.cpp`,
  `engine/src/net/ReplicationSnapshot.cpp`).
- **Trigger:** an anchor given to a peer mid-session that owns values of its own, or relevance used on authored
  entities in a level that stays loaded.
- **Consumer:** networked play in Loss Function.

## A replicated character with a parent on the client

- **What:** `Parent` is not sent, and `CharacterMoverPool::Reconcile` detaches a parented character only
  in partitions whose physics runs here. A character authored under another entity, in a zone this client
  runs no physics for, keeps its parent while the interpolation writes the authority's world-space pose to
  its `LocalTransform`: it is drawn off by the parent's transform. Found by reading, not reproduced.
- **Where:** `ReplicationInterpolationSystem` (`engine/src/net/ReplicationInterpolation.cpp`).
- **Fix:** detach on the client when an entity's pose is first taken from the authority, or compose the
  pose into the parent's space.
- **Trigger:** a replicated character placed under another entity in a level, or a game that parents its
  own copy of one.
- **Consumer:** networked play in Loss Function's authored levels.

## What a mirrored body's righting is not told

- **What:** a client draws a mirrored character turning upright from its serial's `LeanTurn` alone
  (`docs/gameplay/relocation.md`, "Righting a mirrored body"). How far standing up moved the body is not
  sent, so it turns about where it stands. An upright link crossed mid-ease is told as a jump is, and
  the body stands at once. A character's look arrives before the pose that goes with it is drawn, so a
  spectator's camera that pitches with the look pitches up to the interpolation delay early where the link
  turns the aim (one entered by a floor). No camera in the tree does that.
- **Where:** `RelocationSerial::LeanTurn` (`engine/include/world/relocation/RelocationSerial.h`), `LeanTurnOf`
  (`engine/src/world/relocation/Relocation.cpp`), `ReplicationInterpolation::InterceptsPose`.
- **Trigger:** one of them seen, or the first spectator camera. The first is a vector beside the turn; the second
  a way to tell an upright link from a jump; the third is the look held with the pose's samples.
- **Consumer:** a spectator or third-person camera on a remote pawn.

## A missed crossing's own body

- **What:** when a correction makes a tilted crossing the owner had not predicted, the owner's view
  turns upright and its own body stands at once. The body shows in third person, in its shadow and
  through links.
- **Where:** `PutBackLive` (`engine/src/prediction/PawnStateReplay.cpp`), which could record a
  `MirroredCrossing`: its `LeanTurn` is restored or replayed by then. A correction lands between two
  ticks, so the record has to wait for the capture that draws the body past it, and that capture's
  snap must not end the lean.
- **Trigger:** a third-person game whose players cross tilted links over a network.

## A light on a body turning upright

- **What:** a light on a body entity itself is extracted from its `WorldTransform`, so it stays
  where the body settles while the mesh around it turns. It also steps at the tick rate, as it
  always has. A light on a child leans with the body.
- **Where:** `LightWalk` (`engine/include/render/extract/LightWalk.h`), which `ExtractedPoseOf`
  would serve.
- **Trigger:** a character prefab with a light on its root, or a moving light seen to step.

## An eye righted through an opening at a crawl

- **What:** an eye drawn behind its exit comes past the plane as its body moves on and as
  it rights itself. A body that meets an opening in a floor slower than about 3 m/s, with
  its centre a radius from the edge the eye rights towards, has the eye pass the plane
  beside the opening, so a few frames are drawn from inside the wall around it. Nothing
  falls in that slowly; something lowered in, or flying, could.
- **Where:** `EaseLean` (`engine/src/world/transform/PoseLean.cpp`).
- **Trigger:** a movement mode, a low gravity or a moving platform that takes a character
  through an opening in a floor slower than that.

## Two crossings missed in one correction

- **What:** a client that missed two crossings is corrected through both between two ticks. Its body is drawn at the
  old place until the next one, and `IsDrawnBeforeTiltingCrossing` asks only about the newest. After a link that tilts
  them and then one that does not, a first-person camera does not hold its pitch.
- **What a player sees:** nothing when no frame is drawn between the correction and the next tick, and nothing wrong from
  that tick on. A frame drawn between them shows the old place pitched by what the first link turned the look's pitch
  by: much from an opening in a floor, nothing from one in a wall.
  `CameraRighting.WaitingAfterATiltAndThenAnOrdinaryLinkTheOldPlaceIsSeenPitchedByTheTilt` holds it to that.
- **Where:** `SampleAt` (`engine/src/world/transform/PresentationPose.cpp`), which knows a drawn pose is
  before the latest jump and not how many jumps it is before. `WorldTransformHistory` would have to
  keep the serial it was last captured under, which `PutBackLive` (`PawnStateReplay.cpp`) knows where it asks for the snap.
- **Trigger:** links near enough together to cross two within a round trip, seen to jump.

## Links judged against the default character

- **What:** the cook, Kyusu's validation and the sheet's rows ask whether a link's minimum
  rise brings a character's feet to the rim of an exit in a floor for the default
  `CharacterController` height, 1.8 m. A game whose character is another height gets the
  warning (`partition.link.exit_rise_too_low`) for 1.8 m. The figure Kyusu draws
  where somebody arrives is that character's size too. `world.reachable` already reads the
  height of the navigation profile it is asked about.
- **Where:** `kDefaultCharacter` (`level/src/cook/LinkCook.h`), passed to `ExpectedArrivalAt`
  (`document/LinkArrival.h`) and, for its height, by `JudgeAuthoredLinks` (`cook/LinkCook.cpp`) to
  `ValidateAuthoredLinks` (`cook/src/zone/WorldLinkValidation.cpp`).
- **Trigger:** the first game with a character of another height. Loss Function is the
  consumer. Pass the height of that game's character in place of the default.

## A thin shelf just in front of a tilted exit

- **What:** a character with no room where it comes out is moved out along the exit's
  normal by a sweep of the ball about its centre, so a shelf at head height that is
  thinner than the move can end up behind it. The whole capsule cannot be swept: it
  has no room where the sweep starts.
- **Where:** `NearestRoomToStandUp` (`engine/src/movement/CharacterRoom.cpp`).
- **Trigger:** the first level with a shelf, pipe or rail within a capsule's half
  height of a tilted exit.

## Curved-path crossing within one step

- **What:** a character's crossing is judged on the chord of one sweep, from
  where the sweep began to where it ended. A path that curves through an
  aperture and back out within one sweep is not seen.
- **Where:** `AdvanceLinkCrossing` (`engine/src/movement/LinkTraversal.cpp`).
- **Trigger:** the existing "Continuous sensor trajectories" trigger; solve it
  once there.

## A tether to an entity across a link

- **What:** relocation maps a tether's point anchor but leaves an entity
  anchor alone, so a character crossing a link while tethered to something
  left behind keeps a tether across the two spaces. Nothing decides whether it
  should end, follow the link, or refuse the crossing.
- **Where:** `CarryTetherPoint` (`engine/src/movement/MovementRelocation.cpp`);
  `AdmitCrossing` (`engine/src/zone/CrossingAdmission.cpp`).
- **Trigger:** the first content that tethers a character to an entity near a
  link (a grapple through a portal).

## A mirror's approach to a relocation

- **What:** a mirror holds the last sample before a relocation until the
  presented tick reaches the first sample after it, so for up to one snapshot
  interval it stands still at the aperture it is entering. Carrying the earlier
  sample through the mapping would keep both the approach and the departure
  moving.
- **Where:** `ReplicationInterpolation::Present`
  (`engine/src/net/ReplicationInterpolation.cpp`); plan 06, section 2.2.
- **Trigger:** the hold seen to matter at the snapshot rate a game ships with.
  The mapping has to reach the mirror for this. `RelocationTurns` is sent to
  the owner only, neither it nor the serial's `LeanTurn` holds a translation, so the mapping either goes on the
  wire with the serial or comes from the link the mirror resolves itself.

## The relocation serial on every command record

- **What:** each command record carries a presence bit and, once the pawn has
  relocated, 32 bits of serial: about 33 bits a record, up to eight records a
  command, roughly 2 KB/s upstream per client at 60 Hz.
- **Where:** `NetEncodePlayerCommand` (`engine/src/net/NetPlayerCommand.cpp`).
- **Trigger:** an upstream bandwidth budget, or a measurement showing the
  serial matters. Encode it once per datagram with a per-record "changed" bit,
  or as a delta from the newest record.

## A lease for a crossing only a reconcile makes

- **What:** a replayed crossing takes no participation lease on the client's
  runtime. When a reconcile leaves the pawn straddling a link that its live
  ticks never touched, nothing holds the far zone for it until its next live
  overlap.
- **Where:** `LinkTraversalSystem::Drain` (`engine/src/app/LinkTraversalSystem.cpp`).
- **Trigger:** a client whose physics participation of a link's far zone is
  observed to lapse while its pawn straddles after a reconcile. Then track the
  straddler from the `Reconciled` event's final crossing state, not from replayed
  overlaps.

## Relocation turns on owned entities that never cross

- **What:** `RelocationTurns` is derived on every `NetOwner` entity, a fixed
  gun included: 296 bytes each that a thing which never relocates never uses.
  Its default runs are not sent.
- **Where:** `ComponentTraits<NetOwner>` (`engine/include/net/NetReplicationComponents.h`).
- **Trigger:** a measured per-snapshot or per-chunk cost from it. Then add it on
  an owned entity's first relocation instead, outside prediction replay.

## Link records below the zone layer

- **What:** a link's ids (`LinkId`, `DockSide`) and its resolved record
  (`ResolvedLink`: frames, mappings, directions) are declared in `zone/`, so
  `physics/` and `movement/` read zone headers to move, query and cut collision
  through a link. Layering rule I names each file that does. Of what
  `LocalCollisionSets` reads, only whether both sides are in the Physics set is
  the zone layer's own.
- **Where:** `engine/include/zone/WorldPartitionIds.h`,
  `engine/include/zone/ResolvedLinks.h`; rule I in
  `scripts/check_engine_layering.sh`. `physics/` readers:
  `LinkedPhysicsQueries.h`, `LocalCollisionSets.{h,cpp}`.
- **Trigger:** Stage 11 of
  `docs/plans/spatial-portals/04-crossing-entities-and-rigid-bodies.md` (coupled
  bodies, whose owner in `PhysicsStepSystem` keeps a link and side per body), or
  any other `physics/` file that needs a link, whichever comes first. Then, before
  that work, move the ids and the link's geometry into a layer below both, have
  `zone/` fill in which sides are in Physics, and take the `physics/` files off
  rule I's list.

## A spatial index over resolved link ends

- **What:** with links resolved, each character's sweep is tested against every
  resolved end: two dot products per end after the slab reject, then the
  capsule tests where the sweep reaches a plane. The cost is linear in
  characters times resolved ends. In a Debug build it is about 0.13 to 0.2 µs
  per end per character (`docs/plans/evidence/spatial-portals/link-traversal-cost/`).
  A Release build was not measured.
- **Where:** `FirstApertureMet` in `engine/src/movement/LinkTraversal.cpp`;
  `ResolvedLinks` (`engine/src/zone/ResolvedLinks.cpp`), where plan 02 section
  3.3 places the index.
- **Trigger:** the link traversal bench in a Release or profile build showing
  more than about 1 ms a tick at a shipping level's link and character counts.
  The first step is that measurement: one Release or RelWithDebInfo run of
  `LinkTraversalBench.Generate`, building the `runtime_tests` target only. A
  rough extrapolation from the Debug numbers puts 1000 characters near 64 links
  at 1 to 3 ms, at or over the trigger. Then build the index inside
  `ResolvedLinks`, rebuilt with the table.

## Where the rule a focus follows an entity by lives

- **What:** `FocusSourceFollowing` (`app/SessionParticipantProjection.h`, beside
  the type that owns joining participant and session state) states that the
  primary focus source follows this machine's local control subject and a peer's
  source follows that peer's entity (`PeerFocusSource`, `net/NetZoneStreaming.h`).
  `PawnStreaming`, link traversal and run-time spawn placement
  (`ZonePlacement::PartitionOfFocusFollowing`, answered by `LoadedLevel`) read it; the
  primary half is fixed, not declared by the game.
- **Where:** `engine/src/app/SessionParticipantProjection.cpp`.
- **Trigger:** a game whose primary focus follows something other than its
  controlled entity (a spectator target, a camera rig). Make the followed entity
  a binding the game declares, so a link crossing relocates whatever the game's
  focus actually follows.

## What a probe ray sees past a link

- **What:** a probe ray that crosses a link continues against the linked
  halo's culled source triangles only, not the source zone's own neighbour
  halos, and bounces only the source lights the halo kept. Ambient occlusion
  rays do not follow links. A world zone cooked on its own
  (`RecookComposedDependents` recooking a zone whose composed scene was saved)
  is compiled as a level without a world (`CollectLevelCookInput`): its world's
  links are in the world scene, so it has no linked halos and none of the
  navigation links a same-zone world link gives the zone, and its navigation
  drops them until the next world cook. A world scene recooked the same way, after
  a scene it composes from was saved, fails with `partition.link.zone_unknown` if it
  holds links, and its world keeps the last cooked scene until the next world cook.
  A level without a world compiles its own links and is not affected.
- **Where:** `BuildLinkedBakeHalo` (`cook/src/assets/cook/LinkedLightTransport.cpp`),
  `CookAuthoredLinks` in `level/src/cook/LinkCook.cpp`,
  `level/src/cook/DocumentRecook.cpp`;
  the rules are in `docs/renderer/baked-lighting.md`, "Light through links".
- **Trigger:** a source room whose look through an aperture depends on a
  neighbouring zone's geometry, a visible AO seam at an aperture, a designer
  previewing link light from a single-zone cook, or an agent that stops using
  a same-zone link after a recook. Then give a single-zone cook its world's
  inputs, as `WorldDocument::WorldLinkNavLinksOf` already does for navigation.

## What a character is made of, and what a wheel rolls on

- **What:** a character's body has no surface, so an impact on one is presented by the row for any surface, the same for flesh
  and armour. What a wheel stands on is told as an entity with no kind.
- **Where:** `CharacterMoverPool`, which builds a character's body from `CharacterController`; the vehicle's wheel contacts.
- **Consumer:** hit sounds that tell one enemy from another; tyre sounds by surface.
- **Trigger:** the first of either.

## Authored contact reporting

- **What:** a body reports its contacts when code sets the flag
  (`BodyDesc::ReportsContacts`, `PhysicsWorld::SetReportsContacts`). No component
  carries it, so content cannot ask for it, and a body built again when its zone
  returns starts silent until code sets it again.
- **Where:** `RigidBodyBinding::Reconcile` (`engine/src/physics/RigidBodyBinding.cpp`),
  which builds the `BodyDesc`, and `physics/components/Collider.h`.
- **Consumer:** props striking characters and impact sounds
  (`docs/plans/physics-overhaul.md`, Stage 4).
- **Trigger:** the first feature that needs contacts from authored content, or from a
  body that must keep reporting across its zone's return.

## Particles behind blended meshes

- **What:** quads and ribbons draw after every blended mesh surface, because
  `MeshForwardPass` sorts and draws its blended items privately and the
  particle feature draws after it. A particle behind glass draws over the glass.
  Mesh particles do not: they are opaque and drawn before the meshes.
- **Where:** `MeshForwardPass::Draw` (`BuildTransparentOrder`),
  `ParticleRenderFeature`; `docs/renderer/particles.md`, "Ordering".
- **Consumer:** content placing effects behind glass, water or other blended
  surfaces.
- **Trigger:** the first scene where that is seen. Merge the two blended
  streams into one ordered list both features record from (they already share
  `BuildBackToFrontOrder`), which is a forward-pass change rather than a
  particle one.

## The tick a particle spawn request was made on

- **What:** a `vfx.emit` or `vfx.attach` request carries no tick, so every
  request made during one frame's ticks starts at that frame's presentation
  update with age zero. At a low frame rate, impacts from several ticks start
  together. Anchored effects do not need it: they are placed at the presented
  pose each frame, which already lags their ticks by the interpolation alpha.
- **Where:** `ParticleSpawnRequest` (`particles/ParticleRuntime.h`),
  `ParticleOperations::Emit`.
- **Consumer:** rapid-fire weapons whose impact effects should stagger at the
  tick rate.
- **Trigger:** a visible bunching of transient effects started in one
  multi-tick frame. Carry the invocation's tick and start the instance aged by
  the presentation time since it (`PresentationTime::SimulationSeconds` minus
  the tick's time), clamped to the step.

## Prewarming a placed emitter

- **What:** a placed emitter starts from time zero whenever its zone becomes
  visible again, so a steady vent or a waterfall builds up over its particles'
  lifetime in front of the player instead of being there already. An effect
  whose `far_rate` is 0 builds up the same way when the player comes back
  inside its `far_distance`. Pausing an emitter off screen does not: it keeps
  its population (`docs/particles/runtime.md`, "Level of detail").
- **Where:** `ParticleAnchoring::SweepPlaced`, `ParticleRuntime::Start`, and for
  far emission `ParticleRuntime::Attend`.
- **Consumer:** ambient effects in rooms the player walks back into, and far
  ambient effects the player approaches.
- **Trigger:** a placed effect seen building up as its room streams in, or as
  the player closes on it. Advance a newly started (or newly near) placed
  instance by an authored prewarm time, in steps of `particles.max_step`, before
  its first draw, within a per-frame prewarm budget.

## The aperture test for emitters far from every link

- **What:** while any link is active, `FindApertures` tests every world-space
  state against the apertures each update, about 390 instructions an emitter
  (a link far from 4000 held emitters costs the update 18.6 % in instructions,
  and 19 % in wall-clock; `docs/particles/runtime.md`, Benchmarks). An instance
  clear of every aperture then steps the form with no link test, so the step
  itself pays nothing.
- **Where:** `ParticleRuntime::FindApertures`
  (`engine/src/particles/ParticleRuntime.cpp`).
- **Why not now:** the cheaper test needs a clearance kept per instance between
  updates (how far its states and spawn path can travel before reaching an
  aperture, spent as the step's reach and the anchor's motion are), which is
  state that must be invalidated when links, wind or the effect change.
- **Consumer:** a level with links and thousands of world-space emitters in
  play at once.
- **Trigger:** such a level whose profile shows `FindApertures` over 5 % of the
  particle update.

## Colliding particles across workers

- **What:** wandering particles move across `JobSystem` workers and records are
  written across them (`docs/particles/runtime.md`, "Workers"), but a colliding
  emitter's step, its rays included, and every emitter's expiry and emission
  stay on the frame thread.
- **Where:** `ParticleRuntime::MoveAhead`
  (`engine/src/particles/ParticleRuntime.cpp`) and `ParticleRuntime::Step`
  (`engine/src/particles/ParticleStateStep.cpp`).
- **Why not now:** the ray budget's fair shares hand rays an emitter leaves to
  the emitters stepped after it, an order a fan-out would have to plan first by
  giving each emitter exactly its share, which changes what a heavy frame looks
  like; and `PhysicsQueries` is not established as safe to call from workers. The
  default budget holds collision to about 0.7 ms, under the 1 ms gate.
- **Trigger:** a game raising `particles.max_collision_rays` until
  `CpuScope::ParticleCollide` passes 1 ms in a real scene. That needs the shares
  fixed before the fan-out, contact-effect requests merged in emitter order, and
  concurrent narrow-phase queries proven safe against a stepped-out physics world.

## Timing a burst by dragging it on the deck

- **What:** the particle workspace marks each burst on the deck at its time
  (delay plus the burst's time), but the marks are not movable: a burst's time is
  typed on the card.
- **Where:** `ParticleWorkspace::Facet` (marks made with `Movable` false) and
  `ParticleWorkspace::MoveMark`, which would preview the burst's `time` through
  `ParticleEffectWorkbench::PreviewEdit` and commit on `TimelineDrag::End`, as
  `ParticleLifeCurves` does for a key.
- **Trigger:** the owner's walkthrough of Hoshi, or a designer timing several
  bursts against each other, which typing makes slow.

## Placed particle emitters playing in the level viewport

- **What:** a `ParticleEmitter` placed in Kyusu's level workspace shows as its
  entity marker (the `particles` place icon) and nothing more: the level
  viewport runs no `ParticleRuntime`, so the effect is seen only in Hoshi's
  preview or in a running game. Lights, by contrast, light the viewport.
- **Where:** `editor/level_editor/src/authoring/EntityMarkers.cpp` (the marker);
  the viewport's render path in `editor/level_editor/src/render/`; the runtime
  and extraction a preview would reuse are `ParticleRuntime`, `ParticleAnchoring`
  and `ParticleExtractor`, as `ParticlePreviewSession` and
  `ParticlePreviewRenderFeature` drive them for Hoshi.
- **Consumer:** a designer placing and tuning ambient effects (steam vents,
  dripping water, torches) against the level's geometry.
- **Trigger:** the owner's walkthrough of placing an emitter in a level, or a
  designer asking to see placed effects in place without launching the game.

## Pointing the particle preview's emitter

- **What:** the preview's emitter starts at the origin facing up, so a cone
  always opens upward and an impact cannot be previewed against a wall or a
  slope's normal. The ground is a physics slab colliding particles strike, and
  there is nothing else to strike.
- **Where:** `ParticlePreviewSession::FrameAt` (the frame's `Axis` and
  `Rotation`) and `ParticlePreviewControls`.
- **Trigger:** an effect authored for a surface normal other than up (a wall
  impact, a ceiling drip) that a designer needs to see as it will play.

## Contact effects in Hoshi's preview

- **What:** the preview plays the effect it shows but not its contact effects:
  its runtime resolves them in its own cache, which holds only the shown effect,
  so each contact counts unresolved and the readout says contact effects are not
  played there. Nor does it show contact marks, which need a surface with
  triangles to be cut from; the readout says that too. The game does both.
- **Where:** `ParticlePreviewSession` (`Stage`, its `DataAssetCache`), and
  `ParticleRuntime::ResolveContactAssets`.
- **Trigger:** a designer tuning a contact effect against its parent, such as a
  spray's splash. Stage the contact effects named by the working document into
  the preview's cache beside it, following edits to them as the shown effect's
  reload does. For marks, give the preview's ground slab a mesh whose triangles are
  kept, and a `DecalMarks` drawn by the preview's queue.

## Particles with a size when they collide: grazing contacts, edges and size changes

- **What:** a colliding particle's surface meets a surface: its ray reaches its
  half size past its centre, and it stops or rests half its size off the struck
  surface's plane, where its surface touched it (`docs/particles/runtime.md`,
  "Collision"). That is exact against a plane met along the ray. It is not a
  sphere sweep: a particle passing an edge or a corner within its half size of
  it, or grazing a surface whose plane its centre's ray does not meet, still
  overlaps it; a curved surface is met as its tangent plane at the ray's hit;
  and a resting particle keeps the height its size gave it when it settled, so
  one that shrinks afterwards (`settling_debris` shrinks over its last 15 % of
  life) shrinks toward that point above the floor.
- **Where:** `EmitterStep::Sweep` and `ContactRadius` in
  `engine/src/particles/ParticleStateStep.cpp`. A sphere sweep needs
  `PhysicsQueries::SweepShape`, which builds a backend shape on every call (the
  blocker recorded under "Spatial queries", "Clearance measure").
- **Consumer:** large debris drawn as meshes skimming walls and ledges.
- **Trigger:** content whose sized particles are seen cutting through edges or
  corners, or `PhysicsQueries` accepting cached shapes for the clearance measure.
  Then a sphere sweep per emitter radius (half its largest size), cached once per
  emitter definition, measured against the ray cost (about 0.7 µs) first.

## A particle effect when a particle dies

- **What:** a contact can play an effect (`contact_effect`); a particle's death
  cannot, so a spark cannot leave a puff of smoke where it burns out.
- **Where:** `EmitterStep::Expire` (`engine/src/particles/ParticleStateStep.cpp`),
  beside the contact effect request it would share, with the same per-update
  limit, depth and queue.
- **Trigger:** the first effect authored to answer a particle's death, such as
  fireworks or burning embers.

## Particles lit by the scene's shadows and probes

- **What:** a `lit` quad takes the ambient hemisphere and the view's lights, but no light's shadow, no probe and no
  baked light, so a splash in a light's shadow is as bright as one out of it.
- **Where:** `LightAt` in `particle_billboard.vert.glsl`. It needs the lighting set (`LightBindings`), which
  `ParticlePass` does not bind.
- **Trigger:** lit particles seen glowing in a shadowed room. Then bind the lighting set and sample one shadow tap and
  the probes once for each particle, at its middle, not for each pixel.

## Mesh particles lit by the scene's lights

- **What:** a mesh particle is lit by the ambient hemisphere alone (sky above,
  ground below, the ambient floor). Point and spot lights, shadows, probes and
  baked light do not reach it, and it uses no material or normal map.
- **Where:** `ParticleMeshPass` and `particle_mesh.frag.glsl`.
- **Trigger:** debris or other mesh particles visibly wrong under a level's
  point lights (dark chunks in a lit room, chunks glowing in a dark one). Then upload the view block as `ParticlePass`
  does (`UploadMeshViewUniforms`) and take the lights through `light_reach.glsli`.

## Re-keying a duplicated ability element by schema

- **What:** duplicating an ability phase, op or transition re-mints every
  string `key` member anywhere in the copy, walking the JSON itself, instead of
  the schema's declared `StableKey` fields as the data sheet's duplicate does.
  The ability schema leaves an op's `when` conditions and its arguments open,
  yet conditions carry their own `key`, so a schema walk would leave copies
  sharing identity with the originals.
- **Where:** `RemintAbilityKeys` in
  `editor/ability_editor/src/authoring/AbilityDocumentEdits.cpp`; the shared
  walk is `RemintStableKeys` in `editor/common/src/data/DataDocument.cpp`.
- **Trigger:** the ability schema (`engine/src/abilities/AbilityDefinitionData.cpp`
  `MakeSchema`) declaring the shape of conditions and arguments. Then
  `DuplicateAbilityElement`
  uses `DuplicateDataArrayElement` and `RemintAbilityKeys` is deleted.

## Routing around a closed gate

- **What:** `FirstDockToward` (`zone/DockRoute.h`), the route navigation and
  zone hunts share, does not read gates. A navigation agent is sent to the
  fewest-docks dock even when a door bound to it (`DockGateBinding`) blocks it:
  it walks into the door, is stuck, and replans to the same dock. A hunt, which
  travels as a record, goes through as the contract says a gate never changes
  membership.
- **Where:** `engine/src/zone/DockRoute.cpp`; `DockGateBinding`
  (`engine/include/zone/WorldConnectionComponents.h`).
- **Why it waits:** the runtime holds no open or closed state for a gate. A
  gate is a world-scene entity whose body blocks; `DockGateBinding` names the
  dock it guards and nothing more, and the editor's reachability takes gate
  states as scenario assumptions. A route cannot skip a closed gate until
  something says it is closed.
- **Consumer:** the first content with a door that closes on a dock. Loss
  Function has none.
- **Trigger:** that content, or a run-time gate state (a door's open fraction,
  a component the door's logic sets). Then skip a dock whose bound gate is
  closed in the search, for agents; a hunt keeps ignoring gates.

## A tooltip on a component as a whole

- **What:** a designer adding `CrossesZones` (or `ZoneHunt`) in Kyusu sees its
  name and no explanation, since a tag has no field to carry a tooltip.
  `SENCHA_TOOLTIP` is a field annotation only: the codegen
  (`tools/component-codegen/ComponentCodegen.cpp`) rejects it on a struct,
  `ComponentDefinition` has no description, `IComponentSerializer` exposes
  none, and the inspector (`ComponentPropertySource.cpp`) has nothing to show
  on the component's group or in the Add Component menu's notes.
- **Where:** those three, plus the module ABI (a virtual on the serializer
  interface).
- **Consumer:** `CrossesZones`, `ZoneHunt`, and every tag component.
- **Trigger:** the next change to the component codegen or the serializer
  interface, or the first content to put a tag component on a character in
  Kyusu. Then carry a struct-level `SENCHA_TOOLTIP` through
  `ComponentDefinition::Tooltip` and the serializer to the inspector, and give
  `CrossesZones` its text ("Lets this character follow through docks into
  other zones; without it, it stays in its own").

## A zone transfer from inside a query

- **What:** `RuntimeWorld::MoveEntitiesToZones` runs on the owner thread
  outside any query. There is no `CommandBuffer` form.
- **Where:** `RuntimeWorld::MoveEntitiesToZones`.
- **Consumer:** none yet; the membership step queues its transfers and applies
  them after its loop.
- **Trigger:** a game system that must change an entity's zone from inside a
  query.

## A children index for the Parent follower

- **What:** the `Parent` partition follower and `RootAndDescendants` scan every
  `Parent` once per dispatch round that has moves, so a transfer that moves
  children costs a second round whose scan finds nothing new.
- **Where:** `engine/src/world/transform/TransformHierarchy.cpp`.
- **Consumer:** every zone transfer.
- **Trigger:** a profile where that scan shows in a tick with transfers, for
  example a crowded zone with many parented entities while things cross. Then
  keep a parent-to-children index in `Parent`'s hooks.

## An opt-out from crossing for dynamic props

- **What:** every dynamic rigid body in a zone partition changes zone when it
  goes through a dock. Nothing authored keeps one at home.
- **Where:** the engine's body crossing rule (`ClassifyBodies`,
  `engine/src/zone_rules/EngineZoneRules.cpp`); `docs/zone/membership.md`,
  "Who may cross".
- **Consumer:** none yet.
- **Trigger:** content that needs a pushable prop to stay in its room. Then
  add an authored tag that refuses the crossing and places the body back, as
  for a character without `CrossesZones`.

## Entities in the persistent partition never change zone

- **What:** the membership step never sweeps the persistent partition, so a
  body there (a player's pawn, anything spawned into partition 0) belongs to no
  zone wherever it walks; only its focus follows the docks.
- **Where:** `ZoneTraversalTable::Advance`.
- **Consumer:** the residency record (`docs/zone/membership.md`, "Saves"),
  which records a move into or out of partition 0 against the world scene's
  scope, so an attachment's carry already survives a save.
- **Trigger:** a game that wants a persistent-partition entity to join a zone,
  or a zone entity to leave for partition 0, through a dock.

## Replication of a whole member

- **What:** a kept run-time entity with no source and no identified parent is
  written as a `whole` member, whose payload is its entity record alone. Its
  record cannot say it replicated (`NetReplicated` is marked at run time and
  has no saved form), so an entity made again from one stops replicating. The
  `moved` form and the hunting entry carry a `replicated` flag; `whole` does
  not, because it is a released form whose record an older build reads key by
  key and would refuse.
- **Where:** `RecordGained`'s `whole` branch (`engine/src/zone/ZoneStateMemory.cpp`);
  `MakeGainedMember` in `engine/src/zone/ZonePackageImporter.cpp`.
- **Consumer:** none yet: no shipped content keeps a replicated run-time entity
  without a source.
- **Trigger:** a networked game whose kept run-time entities without a source
  must replicate after their zone reloads. Then `whole` gains a versioned
  wrapper (a format decision) or such entities are written `moved` without an
  origin, as kept children already are.

## A spawned scene with several entities at its top

- **What:** `scene.spawn_hold` accepts a scene with several entities at its
  top, but only the authority sees it. A replicated entity names the scene it is
  the single root of, and a client builds the whole scene for each one named, so
  naming the scene on every root would build it once per root.
- **Where:** `HeldSceneSpawns::FixedLogic`
  (`engine/src/runtime/spawn/HeldSceneSpawns.cpp`), `NetSpawnPrefab`
  (`engine/include/net/NetSpawnPrefab.h`), `NetPrefabSpawner`.
- **Blocked by:** the replicated form. `NetSpawnPrefab` would have to say which
  of the scene's entities this is and which spawn it belongs to, and a client
  would have to join the roots of one spawn, which changes the wire format.
- **Consumer:** Kairo graphs that hold a wave as one scene
  (`docs/plans/kairo.md`, section 9).
- **Trigger:** a networked level that holds such a scene, or the next change to
  the replicated form of a spawn.

## Linked views in Kyusu viewports

- **What:** a Kyusu viewport draws an aperture as its outline and an arrow, not
  the view through it, and no light a link carries. Linked views and light images
  (`docs/renderer/linked-lights.md`) are extracted and drawn by `DefaultRenderPipeline`'s
  features; `EditorRenderFeature` composes its viewports itself.
- **Where:** `editor/level_editor/src/render/EditorRenderFeature.cpp`;
  `docs/renderer/linked-views.md`.
- **Consumer:** a designer judging a level's layout through its links without
  play in editor.
- **Trigger:** the first level whose layout cannot be judged from the aperture
  overlay and play in editor. Declare each viewport's linked views as views of
  the editor's composition, waiting on its shadow work, with the selection,
  carried camera and surface pass the runtime uses.

## A caster cut by two links at once

- **What:** a shadow caster holds one clip plane. The half of a mesh straddling one link that also
  reaches behind the aperture of a second, lit one is cut at the second alone in the shadow of the light
  the second carries, so for that light the part beyond the first link's plane casts as well.
- **Where:** `CutDoubleSidedWhereItReachesBehind` (`engine/src/render/LightImageCasters.cpp`) and
  `ShadowCasterItem::ClipPlane`; the instance data holds the plane in the matrix's bottom row, which has no
  room for a second.
- **Consumer:** two links close enough for one body to stand in both, the second carrying live light.
- **Trigger:** such a level, with the wrong shadow seen in it. A second plane needs wider instance data
  in the clipped pipelines, which linked views would then share.

## Cheaper light images

- **What:** every fragment a view shades runs the range test for each of the view's
  light images, at most 8, whether or not the image's lit space comes near the
  fragment's object; an image near the edge of its range shades to nothing yet is still
  drawn and ranked. Three optimizations: cull images per object against each image's
  `Reach` box, so a draw carries only the images that can reach it; reject cheaper in
  the shader loop (the aperture's plane before the range, or a coarser bound first);
  fade out an image whose contribution at the view is weak, and drop it before it takes
  a slot.
- **Where:** `LightImageSelection::Select` (`render/LightImageSelection.h`) and the
  image loop in `engine/shaders/standard_lighting.glsli`;
  costs in `docs/renderer/linked-lights.md`, "Cost".
- **Consumer:** levels whose links carry live light (`WorldLink::CarriesLiveLight`).
  When every link carried it, play in a Debug build lost frame time enough that it became
  opt-in.
- **Measured:** images add 0.04 to 0.06 ms of GPU time a frame in a Release build, a
  tenth of what 64 ordinary lights cost there, and at most 0.13 ms of CPU time. A Debug
  build takes 3.6 ms to choose them with four nested views (`docs/renderer/linked-lights.md`, "Cost").
- **Trigger:** a Release capture of a level in which images add more than 0.5 ms to a
  frame, GPU and CPU together.

## Previous-frame image on the last nested aperture

- **What:** where nested views end (the budget is spent, the depth limit or the
  nested area floor is reached), the last aperture shows the flat colour. It
  could show the previous frame's image of the view it would have drawn,
  reprojected, so a corridor of facing ends looks endless.
- **Where:** `LinkedViewSelection::Offer` (`render/LinkedViewSelection.h`),
  `LinkedViewCompositeFeature`, `LinkedViewRecorder`'s targets.
- **Consumer:** content with facing links whose flat end cap players notice.
- **Trigger:** the end cap reported as visible at the shipped budget
  (`render.linked_views.max` 4, `max_depth` 4).

## Shared targets for views with disjoint screen rectangles

- **What:** every view slot owns a whole-screen target (times
  `render.linked_views.scale`) though a view draws only inside its scissor.
  Views whose scissors do not overlap, and that are not seen in one another,
  could draw into one target.
- **Where:** `LinkedViewRecorder` (`graphics/vulkan/`),
  `LinkedViewDrawPlan::Decide`.
- **Consumer:** a game that raises `render.linked_views.max` at high resolution.
- **Trigger:** `linked_view_target_bytes` over 10% of the device's VRAM at
  1440p or above with the shipped or the game's budget.

## One linked view plan a frame, cameras only where used

- **What:** `LinkedViewSelection::Offer` carries a camera through its link (an
  oblique projection and a frustum) for every request, chosen or not, and
  `ParticleSystem` runs the same selection again at presentation update with the
  whole budget and no memory of last frame's views (`AppendLinkedViewers`). The
  camera could be built only for a request that is taken or kept as a viewer, and
  the particles and the renderer could share one plan, which would also close the
  one case where a view the renderer draws has no particle viewer
  (`docs/renderer/linked-views.md`, "Particle detail").
- **Where:** `render/LinkedViewSelection.cpp`, `particles/ParticleSystem.cpp`,
  `render/extract/RenderViewExtraction.cpp`.
- **Consumer:** scenes with many active links in sight, where requests far outnumber
  the views drawn.
- **Trigger:** a scene with many active links in sight where selection or the particle
  viewer plan is a measurable share of the `Extract/LinkedViews` scope or the
  particle update. With one link in sight the whole scope is 9 microseconds at six
  views (`docs/plans/evidence/spatial-portals/nested-view-cost/`). Sharing the plan also has to
  settle its order: particles plan at presentation update, before extraction.

## Decals that change only shine or bumps

- **What:** a decal covers its surface's colour, roughness and bumps together, by
  one alpha. It cannot make a patch of wall wet or polished, or dent it, and
  leave the colour under it alone.
- **Where:** the decal pipelines of `MeshForwardPass`, which light the decal's own
  material and blend the lit result over the surface.
- **Consumer:** a wet or polished patch, a dent that keeps the wall's paint.
- **Trigger:** the first of those wanted on a surface whose colour the decal
  cannot carry itself. The surface's shader must then read the decal before it
  is lit, which costs every surface that can take one.

## Decals projected onto the scene's depth

- **What:** a decal is geometry cut from the surface it lies on, so one that moves
  every frame is cut again every frame. Nothing paints a box's picture onto
  whatever the depth buffer holds.
- **Where:** `ClipToDecalBox` (`render/DecalClip.h`) and
  `MeshForwardPass::DrawOpaqueThenDecals`. A projected one would be drawn from
  `OverSceneDepth`, where a pass may read the scene's depth.
- **Consumer:** markers that keep moving.
- **Trigger:** a game that needs a glowing ring or a danger zone sliding over
  uneven or detailed ground.

## Editor viewports on the scene view content

- **What:** a linked view records the runtime's scene content features through
  `ISceneViewContent`, but Kyusu's viewports compose their own scene in
  `EditorRenderFeature::RecordViewportView` (backdrop, grid, brush bodies,
  chrome), a third description of what a scene view draws.
- **Where:** `editor/level_editor/src/render/EditorRenderFeature.cpp`,
  `render/SceneViewContent.h`.
- **Consumer:** the editor drawing linked views ("Linked views in Kyusu
  viewports" above), or a new pass that both the game's views and the editor's
  must draw. A change inside a pass both already call, as
  `MeshForwardPass::DrawOpaqueThenDecals` is, reaches both without this.
- **Trigger:** either of those. Move the viewport's scene half onto content
  objects recording a `RenderViewFrame`, keeping editor chrome its own.

## Occlusion-aware linked view ranking

- **What:** linked views rank by the eye's near volume, projected area, last
  frame's view and link id. An aperture hidden behind a wall still asks for a
  view and can take the cap from a visible one.
- **Where:** `RanksAhead`, `LinkedViewSelection::Select` (`render/LinkedViewSelection.h`).
- **Consumer:** levels with more link ends in the frustum than
  `render.linked_views.max`, some behind geometry.
- **Trigger:** a level where a visible aperture shows the flat surface while a
  hidden one holds a view (`linked_views_dropped_count` nonzero with a visible
  flat aperture). Feed occlusion into the request and rank unseen requests
  last. The occluders must be what the renderer draws (a depth pyramid of the
  main view, or zone-to-zone sight through apertures), never physics collision:
  a static collider with no mesh would hide an aperture the player can see, and
  `render/` does not read `physics/`.

## Displacement through docks and at spawn

- **What:** only a link crossing records where a displaced entity stands
  (`RelocateThroughLink`). An entity whose crossing row never crosses (a
  projectile, a kinematic or static body) walks or flies through a dock into the
  next zone's space and stays stored where it was, unrecorded; a projectile or
  spawn made in its spawner's zone (`ZonePartitionOf`) while the spawner stands
  in another zone starts out displaced and unrecorded; a kept projectile loaded
  from a save comes back without its entry. Each is drawn only by views of the
  zone storing it.
- **Where:** `ZoneTraversalTable::Advance` (`zone/ZoneMembership.cpp`) skips
  rows that are neither `Crosses` nor `HomeBound`; `ProjectileSystem::Launch`;
  `zone/DisplacedEntities.h`.
- **Consumer:** a level where such an entity is seen in a zone whose storing zone
  is not in the frame's visible set, or through a linked view into the zone it
  stands in.
- **Trigger:** that level. Sweep never-crossing rows through docks against the
  zone they stand in (the record's zone, else their storage's) and record the
  dock's far zone at the same call; have a launch or spawn copy its spawner's
  record onto the group it makes; save the zone stood in with a kept
  projectile's patch.

## Displaced entities on a client

- **What:** `DisplacedEntities` is not replicated, and a client does not fly
  projectiles, so a client's mirror of a projectile the authority displaced
  has no entry and is drawn only by views of the zone storing it. Two things
  displace one: a crossing, and a launch past an opening into a zone that runs no
  logic, which stores the shot with its instigator (`RecordZoneShotStartsIn`,
  `engine/src/projectile/ShotPlacement.cpp`).
  A client's own predicted crossing does record, on its own World, and nothing
  reconciles that entry with the authority's state.
- **Where:** `zone/DisplacedEntities.h`; the mirror's pose and serial arrive
  through replication (`docs/plans/networking.md`, section 7.5).
- **Consumer:** networked play with linked views.
- **Trigger:** a client that sees a bolt vanish into a link the host sees drawn.
  Replicate the zone stood in with the entity (beside `ZoneChangedAt`), which serves
  both. Recording it from the relocation serial change and the link the pose
  crossed serves a crossing alone: a launch changes no serial.

## Intersect brush operation

- **What:** the Subtract modifier is the only solid boolean a mapper can
  author. There is no Intersect (keep only where a brush overlaps another).
- **Where:** `level/src/brush/SolidBoolean.h` already wraps the
  solver for any operation; a new modifier kind beside `SubtractModifier`
  would route through `BrushCuts` the same way.
- **Consumer:** the Subtract modifier's kind table.
- **Trigger:** a level that needs a shape only an intersection gives, such as
  an arch cut to the curve of a vault.

## A passage pushed through an open brush

- **What:** an open brush (a lone face, or a room with a face separated)
  opens a passage only where one of its faces lies flush against the
  passage. A passage pushed through an open brush trims the brush's face,
  but keeps its own faces on the far side, because an open brush has no
  inside to hide them in. A closed room hides them.
- **Where:** `SubtractCutter::Flush` handling in `SubtractFromBrush`,
  `level/src/brush/BrushSubtract.cpp`.
- **Consumer:** the Subtract modifier on an Inner brush.
- **Trigger:** a mapper who pushes passages into open rooms rather than
  drawing them flush, and sees the passage's end standing in the room.

## Restricting a cutter to chosen brushes

- **What:** a cutter cuts every visible solid brush in its zone document that
  it overlaps, except its own descendants. A mapper cannot name which brushes
  it cuts.
- **Where:** `BrushCuts::Reaching` in `level/src/document/BrushCuts.cpp`.
- **Consumer:** the Subtract modifier, as a field on `SubtractModifier`.
- **Trigger:** a cutter that must pass through one brush and cut the next,
  where parenting the first brush to the cutter is not an answer.

## An Inner cutter passing through a solid

- **What:** an Inner brush with Subtract opens the rooms and Inner cutters it
  touches, but leaves any outward solid brush it passes through whole, and
  draws its own faces inside that solid.
- **Where:** `BrushCuts::Reaching` in
  `level/src/document/BrushCuts.cpp`, which pairs only brushes
  of the same orientation.
- **Consumer:** the Subtract modifier on an Inner brush.
- **Trigger:** a level that mixes outward detail brushes with rooms and runs a
  passage through one, where an outward cutter beside the passage is not an
  answer.

## Coplanar merge across brushes

- **What:** cook cleanup merges coplanar faces that draw alike only within one
  brush piece. Two brushes' faces in one plane stay separate faces.
- **Where:** `MergeRedundantFaces` in
  `level/src/brush/BrushCleanup.cpp`. Cells own whole pieces, so
  a merged face spanning pieces has no owner; only a merge bounded by the cell
  could exist, and it would change material boundaries and lightmap charts.
- **Consumer:** the cell cook.
- **Trigger:** a cooked level whose brush or collision triangle count shows in
  a profile.

## T-junctions across zones

- **What:** cook cleanup shares seam vertices only within one zone document.
  Where two zones' brushes meet at a dock, their seam can keep T-junctions.
- **Where:** `ResolveTJunctions` in
  `level/src/brush/BrushCleanup.cpp`, run per document from
  `CollectCookBrushes`.
- **Consumer:** the world cook.
- **Trigger:** a visible crack at a dock between two zones.

## Hidden-face islands past the solver budget

- **What:** hidden faces are worked out by uniting each island of touching
  opaque brushes in one solve, under the cut triangle budget. An island the
  solver refuses, or one past the budget, cooks with all its faces and the
  cook warns `brush.cleanup.uncleaned`. Results are not cached between cooks.
- **Where:** `RemoveHiddenFaces` in
  `level/src/brush/BrushCleanup.cpp`.
- **Consumer:** cook cleanup.
- **Trigger:** a level that warns `brush.cleanup.uncleaned` for a budget, or a
  measured cook where the union dominates the time. Then split islands by
  cell or cache each island by content hash.

## Navigation preview reads uncleaned brushes

- **What:** the editor's navigation preview builds from the brushes as
  authored. The cook builds navigation from the cleaned ones, so the two can
  differ where buried faces mattered to the voxelizer.
- **Where:** `BuildDocumentNavigation` in
  `editor/level_editor/src/document/DocumentNavigation.cpp`.
- **Consumer:** the navigation preview.
- **Trigger:** a preview navmesh that differs from the cooked one in a level.

## Level conventions lengths nothing reads

- **What:** the `level.conventions` schema still declares `shell_thickness`,
  `opening_width`, `opening_height`, `space_height` and `open_face_material`.
  The spatial model that read them was removed
  (`docs/plans/brush-subtract-and-cook-cleanup.md`, section 8), so they are
  read into `LevelConventions` and used by nothing. They stay because a project's
  conventions asset may carry them, and the schema and those assets should
  change together, in one versioned step.
- **Where:** `LevelConventionsSchema` and `LevelConventionsFrom` in
  `level/src/document/LevelConventions.cpp`.
- **Consumer:** `conventions.get` and the Data workspace's conventions sheet.
- **Trigger:** the next change to the `level.conventions` schema (drop them in
  the same version step, with an upgrade that strips them), or a new tool that
  wants a default doorway or room size (give it these fields under its own
  names then).

## Mirror and Array as operations

- **What:** agents can add and remove Subtract (`brush.subtract`), but have no
  operation for a brush's Mirror and Array modifiers, so a row of windows or
  a mirrored wing is made by the designer in the Modifiers rows, or by an
  agent as separate copies (`entity.duplicate`).
- **Where:** `editor/level_editor/src/operations/BrushOperations.cpp` (beside
  `brush.subtract`, through `EditorScene::SetBrushModifiers`).
- **Consumer:** the `kyusu-level` skill and any agent laying out repeated
  geometry.
- **Trigger:** an agent proposal that has to stand in copies where the
  designer would have used an Array or a Mirror, or the designer asking for one.

## Resource keys that hold across a module boundary

- **What:** `ResourceStore` keys resources by `std::type_index(typeid(T))`.
  That identity is only as stable as RTTI across shared libraries, and every
  lookup hashes it.
- **Where:** `engine/include/ecs/ResourceStore.h`, used by
  `World::AddResource`/`TryGetResource` and by `RuntimeZoneRecord::Resources`
  for per-zone resources.
- **Impact:** the engine and the game modules it loads today resolve the same
  `type_info` for a shared resource type, so lookups agree. A module whose
  `typeid` differs from the host's would not find the host's resource.
- **Trigger:** a game module that registers or reads a resource type the host
  also uses and is built so that RTTI is not merged across the boundary (hidden
  visibility, a platform without vague-linkage merging), or a profile that
  shows resource lookups on a per-frame path. The fix is a stable key per
  resource type in the same spirit as `ComponentTypeId`.

## Spatial index for straddling roots

- **What:** `StraddlingMeshTable::CollectRootsNearOpenings` walks every root
  carrying transform history in the visible partitions holding an active link end,
  plus the persistent partition and the roots recorded as standing in one of those,
  and tests each against each end it may be drawn through. The cost is linear in
  those roots times those ends, once a frame, about 130 instructions a root with
  two ends. The roots' descendants cost only their own count, and parented
  entities elsewhere in the World are not visited
  (`docs/plans/evidence/spatial-portals/straddling-meshes/`). One cost of other
  content remains: `Query::ForEachChunkIn` tests every chunk of the root archetype
  against the walked partitions, so roots stored in other zones add chunks (1,441
  instructions a build for 5,000 of them).
- **Where:** `engine/src/render/extract/StraddlingMeshes.cpp`; the walk is the one
  function a spatial index replaces.
- **Trigger:** a spatial index over movers lands (PVS or spatial partitioning), or a
  profile of a shipping level shows the pre-pass above 2% of the frame's CPU time.
  Then answer the roots near each end from the index.

## Navigation around openings in a floor

- **What:** a navmesh is baked from the level's uncut geometry, so an opening in a floor is
  walkable ground to an agent. It paths straight over one and falls through. The cook also
  offers no route through a link from a floor to a ceiling: the ceiling end's anchor stands
  off the mesh, so the link is left out with a warning.
- **Where:** `cook/src/assets/cook/WorldLinkNavigation.cpp` gives the links; the agent's
  area would be marked from the same apertures where the navmesh is built.
- **Trigger:** the first agent meant to walk in a room with an opening in its floor. Then mark
  each such aperture's rectangle, grown by the agent's radius, as an area of its own that the
  default query filter excludes, and give a one-way link down to what stands below the far end.

## A floor opening that fills a shaft with no rim to stand on

- **What:** a character kept from crossing an opening in a floor is put on the rim
  (`NearestRoomOnRim`). When no side of the rim has room for the capsule, as with an opening that
  fills the whole floor of a shaft and a blocked far side, it is held at the plane
  instead: the centre stays `ApertureStandOff` in front of it, the lower half of the capsule in the
  opening, with nothing under it. It does not cross, sink or jitter, and a jump or a push
  against the wall ends the same way
  (`FloorOpening.WithNoSideOfTheRimToStandOnTheCharacterIsHeldAtThePlane`), but it stands on
  nothing, so its support reads none, until the far side clears.
- **Where:** `AdvanceLinkCrossing`, where `CrossingAction::PutOnRimElseHoldInFront` finds no rim
  (`engine/src/movement/LinkTraversal.cpp`).
- **Trigger:** the first level with an opening that fills a shaft's floor, or a ceiling-to-floor
  link whose far side can stay blocked. Then name a pose to give it (the far side's own rim, or
  the last position in front of the opening) and put the character there as the rim is.

## A set's asked reach is per-machine state

- **What:** the reach an opening's sets hold for a character larger than the default is asked by
  the character's own sweep and grows at the next physics step, on each machine separately. A
  client that replays several ticks can therefore use an opening its original tick met as floor,
  or the other way. Only a character whose reach exceeds `LocalCollisionSets::ReachMargin`
  (3.203 m) is affected.
- **Where:** `LocalCollisionSets::AskReach`, asked from `CharacterMoverPool::ChooseStaticCollision`
  (`engine/src/physics/CharacterMoverPool.cpp`).
- **Trigger:** the first character profile larger than the default used in networked play. Then
  derive the reach from the controller and speed limit when the character is bound, so every
  machine and every replayed tick holds the sets at the reach it needs before it moves.

## Meshes reaching past the mover reach

- **What:** only roots whose presented origin stands within `kStraddlingRootReach`
  (2.5 m) of an end are tested. A mesh reaching through from a root standing
  farther, such as a long pole carried by its end or a vehicle, is drawn whole and
  pokes through the wall behind the far end. It is not counted.
- **Where:** `CollectRootsNearOpenings` (`engine/src/render/extract/StraddlingMeshes.cpp`).
- **Shadows:** in the light a link carries, the part beyond the plane casts nothing.
- **Trigger:** content whose mesh reaches more than 2.5 m from its root's origin
  through an opening. Then grow the reach per root by its group's bounds radius,
  carried on a component the spawn writes, rather than widening the reach for all.

## A character stranded beside an aperture

- **What:** a root is tested only while its origin is in front of the plane. A
  character stopped in the rim band, its centre behind the plane it entered and
  outside the rectangle, is drawn whole, poking through the wall behind the far
  end, until `LinkTraversalSystem::StrandedTicks` (30 ticks) move it out.
- **Where:** `PointInFrontWithinApertureReach` as used by
  `CollectRootsNearOpenings`; the rescue in `engine/src/app/LinkTraversalSystem.cpp`.
- **Trigger:** a report of a mesh seen poking through during that half second, or
  the rescue's delay growing. Then admit a root behind the plane while
  `LinkTraversalSystem` names it a straddler of that end.

## Recent exits on clients

- **What:** `RecentLinkExits` is written at `RelocateThroughLink`, which a client
  runs only for crossings it predicts, and from the `LinkCrossing` a correction
  restores to its own pawn. Two crossings leave no record. A client's mirror of an
  entity the authority carried out of a one-way end is drawn whole as it steps out.
  And its own pawn, put through by a correction that first arrives once the crossing
  has cleared, since `LinkCrossing` no longer names the link by then: for the metre or
  so left its half is drawn whole and a gun still behind the plane fires from its own side.
  That takes a crossing the client did not predict and every snapshot lost for as long as
  the capsule took to leave the plane.
- **Where:** `engine/include/zone/RecentLinkExits.h`; `RestoreLinkExit`
  (`engine/src/prediction/PawnStateReplay.cpp`). The mirror's relocation
  arrives as a serial change (`ReplicationInterpolation.cpp`), the same gap as
  "Displaced entities on a client". The pawn's is shown by
  `ReplicatedTraversal.ACorrectionThatComesOnceItsCrossingHasClearedDoesNotSayWhichExitItWas`.
- **Trigger:** networked play through a one-way link with a visible traveller.
  Replicate the exit with the zone stood in, which serves both, or record a mirror's when
  its relocation serial changes and its pose crossed an end.

## Where a client guesses that a shot starts

- **What:** a client answers from its own state which side of an opening its pawn's
  muzzle is on (`HeldPointFromOwner`). While it does not run the physics of the zone past
  the opening, or has not built the link's local collision yet, it takes the opening for
  shut and guesses that the shot starts on its own side.
- **Why it is a limit and not left out:** without that zone's bodies a client cannot cast
  into it, so a guess that the shot starts there could not say what the shot strikes. Nor
  does it know whether the authority runs the zone: where that does not either, the
  opening is shut on both and the guess is right.
- **What a player sees:** for those ticks the flash and the impact they are shown at
  once are where the wall behind the opening is, and the authority's cue for the same
  occurrence is not shown again. What the shot strikes is the authority's to say, and
  is right.
- **Where:** `HeldPointFromOwner` (`engine/src/zone/OwnedRay.cpp`). Shown by
  `ReplicatedTraversal.AnOwnerThatDoesNotRunTheFarZoneGuessesThatTheShotStaysOnItsSide` and
  `ReplicatedTraversal.AnOwnerGuessesThatTheShotStaysOnItsSideUntilItHasBuiltTheLinksCollision`.
- **Trigger:** networked play in which a client walks through a link before the zone
  past it is in its Physics set. Keep the zones past the links near a predicted pawn in
  Physics on its machine.

## What a discrete cue at a hit struck

- **What:** a discrete cue at a hit says where it struck and the normal there, and not what it struck, so nothing its
  presentation plays can be put on that entity. A cue of a pulse does say it, and so does one given over a target list, which
  names the target.
- **Why:** the owner's guess of a cue and the authority's entry for it are one occurrence when their targets agree
  (`AbilityCueOccurrence`). With what was struck as the target, a shot the owner guessed would hit one thing and the authority
  had hit another would be shown twice, once at each.
- **Where:** `AbilityPass::GiveCue` (`engine/src/abilities/AbilityPass.cpp`), `AbilityCueEntry`
  (`engine/include/abilities/AbilityCueLog.h`) and its wire.
- **What it takes:** the entry's `Target` is already apart from the `TargetName` that `AbilityCueOccurrence` goes by, but the wire
  sends one entity for both. It has to say whether the entity is only what was struck, a bit of the entry's words. That
  changes the protocol.
- **Trigger:** the first cue of a single shot whose presentation is given its `target`, such as a mark that stays on what it struck.

## A projectile's crossing time when it stops in the tick

- **What:** a projectile's relocation is timed at the fraction of the tick's chord
  where it meets the plane. That is where the drawn pose crosses only when the
  projectile flies the rest of the tick; one that strikes something, or stops
  short of a second aperture, in the same tick is blended to a nearer end, so for
  that frame it can be drawn a little behind the exit plane and clipped. A
  character's crossing uses the blended pose (`FractionReachingExit`).
- **Where:** `ProjectileSystem::CrossLink`, called from the tick's flight in
  `engine/src/projectile/ProjectileSystem.cpp`.
- **Trigger:** a bolt seen to flicker at an exit as it strikes just past it. Then
  time the relocation once the tick's end position is known, from the blend.

## Emitters attached to a straddling entity's far half

- **What:** an emitter attached to a part of an entity that has passed the plane
  while the entity straddles should take its frame from the carried half
  (`docs/plans/spatial-portals/06-replication-and-presentation.md`, section 4.4).
  The straddling table is built in render extraction, after the particle phase.
- **Where:** `StraddlingMeshTable` (`engine/include/render/extract/StraddlingMeshes.h`);
  particle anchoring in `engine/src/particles/`.
- **Trigger:** the first emitter authored on a mover's part that can reach through
  a link, such as a torch carried by a character. Then move the root and group
  steps of the table where the particle phase can read them, and keep mesh
  classification in extraction.

## Links made during play into a zone that is not loaded

- **What:** a link made during play joins two zones already resident. Nothing
  streams a zone in because such a link names it.
- **Where:** `ZoneDemand` reads demand edges from the cooked manifest;
  `ResolvedLinks` already reports such a link as awaiting its zone.
- **Trigger:** the first game that places a link end in a zone that may unload
  while the link stands. Give `ZoneDemand` the links of the world as edges.

## Navigation through links made during play

- **What:** a navigating agent does not route through a link made during play:
  navigation link pairs are emitted at cook from authored links.
- **Where:** `cook/src/assets/cook/WorldLinkNavigation.cpp`.
- **Trigger:** the first agent meant to follow someone through a placed link.

## A level's own gravity strength

- **What:** a World's gravity can be given another strength in code, but no level
  authors one. No level-settings document exists to hold it. A strength changed during
  play is not replicated, saved or rewound: a client predicts and replays its pawn
  under its own World's, and the physics step wakes only the bodies resident when it
  changes, not those a returning zone makes asleep.
- **Where:** `WorldGravity` (`engine/include/world/WorldGravity.h`), which nothing sets;
  `docs/physics/rigid-bodies.md`, "The world's gravity".
- **Trigger:** the first level with its own strength. Author it where level settings
  come to live, refuse one that is not finite there (`WorldGravityOf` only asserts it), and
  set the resource when the level loads. Changing it during play also needs the three
  above.
- **Consumer:** that level; none is planned yet.

## A gravity frame changed in place

- **What:** when a character's gravity turns with no crossing, its view and body turn at once, within a tick. After a
  link that leaves gravity as it was both ease over `camera.righting.seconds`, and one that carries it turns neither.
  Whoever sits in a vehicle whose gravity turns is turned so too. Their first-person view stays, since it leans with the
  vehicle; an orbit camera that follows them turns at once.
- **Where:** `SetGravityAndTurnBody` (`engine/src/world/GravityFrame.cpp`) and `SeatSystem::TakeVehiclesGravity`;
  `PoseLean`, `PresentationLeans` and `ViewRighting` ease what a crossing leaves and would ease this.
- **Trigger:** the first volume, ability or platform that turns a character's or a vehicle's gravity in play. Today only
  the console does, and a return to a start. Sitting down in something that falls another way is no trigger: the view
  jumps to the seat then in any case.
- **Consumer:** that feature.

## Navigation on tilted ground

- **What:** an agent whose up is not the World's is refused every order (`NavAgentFailure::NotAlongWorldUp`), since
  a route lies on the World's floors.
- **Where:** `WhyItMayNotWalk` in `NavAgentSystem.cpp`; what assumes world up behind it is `NavTraversal.cpp`
  and `EngineZoneRules.cpp`'s landing, which stands a hunter along world up.
- **Trigger:** the first agent meant to walk a wall, or to follow a player through a link that carries gravity.
  A frame on an agent's prefab counts.
- **Consumer:** Loss Function's hunters.

## Room to walk, not only to fit

- **What:** `CharacterHasRoomAt` says whether a capsule fits, less `ApertureTolerance::CapsuleRoom` at each end, and
  adds none of the skin the mover needs clear above and below to walk. Rising from a crouch asks for it on top
  (`HasRoomToRise`). Coming out of a link, out of a seat and out of the water onto a ledge do not, so under a
  ceiling less than 4 cm higher than the character each could leave them standing and unable to walk.
- **Where:** `movement/CharacterRoom.cpp`; `LinkTraversal.cpp`, `SwimLocomotion.cpp` and `RoomToStepOut` ask it.
- **Trigger:** a level with a ceiling that close to a character's height at one of those places. Then
  `CharacterRoom` answers "room to walk" itself and the crouch uses it.
- **Consumer:** that level.

## Swimming on a wall

- **What:** someone whose up is not the World's floats along their own up, so in a pool they come out of its
  side. How deep they are is judged by their own feet and head against the World's level surface. The better
  answer is that water wins: they rise to the surface, and keep their gravity for when they climb out. Bodies do the
  same as characters: one is lifted against the way it falls, so a crate that falls to a wall floats away from that wall.
- **Where:** `ImmersionSampling.cpp` and `SwimLocomotion.cpp` for characters, `PhysicsWorld::ApplyBuoyancy` for bodies; the
  surface is `FluidQuery.cpp`'s, along world up.
- **Trigger:** the first level with water that someone standing on a wall can reach.
- **Consumer:** that level.

## A vehicle in the viewport

- **What:** Kyusu shows a `Vehicle` as rows alone. Its wheels are not drawn where its definition puts them,
  nothing can be dragged, and one with no collider, no dynamic body or no definition is only refused in
  the log once it plays.
- **Where:** beside the joint's adapter and its warnings, `editor/level_editor/src/authoring/JointEditorAdapter.cpp`
  and `level/src/document/JointAuthoring.cpp`.
- **Trigger:** the first car somebody other than its author tunes, or the first hour lost to a wheel in the
  wrong place.

## Handles for a joint's points

- **What:** a pulley's second wheel and the two offsets of a distance joint and a pulley are
  set as numbers. Nothing in the view drags them.
- **Where:** `editor/common/src/handles/HandleShapes.h`, whose kinds each hold one number, and
  `JointEditorAdapter`, which would offer a point's handle through `IEditorComponentAdapter::Handles`.
- **Impact:** the rope is drawn and follows the numbers, so a pulley can be placed by eye, but
  slowly.
- **Trigger:** a level with more than a few pulleys. A point is three numbers, so it needs an edit
  of a `Vec3d` beside `ValueHandle`'s of a `float`. The chain tool sets its own tie's points, so it
  did not need this.

## A joint whose end was moved before it was seen

- **What:** a joint works out where its ends were placed when it first sees them. An end in
  another zone that had already moved by then is measured where it is, so its zero is wrong.
- **Where:** `WithKeptPoses` in `engine/src/physics/JointBinding.cpp`;
  `docs/physics/rigid-bodies.md`, "Authored joints".
- **Impact:** none while a joint is in the zone of the end that moves.
- **Trigger:** a level that needs a joint in one zone holding a moving end in another that can be
  loaded first. The authored pose of the end then has to travel with the joint, which needs a cook
  that reads both zones.

## A smooth, bending rope mesh

- **What:** a rope is a chain of capsules, so it bends in steps at each link. Nothing draws one mesh
  that follows the links as a curve.
- **Where:** `docs/editor/level-design.md`, "Chains and ropes". `Span` (`span/Span.h`) was looked at:
  it stretches one mesh along one straight line, so it does not fit.
- **Impact:** a short, thick or tightly bent rope shows its links.
- **Trigger:** a level that shows a rope up close, or a game that needs thin cable. The links then
  serve as the bones of one skinned mesh, or as the points of a drawn curve.

## Grip on a chain

- **What:** a joint's friction brings one hanging thing to rest in seconds and a chain much later. Let go at 30 degrees, ten
  links of 0.5 kg over two metres are asleep after 94 seconds with no grip and 16 at best, with 1 newton metre. With a weight of
  20 kg at the end it is 92 and 51. More grip than that takes longer again.
- **Where:** `MakeJoint` in `engine/src/physics/PhysicsJoints.cpp`; the solver's passes over an island in the backend.
- **Impact:** a chain can be made to settle and not to stop soon. It is the solver that falls short and not the friction: with
  four steps in a tick the same chain stops in 3.4 seconds with 5 newton metres. Four times the velocity passes for joints that
  grip (`mNumVelocityStepsOverride`) gives 9 seconds, and 35 with the weight, for four times the work on all that touches them.
- **Consumer:** the Chain tool, and what hangs in a level.
- **Trigger:** a level in which a chain that was struck has to hang still again within a few seconds.

## Friction of a brush

- **What:** a brush cannot say its friction. All of a cell's brushes are one static body with the default, 0.2.
- **Where:** `docs/physics/rigid-bodies.md`, "Surfaces"; `docs/physics/vehicles.md`, `TyreGrip`.
- **Impact:** a tyre of friction 1.2 grips a brush floor at 0.49 and slides. A floor to drive on needs a box
  `collider` with a friction of its own over a brush that does not collide, or a vehicle with stickier tyres,
  which then grips props too well.
- **Trigger:** the first level of brushes that is driven on. A friction by material, kept for each triangle of the
  cooked collision, is what would suit.

## A carrier on its own clock through a link

- **What:** a carrier with `ActorTimeDilated` is moved by `DilatedCharacterStepSystem` in the fixed logic,
  before `BodyCarrySystem` runs, so a link it crosses there is seen as a relocation and parts the carry.
  The carry hears of crossings only from `LinkTraversalSystem::Physics`, after the step.
- **Where:** `BodyCarrySystem::FollowThroughLinks` and `WhyEnded` in `engine/src/carry/BodyCarrySystem.cpp`;
  `docs/gameplay/carrying.md`, "Through a link".
- **Impact:** a slowed or hastened carrier drops what it carries at a portal. Every other carrier keeps it.
- **Trigger:** a game that carries with a carrier on its own clock near links. The carry then has to follow the
  crossings recorded before its own tick too, once each.
- **Consumer:** time dilation abilities in a level with portals.

## The seam between two zones

- **What:** each zone's collision is a body of its own, so a floor that runs from one zone into the next
  has real edges where they meet, and what slides or rolls across can bump.
- **Where:** `AttachZoneCollision` in `engine/src/physics/ZoneCollision.cpp`;
  `docs/physics/rigid-bodies.md`, "Crossing the level's seams".
- **Impact:** a crate or a wheel crossing a doorway between zones. Characters step over it.
- **Trigger:** a vehicle or a pushed body that is felt to catch at a zone border.

## A capsule body driven into a wall

- **What:** a dynamic capsule whose speed is set again every tick, at 4 m/s or more into a wall, can pass
  through it: the level is a shell, and a tumbling capsule's end can get its middle behind the face.
  Thrown capsules, and spheres and boxes driven the same way, did not pass in the same test.
- **Where:** the backend's capsule against mesh; `PhysicsWorld::SetLinearVelocity`.
- **Impact:** none known. Characters are not such bodies, and nothing in the engine drives one so.
- **Trigger:** a game that does. Drive it with a force, or a pose drive with a force limit.

## One owner for pointer capture across windows

- **What:** two things put a window into relative mouse mode. `Engine::ApplyPointerCapture`
  does it for the primary window, from the game's request, focus, the pause state and the
  debug overlay. Kyusu does it itself, for whichever window a viewport being flown is in.
  Neither knows of the other.
- **Where:** `Engine::ApplyPointerCapture` (`engine/src/app/Engine.cpp`); `SetRelativeMouseMode`
  (`editor/common/src/input/SdlEventTranslation.cpp`), called from the workspaces' viewport
  navigation.
- **Impact:** none today. Kyusu never asks the engine for capture, and it ends live navigation
  when the console opens (`KyusuApp::EndMainWindowInputWhenOverlayOpens`). A host that used
  both on its primary window would have them undo each other.
- **Trigger:** the next change to Kyusu viewport pointer capture or to
  `Engine::ApplyPointerCapture`. One owner needs a capture request per window, with the
  overlay's claim applied to the primary one.
- **Consumer:** Kyusu's viewport navigation.

## An options page taller than the window

- **What:** the options page grows with the rows of the tab being shown and does not scroll. The engine's fullest tab
  offers two, and a game adds one to it for every bus with a `sliderLabel`.
- **Where:** `#panel` and `#settings` in `engine/assets/ui/pause.rcss`.
- **Impact:** by estimate, a tab of about ten rows would run off a 720-pixel-high window. Not seen or measured.
- **Trigger:** a game with a section of ten rows or more, or one supported at a window shorter than that.
- **Why not now:** the row chosen by keyboard or controller must be scrolled into view, which has to be seen in a window.
- **Consumer:** Loss Function's options page.

## Back from a section to the list it was picked from

- **What:** an options document that lists its sections and opens each in the list's place leaves the options menu on
  Back, not to its list. A pause-menu entry per section goes back one step at a time today
  (`docs/gameplay/options.md`).
- **Where:** `PauseMenu::Back`, which pops a page whatever its document is showing.
- **Trigger:** the first game to ship such a document. It has to be able to say Back is its own, since a document with
  tabs wants Back to leave.
- **Consumer:** that game's options menu.

## Data assets are parsed when a game loads them

- **What:** a `.sdata` ships as the JSON it was authored in. The game parses it, composes it over what it extends and
  checks it against its schema each time it loads one. The cook could do that once and publish the result.
- **Where:** `StageDataDefinition` (`engine/include/assets/data/DataDefinitionStaging.h`), and `ListContent`
  (`cook/src/assets/cook/ContentManifestCook.cpp`), which lists the authored file as it is.
- **Why not now:** a compiled form is a new cooked format for every data type, and a mod's `"extends": "super"` (P13)
  still has to compose when the game runs, so its shape waits for that ticket.
- **Trigger:** cold data parse and compile takes over 50 ms on a real game.
- **Consumer:** that game's start and its zone loads.

## Two worlds of one name in different folders

- **What:** a world is cooked to `asset://worlds/<name>.swmap`, by its file's name alone, so `north/hall.sworld` and
  `south/hall.sworld` in one project are cooked to the same file and the later cook replaces the earlier.
- **Where:** `CookWorld` (`level/src/cook/WorldCook.cpp`), which takes the stem of the world's file.
- **Impact:** the game loads whichever was cooked last. A mod's world of a name the game also uses replaces the
  game's, which may be meant.
- **Fix:** name a cooked world by its path in the project, as a scene is. `CookedAssetOf` already takes a name with
  folders in it. The world a game asks for by name then changes, so P14 decides it with the mount rules.
- **Trigger:** P14 of `docs/plans/deployment-packaging.md`, or a project with two worlds of one name.
- **Consumer:** mods that add a world.

## The acoustic bake on more than one thread

- **What:** a cook bakes acoustics on one thread. `BakeAcousticZone` takes a `JobSystem` and gives the same bytes with
  one, but no step of the document cook has any to give.
- **Where:** `BakeAcoustics` (`level/src/cook/AcousticCookInput.cpp`), and who runs a cook.
- **Trigger:** a level whose acoustic bake takes over 10 s in an optimised build, or another cook step that wants
  workers. A hall with 400 placed crates takes 4.4 s.
- **Consumer:** every bake step of the document cook.

## Acoustics of a world's own scene

- **What:** what a world places outside every zone has no acoustics, and is no
  wall to the zones around it.
- **Where:** `CollectWorldCookInput` (`WorldCook.cpp`), which leaves the step out
  of a world scene's cook, and `AcousticZones`, which is keyed by zone.
- **Trigger:** a world that puts walls in its own scene. Either its solids join
  each zone's halo, or `AcousticZones` holds one more.

## Stopping a cook in the middle of a zone's acoustics

- **What:** the bake is one call on one thread and does not look at whether the
  cook was cancelled, so a cancel waits for the zone it is in.
- **Where:** `BakeAcousticZone` (`assets/cook/AcousticBake.h`), which already
  takes a `JobSystem`, and `DocumentAcousticCook.cpp`, which gives it none.
- **Impact:** up to 9 seconds on the template's levels in a Debug build.
- **Trigger:** a level whose acoustics take long enough to be waited on in a
  Release build.

## Thresholds relative to another attribute or held by one entity

- **What:** an attribute's thresholds are fixed numbers in its declaration, the same for every entity that holds it.
  Nothing announces "Health fell below a quarter of MaxHealth", and an entity cannot watch a level of its own.
- **Where:** `AttributeRegistry::SetThresholds`, `SettleAttributes` (`engine/src/effects/AttributeSettle.cpp`).
- **Trigger:** the first content that must answer a ratio or a per-entity level rather than read it. A HUD's
  critical level is a read and does not need this.
- **Consumer:** that game's low-health answers, such as a heartbeat or a boss's second stage.

## A render-mesh-only cook writes cells without lightmap coordinates

- **What:** a cook profile that targets only render meshes keeps the lightmap of an earlier cook, but
  lays out no charts, so the cells it writes, and the decals cut from them, have no lightmap
  coordinates and do not read it.
- **Where:** `BakesLightmap` (`cook/DocumentCookSnapshot.h`), which `CollectDocumentCookInput`
  asks before it charts the brushes.
- **Impact:** a level cooked that way shows without its baked light until it is cooked in full.
- **Trigger:** the first cook profile, built in or a project's own, that targets render meshes without
  the lightmap.
- **Consumer:** that profile's user: a designer who recooks geometry and keeps the light.

## Marks on skinned characters

- **What:** a mark that strikes a character is dropped. Its geometry would have to be posed with the skin: clipped out of the
  mesh at rest, at the place on it that the pose brought under the point, with the joints of the vertices it was cut between.
  "Struck the character" is judged by the box around the posed mesh, so a mark on a shield held against the chest is
  dropped with it.
- **Where:** `FindMeshesOfTarget` and `IsInsideSkinnedMesh` (`engine/src/render/decal_marks/MarkReceivers.cpp`). `MeshTriangles` keeps no joints.
- **Consumer:** blood or damage on a body.
- **Trigger:** the first game that wants it.

## Exact marks, on other machines, on spinning or very fast things

- **What:** a mark crosses the network as the point struck in the world, and another machine puts it on the nearest point of its own
  copy of the target that faces the same way. That copy stands where the last snapshots put it, so on something that spins, or
  moves metres between two of them, the mark may be on another face than the shooter's, or be left out when it is more
  than a metre off. Sending the hit relative to the target would make it exact.
- **Where:** `DecalMarkOperations::Place` (`engine/src/render/decal_marks/DecalMarkVerbs.cpp`), and `Point` and `Normal` of the
  cue's occurrence; the nearest point is found in `MarkReceivers.cpp`.
- **Consumer:** a multiplayer game where players shoot at such things.
- **Trigger:** the first such game.

## Marks that survive their zone unloading, or a save

- **What:** a mark goes when what it lies on is destroyed, so a room that streams out and in again is clean, and so is a loaded save.
- **Where:** `DecalMarks::RemoveMarksPastTheirTime` (`engine/src/render/decal_marks/DecalMarks.cpp`). What would be kept is
  `DecalMarkPlace` and the asset, with the target's persistent id: the geometry is cut again from those.
- **Consumer:** a game where returning to a room should show what happened there.
- **Trigger:** the first such game.

## Placed decals of a prop hidden while the game runs

- **What:** a placed decal on a mesh cooks to a mesh entity of its own, the mesh's child, with its own
  visibility. Hiding the mesh leaves the decal drawn.
- **Where:** `EmitDecals` (`cook/DecalCook.cpp`); `docs/renderer/decals.md`, "Placed decals".
- **Trigger:** the first game that hides a mesh while it runs that wears a placed decal.
- **Consumer:** that game's props, such as a pickup or a breakable with a label.

## Placed decals that reach into the next zone

- **What:** each zone's cook cuts its decals from its own surfaces. A box that crosses a zone's border
  takes nothing on the other side, and a mesh on several zones' borders gets its own zone's decals only.
- **Where:** `CollectDecals` (`cook/DecalCookInput.cpp`), which sees one zone's document.
- **Trigger:** the first level that wants one picture across a border between two zones.
- **Consumer:** designers of worlds split into zones.

## Joining zones' acoustics off the owner thread

- **What:** a zone that attaches is joined to its neighbours at once, on the
  owner thread, which takes about 2 ms for a dock 16 m square or larger and a
  tenth of that for a doorway.
- **Where:** `AcousticZones::Put` (`spatial/acoustic/ZoneAcoustics.h`) and
  `JoinAcrossDock`, which tests at most `kMaxDockSamples` places of each dock.
- **Fix:** the zone cook knows both sides of a dock and could save the joins, or
  the load could make them on a worker from the zones there then.
- **Trigger:** a level whose zone attach is measured to take more than 2 ms for
  its docks.
- **Consumer:** zone streaming in worlds with wide open borders.

## Walking again for a door far away

- **What:** `AcousticZones::BlockingVersion` is one number for the whole world, so a door
  that opens where a listener cannot hear it still has that listener's walk made again.
- **Where:** `AcousticWalk::KnowsEveryOpening` (`engine/src/spatial/acoustic/AcousticWalk.cpp`).
- **Fix:** walk again only for a rectangle within reach of the walk. Two walks are kept: the
  player's, about 0.02 ms in nine furnished rooms and 3 ms at the most, and that of the last sound
  characters heard. Characters keep none of their own.
- **Trigger:** more than one walk kept for the length of a room or longer, or a level whose doors
  are measured to have the player's made again on most frames.
- **Consumer:** several players' ears on one machine.

## Doors in Kyusu's Listen From Here

- **What:** Listen From Here takes every doorway to be clear, also one with a shut
  door that has a `SoundBlocker`.
- **Where:** `PublishedAcoustics` (`editor/level_editor/src/project/PublishedAcoustics.h`)
  holds the `AcousticZones` it asks. The editor has no physics bodies for what is placed,
  and `MeasureBlockers` finds blockers through `PhysicsQueries`.
- **Fix:** give the placed blockers bodies in a `PhysicsWorld` of the view's own, and run
  `SoundBlockerSystem::Update` over them when one is edited.
- **Trigger:** stage 17 of `docs/plans/audio.md`, which has this view answer for authored
  materials and volumes too, and decides how it follows edits.
- **Consumer:** designers who place doors.

## Listening across a world's zones in Kyusu

- **What:** Listen From Here asks the open zone's acoustics only. For a sound
  outside that zone's bounds it says that it cannot say, and one in a zone that overlaps
  them is shown without that zone's own walls.
- **Where:** `PublishedAcoustics` (`editor/level_editor/src/project/PublishedAcoustics.h`),
  which reads one scene. `AcousticZones::Put` joins zones when it is given their docks.
- **Fix:** read the cooked world once, put every zone it names with the docks
  `WorldPartitionIndex` gives, and name the open zone by its own id.
- **Trigger:** the cooked world file (`.swmap`) reaching main, which changes how a
  world names its scenes. Give it the links between zones then too (`LinksWithinFocus` finds those within one).
- **Consumer:** designers of worlds split into zones.

## Walking behind a world link with a doorway at its exit

- **What:** a listener who crosses the middle behind a free-standing aperture hears a sound past a doorway 0.3 m from
  the far aperture jump by up to 9 dB, and its highs by 17. From 2 m on it is 0.3 dB or less.
- **Where:** `LeastRound` (`engine/src/spatial/acoustic/WayCrossing.cpp`). The shortest way round goes from one edge to
  the other there, and the doorway's turn is counted from it.
- **Fix:** keep a place on each side for the next opening to be turned from, in place of one.
- **Trigger:** a level with a free-standing link and a doorway within a metre of its exit.
- **Consumer:** sound through links.

## A door in front of a world link

- **What:** a `SoundBlocker` right in front of a world link's aperture does not muffle what comes through the link. One in
  a doorway or at the mouth of a niche that the aperture lies behind does, since the acoustic bake has an opening there.
- **Where:** `SoundBlockerSystem` (`engine/src/spatial/acoustic/SoundBlockerSystem.cpp`) passes over an `AcousticWay`
  that has a `Mapping`. A link has a front at each end, and `BlockedRectangle` holds one place and one loss.
- **Trigger:** the first level that shuts a door or draws a curtain against a link. First settle how a link is shut
  ("Opening and closing a world link at run time"): one that its gate closes is not active, and then lets no sound
  through as it is. A curtain is left, which takes a loss for each end, added up.
- **Consumer:** levels that shut a portal off.

## Hearing a sound definition that no object plays

- **What:** Hear Selected plays the sounds of selected objects. A sound definition open in the
  data editor, or picked in the Shelf, cannot be heard without placing an object that plays it.
- **Where:** `SoundAudition` (`editor/level_editor/src/hearing/`) needs a definition and a place,
  not a level. `SoundAudition` is in the level editor, which the data editor may not include.
- **Fix:** move `SoundAudition` to `editor/common`, and give the data editor a play action for
  a definition, heard from beside it with nothing in the way.
- **Trigger:** the first game authoring its own sound definitions in Kyusu.
- **Consumer:** Loss Function's weapon and footstep sounds.

## Ringing of a room the listener is not in

- **What:** sounds ring in the listener's room only. A rifle fired in a hangar, heard from the
  open ground outside it, has no ringing, and starts to ring as the listener steps in.
- **Where:** `SoundPlayer::Update` (`engine/src/audio/SoundPlayer.cpp`) measures one room, and
  `RoomEffect` (`engine/src/audio/mix/RoomEffect.h`) is one.
- **Fix:** measure the room of the loudest sound that comes from another one, and give the mixer
  a second `RoomEffect` for it, heard from the opening the sound comes by. How two rooms share
  many sounds is undecided until somebody has listened to one.
- **Trigger:** somebody hears a shot from outside a hall and misses its ringing.
- **Consumer:** Loss Function's open areas with halls beside them.

## A decal or cut-out material from a second content root

- **What:** a cook reads materials from the content root it cooks and from the engine's. A project may have more roots;
  a material of another one is not found, so its decals are left out and its cut-out faces block light as if solid.
  Meshes are read as the registry knows them and do not have this fault.
- **Where:** `CookSourceFiles::FileOf` (`level/src/cook/CookSourceFiles.cpp`). Reading materials
  through their asset records too would remove it and the `SourceRoots` member.
- **Why not now:** `FindMaterial` also serves cooks that have no registry; what those should read is a decision of its own.
- **Trigger:** a project with a second content root that holds a decal or cut-out material, or the next change to how a
  cook finds materials.

## Baked light on a mesh stretched unevenly

- **What:** the light bake turns a placed mesh's normals with the placement's matrix, which is wrong when its scale
  differs from axis to axis: the baked light then falls as if the surface leaned another way.
- **Where:** `GatherChartTriangles` (`level/src/cook/DocumentLightmapBake.cpp`), placements only.
- **Why not now:** it changes the baked light of levels that already place such meshes, so it wants pictures of its own.
- **Trigger:** a stretched mesh with a lightmap UV set looking wrong once baked, or the next change to the placement bake.

## Deleting an object while one of its values is being dragged

- **What:** pressing Delete with the mouse still down on a handle deletes the object with the value half dragged, so
  undoing the delete brings it back with that value and no step for it. Any command run over an open preview does this.
- **Where:** `CommandStack::Execute` (`editor/common/src/commands/CommandStack.cpp`) leaves a pending edit open, as its
  header says, and `ValueHandles` lets keys through mid-drag so that undo and save still work.
- **Why not now:** the brush, face carve and bridge tools share that contract, and which of them rely on running a
  command under their own preview has to be found first.
- **Trigger:** the next change to the pending-edit contract, or anybody meeting it.
- **Consumer:** every handle and tool that previews.

## Layer changes that can still jump

- **What:** found by reading, not reproduced. A layer that inertializes to nothing stops at once; one that crossfades
  to nothing fades to the bind pose and then drops out. An additive layer changing content takes the new content's
  first frame as its reference at once. A crossfade begun during a crossfade starts from the later content alone, not
  from the mix that was showing. Inertializing carries no difference in joint scale.
- **Where:** `StartLayerBlend`, `PoseLayer`, `SampleLayerReference` and `AnimInertializeJoint`
  (`engine/src/anim/AnimPoseEvaluation.cpp`).
- **Fix:** a test for each that fails first. Going to nothing should fade the layer's weight; the mix showing when a
  crossfade is interrupted is what `StartInertialization` already samples.
- **Trigger:** a rig seen to jump as a layer ends or is interrupted, or the next change to how layers blend.
- **Consumer:** limbs (`docs/gameplay/anatomy.md`, "Limbs"), which are posed on top of the blended layers. A foot, a hand
  and a head at its goal hide such a jump in the limb, and the rest of the body still shows it.

## The authored level's types are still named for the editor

- **What:** `EditorDocument`, `EditorScene` and `EditorSceneSerializers` are the authored model of a level, in a library
  that includes nothing of the editor. Their names say otherwise.
- **Where:** `level/src/document/`.
- **Why not now:** the names are used about 2,000 times in some 390 files. Renaming them with the move would hide what
  moved, and would collide with every open branch that touches a level.
- **Fix:** a rename and nothing else, in a change of its own. `LevelDocument` and `AuthoredScene` are free.
- **Trigger:** P12 of `docs/plans/deployment-packaging.md`, whose tool uses these types with no editor beside it.
- **Consumer:** that tool.

## Chunked zstd for streamed blobs

- **What:** a package stores each asset as one zstd frame, so reading any of it decompresses all of it. A sound or a
  texture streamed in parts needs frames that can be read apart, with an index of where each begins.
- **Where:** `PackageCodec` (`engine/include/assets/package/PackageFormat.h`) keeps the value 2 for it. The reader refuses
  that value today; `WritePackage` (`cook/src/assets/package/PackageWriter.cpp`) is what would choose it.
- **Why not now:** the size of a chunk and who asks for a part depend on what streams, and everything the engine
  loads today is read whole through `IAssetContent::Read`.
- **Trigger:** streamed audio, or streaming of texture mips.
- **Consumer:** that streaming.

## A hunting squad spreads unevenly between hallways

- **What:** eight soldiers who lose the player in Loss Function's hunt arena search every hallway, but now and then
  three take one and one another. The `loss_function_hunt_fan` test wants two to four in each and fails about 8 runs in
  40 from its own start, always split east 3, hub 3, north 1, west 2; from varied starts, about 2 in 100.
- **Where:** `assets/data/combat/search_place.sdata` in Loss Function, whose `crowding` criterion spreads them, and
  `tests/HuntSmoke.cpp` there (its `fan` scenario). A heavier weight and a longer reach for visited places were tried and changed nothing.
- **Trigger:** playback (ticket 6.8 of `docs/plans/enemy-behaviour.md`), which shows the places each soldier of a real
  hunt weighed when it chose. Settle there whether the search or the test's bound is wrong. The situation lab does not
  say: it takes a place as found or not, and the spread is decided by what each place was worth.
- **Consumer:** the test, which until then may be run again when it fails with that split.

## An item's grant shows its settings as a plain list

- **What:** an ability's grant and a tactic's use show what the asset they name declares, each setting by its label and
  unit. An item's grant does not: the ability is the property's `value`, outside the record that holds the list.
- **Where:** `grant` in `engine/src/inventory/ItemDefinitionData.cpp`; `DataReferenceConstraints::ParametersOf` is a
  path down from the record holding the list, read by `DeclaringAsset` in `editor/common/src/data/ParameterRows.cpp`.
- **Trigger:** the first item whose grant gives an ability a setting. Let the path start at an outer record, or move
  the reference into the grant.
- **Consumer:** that item, edited in Kyusu's Data workspace.

## A package that changes or removes part of another

- **What:** a mounted root can add assets and replace earlier ones. It cannot say that an asset of an earlier root is
  gone, and there is no package that holds only what changed between two builds.
- **Where:** `MountContentRoot` (`engine/src/assets/runtime/ContentMount.cpp`) and the table of a package
  (`engine/include/assets/package/PackageFormat.h`), which would list what is gone.
- **Why not now:** stores send only the parts of a file that changed, and a volume that comes out the same is not
  rewritten, so a second way to patch would have no one to use it. What a removed asset means to the assets that still name it is
  not decided.
- **Trigger:** a way of shipping builds that sends whole files, or a mod that must remove a base asset that is not a
  data asset.
- **Consumer:** that channel's packaging, or the mod loader (P13 of `docs/plans/deployment-packaging.md`).

## Packages for a language or for optional content

- **What:** a package group is chosen by the kinds of asset in it. A language's voices or a high-resolution set are of
  the same kinds as the rest, so they cannot be a group of their own.
- **Where:** `PackageGroup` (`cook/include/assets/package/PackageGroups.h`) and `packageGroups` in the project file.
- **Why not now:** what tells such an asset apart, a folder, a tag or a language on the asset, depends on how localised
  content is authored, and none is.
- **Trigger:** the first localised text or sound, or the first content a player may choose not to install.
- **Consumer:** that content's packages.

## A peer's commands for the body it had, applied to a new one

- **What:** `PeerCommandRuntime::Feed` gives the aim of a peer's command to every entity that peer owns. A command
  names no body, so a peer given a new body while connected (released and requested again) has the commands it took
  for the old one, and the last of them repeated while it sends none, turn the new body until it sends commands of its
  own. A record taken for another body may name the same relocation serial, so the serial cannot tell them apart.
- **Where:** `PeerCommandRuntime::Feed` (`engine/src/net/PeerCommandRuntime.cpp`) and `NetPeerCommandBuffer`, which
  repeats the last record when starved.
- **Impact:** none at a peer's first spawn: it sends no commands before it has a body. On a second body, the
  authority's facing of it lasts until stale commands arrive; the owner takes whichever aim the introduction it first
  applies carries (`docs/plans/networking.md`, section 6.3), so it can start facing the way its old body last looked.
- **Trigger:** the first game that gives a connected peer a second body. Then let the authority take a peer's aim for a
  body only once the peer has acknowledged a snapshot that introduced it (`ReplicationPeerState::Knows`), and stop
  repeating a record across a change of body.

## Owner-local runs inside a replicated list

- **What:** an introduction to an entity's owner shows it the owner-local runs of the component's head
  (`ReplicationShownFields`), not those of a list's elements, so an owner-local field in a list starts on the owner
  from what its prefab or level file gave it.
- **Where:** `ReplicationShownFields` (`engine/src/net/ReplicationCodec.cpp`) and the two decodes that stage
  defaults in `ReplicationApplySnapshot` (`engine/src/net/ReplicationSnapshot.cpp`).
- **Trigger:** the first list with an owner-local field; none has one. Show its element runs in the introduction and
  keep the owner's own elements where it holds the component, as the head's are kept.

## A limb's goal the owner let go of too soon

- **What:** found by reading, not reproduced. A snapshot carries only the fields of `LimbGoals` that changed on the authority. An
  owner whose predicted ability ends before the authority's lets its goal go, and as that goal never changes on the authority it is
  not sent again: the head or hand stays with the clip on that one screen until the goal ends, and moving it does not bring it back.
  With two goals the other can be left behind instead: it stays on that screen after the authority ended it. A change to another
  goal can also overwrite a guess for the few ticks until the authority has taken it.
- **Where:** `LimbGoals` (`engine/include/anim/LimbGoals.h`), its wire, and the decode over the client's own component in
  `engine/src/net/ReplicationSnapshot.cpp`.
- **Why not now:** any component a client predicts in place has the same gap, so the answer belongs to replication: decode over
  what the authority last sent, not over what the client made of it.
- **Trigger:** the first ability that looks or reaches, is predicted, and can end early on its owner; or another predicted component
  found with the gap.
- **Consumer:** Loss Function's first networked character with limbs.

## A rig reached for by a socket stays posed

- **What:** `anim.look` and `anim.reach` at a socket mark the target `AnimSimulatedPoseConsumer`, so that a machine that draws nothing
  poses it. Nothing takes the mark off, so a door whose handle was used once costs its pose every tick until it is gone.
- **Where:** `LimbGoalOperations::Hold` (`engine/src/anatomy/LimbGoalVerbs.cpp`).
- **Why not now:** other systems put the same mark on for good, and it does not say who asked, so taking it off could stop theirs. It
  needs a count of who reads a pose.
- **Trigger:** a server's animation cost growing with the props that were used, or the next temporary reader of a pose.
- **Consumer:** hands on doors and levers.

## A view model drawn apart from the world

- **What:** a view model (`docs/gameplay/view-models.md`) is drawn with the world's other meshes, at the camera's field
  of view, so a wall the holder stands against cuts through it, and its size on screen follows the player's field of
  view setting.
- **Where:** the render pipeline's mesh passes; the pass would take its entity from `ViewModelShown`
  (`engine/include/view_model/ViewModelSystem.h`), never from a game's tag.
- **Trigger:** the first game that holds a weapon close enough for a wall to reach it, or lets the player change the
  field of view. Then add a pass that draws the shown entity after the world's depth is cleared, with its own field
  of view.

## A client's own player on moving ground

- **What:** a correction puts a client's pawn where the host had it and re-runs its unanswered ticks over ground that stands still
  where the client shows it, some ticks behind the host. The pawn is then off its place by that delay times the speed: afloat or
  sunk on a lift, and along the way on a tram, past the edge of a small or fast one.
  Each replayed tick needs the ground where this client had it on that tick, and the restored pawn needs its place on the ground
  as the host had it.
- **Where:** `engine/src/prediction/PawnStateReplay.cpp`, with a history kept as `HeldMotionHistory` keeps what holds a pawn.
- **Trigger:** now. It is ticket 4b of `docs/plans/splines.md`, a PR of its own as it changes prediction and physics.
- **Consumer:** `SplineFollower`, and crates and motor lifts a client follows.

## A main loop that yields to a browser

- **What:** `RunGameHost` runs a game until it ends and then returns. A browser calls a page once for each
  frame and stops one that does not return.
- **Where:** `RunGameHost` in `engine/src/app/GameHost.cpp`, and the loop in `FrameDriver::Run`.
- **Impact:** none on a desktop or a server. A web build could not run.
- **Trigger:** the web target. Split `Engine::Run` into what comes before the loop, one frame, and what comes
  after, and have the host hand the frame to the browser.
