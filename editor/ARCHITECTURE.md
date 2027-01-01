# Sencha Editor Family: Architecture Map

A current-state map of how the editor tooling is laid out, so a change can start
from "where does this live" instead of a file hunt. For the original design
intent see `docs/SenchaEditor.md` (the pre-implementation spec; it predates the
code and has drifted, so where they differ the code is the source of truth).

## Big picture

The editor is one application, Kyusu, over one shared shell library; each kind
of editing it offers is a workspace library. The level it edits is a library of its
own, outside `editor/`:

| Tree | Target | What it is |
| --- | --- | --- |
| `level/` | `sencha_level` (static lib) | The authored level and its cook ("The authored level is a library", below). |
| `editor/common/` | `editor_common` (static lib) | What every workspace shares: the shell (rail, stations, cards, explorers, prompts, palette, presented through Shoji), the theme, actions, properties, generic input, commands/selection/tools/interaction abstractions, offscreen targets shown as host images, and the project layer (argv resolution, content mounting, process spawning). |
| `editor/level_editor/` | `level_authoring` + `level_editor` (static libs) | The level editor. Split in two: the authoring library (commands and tools over the authored level, mesh edit, workspace, edit modes, viewport math) is GUI- and Vulkan-free and is what the headless test targets link; the `level_editor` library is what needs a GPU and a window over it (composition root, the views and dialog surfaces, render passes, SDL and window plumbing). Everything below is about its internals. |
| `editor/kyusu/` | `kyusu` | The Kyusu executable and composition root: `KyusuApp`, the `ProjectSession`, and the table of workspace kinds. The only tree that sees every workspace. |
| `editor/kyusu_batch/` | `kyusu_batch` | The editor's operations without a window: opens a level, or a world at its start zone or a named one, runs a script of operations from a file or stdin, and answers each with one line of JSON (`docs/plans/level-spatial-model.md`); a script proposes changes by writing a draft as a proposal file. `--reference` prints every operation as markdown (`OperationReference`), which is the agent skill's `reference.md`. A world is opened with its user state ignored, so no one's view is read or written. Links `level_authoring` only. |
| `editor/kyusu_client/` | `kyusu_client` | A running Kyusu's operations from a shell: connects to the operation socket (`editor.operations.socket`), sends one operation or each line of stdin, prints each answer as one line of JSON, or with `--events` prints what the editor reports. Links `editor_common` only. |
| `editor/data_editor/` | `data_editor` (static lib) | The Data workspace: schema-laid sheets over typed `.sdata` documents. |
| `editor/animation_editor/` | `animation_authoring` + `animation_editor` (static libs) | The Animation workspace: rig, selector and clip-event authoring over a live skinned preview and a scenario lab. |
| `editor/ability_editor/` | `ability_authoring` + `ability_editor` (static libs) | The Abilities workspace (the Ability Workbench, `docs/editor/ability-workbench.md`): `ability.definition` documents edited as elements selected by key, checked against the project's names as they change. The authoring library (element model, edits, checks, recipes, `AbilityWorkbench`) is GUI-free; the workspace library holds `AbilityWorkspace` alone. |
| `editor/logic_editor/` | `logic_editor` (static lib) | The logic graph workspace, Kairo to designers (`docs/editor/kairo-workspace.md`): `logic.graph` documents as a map of states and of the steps in each, and what a graph adds to its sheet, which the Data workspace shows too. |
| `editor/particle_editor/` | `particle_authoring` + `particle_editor` (static libs) | The particle workspace, Hoshi to designers (`docs/editor/particle-workspace.md`): `particle.effect` documents whose emitters are edited on the card, whose curves over life are dragged as keys, and which the real particle runtime plays in a preview of its own, on its own fixed clock and cache. The authoring library (`ParticleEffectWorkbench`, `ParticleEmitterEdits`, `ParticleLifeCurves`, `ParticlePreviewSession`, `ParticlePreviewControls`, `ParticlePreviewMarks`, `ParticleExplorers`, `ParticleSubtypeAuthoring`) is GUI-free; the workspace library holds `ParticleWorkspace` and `ParticlePreviewRenderFeature`. |
| `editor/material_editor/` | `material_editor` (static lib) | The Materials workspace: browse, edit and save `.smat` with a live MeshForwardPass preview. |
| `editor/project_browser/` | `project_browser` (static lib) | The Project workspace: recent projects, create project, project settings. Opening a project starts Kyusu again on it and ends the choosing process. Kyusu opens on it when started without a project. |
| `editor/ui_preview/` | `ui_preview_authoring` + `ui_preview` (static libs) | The UI Preview workspace: renders an `.rml` document through the engine's own UI pass into a host image that fills the content (`ContentPicture`), at a chosen resolution, display scale and zoom, and re-cooks and rebuilds it on save. Interact hands the document the pointer; Inspect picks elements, which the card describes. With nothing picked the card is the surface and the bindings the model misses, and the details are the preview model, saved as the sidecar, a document of the journal like any other. The library, the element tree and the vocabulary are explorers, the layer's diagnostics and unresolved bindings are problems, and raised actions are notices. The authoring library (`DocumentLibrary`, `UiPreviewModel` and its `.preview.json` sidecar, `UiPreviewSession`, `BindingMisses`, `PreviewFraming`, `PreviewReports`, `ElementOutline`, `LibraryOutline`, `VocabularyOutline`, `ElementProperties`, `SurfaceProperties`, `PreviewModelProperties`, `BindingMissProperties`) is GUI-free; the workspace library holds `UiPreviewWorkspace` alone. |

Product names (Kyusu) exist only on executables and
window titles; internal types stay mechanically named.

Kyusu is a `Game` running inside the runtime `Engine`. It does not embed or
wrap the engine; it shares the engine's windows, Vulkan context, console, and
logging, and extends the engine by adding render features and frame systems.
The engine never depends on editor code (one-way dependency).

## Kyusu and its workspaces

Kyusu (`editor/kyusu/`, `KyusuApp`) is the one `Game`. It owns the
`ProjectSession`, each window's `ShellWindow`, the `ThemeSheet`, the
`EditorOperations` exposed on the console (a workspace registers its
operations while it lives), and a
`WorkspaceHost` (`common/src/workspaces/`) built from the kinds table in
`kyusu/src/app/WorkspaceKinds.cpp`. A workspace (`IWorkspace`) is built when
first opened and destroyed when closed. Each window's `ShellWindow`
(`common/src/shell/`, authored UI, `editor/ui/shell.rml`) is its rail: the
hatch listing every action in play, a tab per asset open in the editors placed
in the window (`shell/AssetTabs`: choosing one shows its editor and the asset;
an editor with nothing open is a tab of its own; "+" opens another editor), the
problems lamp, the transport and the window keys, all fed by the active
workspace's facets (`workspaces/facets/`, one header per facet) and actions. It also presents the
command palette (Ctrl+K) and the prompt queue's front question; every window
shows the same question, so it is answered wherever the person is. Under the
shell is the window's content surface (`WorkspaceWindow::Content`, drawn in
`kContentUiLayer` by a `UiRenderFeature` ordered before the shell's): the
active workspace shows its content there full bleed over the rect the shell
hands it (`IWorkspace::SetContentRect`: the window below the rail), and is told how
much of that the selection's card leaves clear (`SetClearRect`). The Level
draws its views as host images (`LevelViewSurface`), laid out by
`ViewportArrangement`; Materials, Animation and UI Preview show one
`presenters/ContentPicture` each (`docs/editor/interaction-grammar.md`). Every
surface a workspace or the shell shows is an authored document under
`editor/ui/`; nothing in `editor/` draws with ImGui, and the only ImGui in a
Kyusu window is the engine's diagnostics overlay (the console, on the backquote
key). The theme (`editor.ui.theme`, `theme.use.*`) is colours only:
`ThemeSheet` loads `editor/themes/<name>.json` into the palette and publishes
it as the stylesheet every document imports (`ui/AuthoredThemeStyleSheet`),
and `editor.ui.scale` sizes every document. The views meet at a divider the
person drags (`ViewDividerDrag`, kept in the `editor.view.divider_x/_y`
cvars); the shell's transitions follow `editor.ui.motion`.
Opening, closing and switching are requests applied at the frame boundary by
the one `WorkspaceTickSystem`, since a workspace adds and removes render
features as it comes and goes; each open workspace is ticked there too.

Data documents live once per process in the session's `DataDocumentStore`;
each workspace shows them through a `DataDocumentSet` view (its open documents
and active document), so the Data and Animation workspaces showing one file
edit one document, and the store closes it when its last view lets go. Both
present them through one `data/DataDocumentSheet`: the subtype registry, the
fields, the subtype's update, captured writes, event claims and previews, the
file path, the dial entries, and closing after asking.

Documents share one journal, the session's `DocumentSourceSet`: every
workspace's documents are sources in it (the level's is `LevelDocumentSource`,
one document for the whole world since a command may span zones). A file a
session holds and edits in place -- UI Preview's preview model, the animation
scenario -- is a `documents/SnapshotDocument`, journaled as snapshots of the
text it is saved as. Undo retakes
the newest step wherever it is and brings the owning workspace forward first;
a workspace's own staged edit, such as the level's live preview, is undone by
itself before that. A workspace with changed documents asks Save, Discard or
Keep editing before it closes, the exit prompt does the same for all of them,
and a source destroyed with changes is a debug assertion: whoever drops them
does so deliberately. Cook and Play save every document first and stop on a
conflict or a failure. Saving a document whose file changed on disk since it
was read is a conflict the author settles, never an overwrite.

A workspace is placed in a window. The main window is the engine's primary
presentation; `workspace.detach` (or a tab dragged down out of the rail)
opens another through `OpenPresentationWindow` with its own shell and the same
two `UiRenderFeature`s (content, then shell) scoped to that presentation, and
`IWorkspace::MoveTo` rebinds the workspace to the new `WorkspaceWindow`. UI
surfaces name their window, so each window draws and hit-tests only its own.
Each window shows the workspace most recently activated in it; closing a
window, or `workspace.attach`, brings its workspaces back, and a window left
empty closes. Platform events reach the shell and workspace of the window they
name.

Offscreen previews render only while something shows them: a workspace marks
what it displayed in a `DisplayLedger`, and the next frame renders and keeps
only that (`render/DisplayedTargets`; the level views read the same ledger). A
hidden workspace and a minimized window cost no target and no recording.

The level workspace (`level_editor/src/app/LevelWorkspace`) is the level
editor's composition root. Its constructor is the bring-up sequence, split
into named phases: `BuildDocument` -> `BuildPlayLoop` -> `BuildFileActions` ->
`OfferDocumentActions` -> `BuildSelectionSources` -> `BuildViewControls` ->
`BuildWheels` -> `BuildRouter` -> `BuildViewportRendering` -> `BuildUi`. It
composes; each responsibility has its own owner: the view arrangement
(`viewport/ViewArrangementSettings`), the world map (`workspace/WorldMapMode`),
the breadcrumb (`workspace/LevelBreadcrumb`), what the hands hold
(`workspace/HeldResources`), cooking and playing (`app/CookTransport`), a game
module's components (`project/ModuleComponents`) and the tools as actions
(`tools/ToolActions`). Member order is teardown order; the destructor
reproduces the load-bearing sequence explicitly.

## Projects

A project (`.senchaproj`, `ProjectDescriptor` in `level/src/project/`) names
the game module, the content roots and how they are packaged (`docs/assets/pipeline.md`,
"Package groups"). Editors resolve it via `--project
<path>` argv first, then the `SENCHA_PROJECT` env var (`ProjectArgs`), and
mount every content root through `ProjectContentMount`: import what changed, which
writes the root's content manifest, then the same `MountContentRoot` the runtime
uses. A content root that is a package is mounted as it is: its assets can be used and looked at,
and one that would be edited says it is in a package. `ProjectDescriptor::ContentFolders` has
the other roots, which are what the Shelf shows, what is watched and listed again, and where new files go. The engine's content and the editor's own UI are such
roots unless the environment names their source folders (`docs/building.md`, "Sencha's own
content"). The Project workspace starts Kyusu on a chosen project with
`--project` via `ProcessLaunch`; the same helper drives PIE's out-of-process
player.

Materials (and assets generally) resolve against the project's content roots,
never against the open level file's location. Kyusu mounts the project into
the engine's asset stack once (`ProjectSession`) and watches its authored
sources there, hot-swapping resident assets in place, so a save from any tool
shows up live. The assembly -- watcher, reloader, importer set, throttled poll
-- is the cook library's `SourceReloadRoots` (`assets/hotreload/`). The session
owns the one instance, polls it once a frame, and hands it to the workspaces that
re-cook or rescan (`ProjectSession::Sources`).

## Include convention

Includes are src-root-relative (`shell/ShellWindow.h`, `brush/BrushMesh.h`).
Each application has its own `src/` and `editor_common`'s `src/` on the include
path; application src dirs are never on `editor_common`'s path, so the shell
cannot include an application header (enforced at compile time and by
`scripts/check_editor_layering.sh`).

## Layers (Kyusu)

Read the level editor bottom to top. Each layer depends only on layers below it.

1. Engine (external): window, Vulkan, console, logging, ECS, assets.
2. Core abstractions: `common/commands/`, `common/selection/`, `common/tools/`,
   `common/interaction/`, `level/src/brush/`. Self-contained, no editor-domain
   dependencies. `brush/` is the half-edge geometry kernel and a pure leaf
   (engine-only).
3. Authoring subsystems: `input/`, `editmodes/`, `meshedit/`, `viewport/`,
   `render/`, and the `document/` domain. Each owns one slice of authoring.
4. Workspace aggregator: `workspace/`. `EditorWorkspace` composes the document
   plus every layer-3 subsystem into the shared state the facets and tools read, and
   owns the mechanisms beside it: `WorkspaceInteractionRuntime` (the editing
   stack), `PendingBridgeEdit` and `PendingElementEdit` (staged previews),
   `SelectionActions` (verbs over the selection as a whole), `GridEditing`. It
   is the editor's central hub by design, so it has the widest fan-out; that
   breadth lives here, not scattered.
5. App composition: `app/`. `LevelWorkspace` owns the authoring hub, input,
   views, explorers and play loop, and wires them into the engine.

## Subsystem map

Shared shell (`editor/common/src/`):

| Directory | Owns | Extension seam |
| --- | --- | --- |
| `commands/` | Generic undo/redo infrastructure (`CommandStack`, `CompositeCommand`). | `ICommand` |
| `selection/` | Multi-element selection model (`SelectionService`, `SelectionContext`, `SelectableRef`). | -- |
| `tools/` | Tool framework (`ToolRegistry`, `ToolContext`). | `ITool` |
| `interaction/` | Drag-interaction host (`InteractionHost`), and one edit of a value with a live preview (`IValueEditTransaction`). | `IInteraction`, `IValueEditTransaction` |
| `handles/` | A value dragged where it stands on an object: `ValueHandles` draws, picks and drags the handles its owner offers, each a key, a `HandleShape` and an edit to begin, and ends a change on every interruption; `HandleShapes` holds the kinds and their math; `HandleMarks` is what one view draws; `GizmoMath` is the drag math the transform gizmos share. It knows no document, scene or entity. | `HandleShape` |
| `input/` | Generic input primitives (`InputRouter` handler chain + pointer capture, `KeymapFile`). | router handlers |
| `properties/` | The toolkit-free property model: `PropertyNode` trees (key, descriptor, value as text, how the value reads when it means nothing to a person, children; no rows), `IPropertySource` (begin/preview/commit/cancel mapped onto a document's own transaction; an asset's candidates and an entity reference's choices asked when a picker opens) and `PropertyEditSession` (the one edit in flight, ended by any interruption). `EntityReferenceProperty` is a reference to another entity: its value its target's persistent identity as text, empty reading as the field's own none ("The world", "Empty"), with `clear`, `select` where its target is loaded, and `point` where a view can fill it. `AssetCandidates` finds the assets a field takes. The level's source is `authoring/ComponentPropertySource`. | inspectors, cards, drawers |
| `vocabulary/` | What a project's code and content can be told to do, for whoever authors it: `ProjectVocabulary` (one World holding every declared verb, query, event and tag, rebuilt when they change), `AuthoringNames` (what can be read at one place), and authored values, conditions and commands as properties with the edits to them (`Authored*Rows`, `VerbSequenceRows`), the only place any of those is laid out: a response, an ability and a graph all go through it (`docs/gameplay/authored-api.md`, "Inspector keys"). `AuthoredParameterInput` is what a declared parameter is called and may be given, for these rows and for `data/ParameterRows`. | the level's adapters, Data, Abilities |
| `logic/` | Authored logic as properties: a step's rows laid out from the members its kind declares (`LogicStepRows`, `LogicMemberRows`, one `LogicMemberRowForm` per form), a list of commands (`LogicCommandRows`), and a graph's document: `LogicGraphOutline` (what stands where and what can be read there), `LogicGraphEdits` (add, delete, duplicate and rename, carrying along what names the thing), `LogicOutlets` (the ways on from a step) and `LogicGraphCheck` (what stops it from running, and where). | `LogicMemberRowForm` |
| `observers/` | `WeakObserverList`: subscribers held for as long as they keep their token. | selection, resources, problems |
| `resources/` | `ActiveResources`: what the person is holding, per asset kind, with a stash; changes reach the tool in hand through `ToolRegistry`. `ResourceActions` offers the stash as actions. | tools, workspaces |
| `problems/`, `notices/` | `ProblemList` (every located problem, republished whole by each source) and `NoticeQueue` (brief word that something happened). | the shell |
| `prompts/` | `PromptQueue` (questions that hold an operation, answered one at a time; an `Asker` withdraws its questions when it goes) and the document questions over it: `AskAboutChanges`, `AskAboutDocuments` (the one prompt listing the changed documents a close would drop), `DocumentExitHold` (exit waits on changed documents) and `DocumentSaveFollowUp` (a failed save is a problem, a conflict is a question). | workspaces, Kyusu |
| `curves/` | `KeyedCurve`: a curve over a unit span authored as keys, and the edits a view makes to it (map a point, find a key, insert, remove, drag held in order and on the span), in plain values (`docs/editor/curve-editing.md`). | -- |
| `map/` | Boxes with labelled arrows between them: laid out, seen, pointed at and drawn in plain values, knowing nothing of what they stand for (`docs/editor/boxes-and-arrows.md`). | -- |
| `presenters/` | Neutral models as what a document shows: `PropertySheet` turns property nodes into rows and a row's edit back into its source, a row's verbs offered at its right end and never as a row of buttons (`OfferedVerbs`: add a plus, removal a cross, stepping to the one before or the next an arrow each, a verb asking for a choice as itself, one other verb as itself, several others gathered under one control; `VerbChoiceRows` is the menu a verb asks with, which can also take a name typed into it) (a property's kind chooses its control -- a choice a drop-down, a number a box to type or drag, a vector its numbers side by side, a switch a toggle, a plot a line, an asset a key that picks from the Shelf, an entity reference a key reading as its target that opens the choices its source lists and, with Ctrl or when the reference is read-only, selects the target, anything else a field; a property's tooltip shows over the row above while the pointer rests on its own, except in a sheet, which has it in the margin; a group is a section that stays folded as it was left; a typed field holds the rows still and commits once focus leaves); `ContentPicture` shows a host image full bleed with picked marks and frames; `PlanePad` shows a 2D value as a pad the workspace drags; `StageOrbit` turns a press on a stage into a click or turntable orbit; `ColorPicker` edits a colour property on a hue and saturation wheel with a value bar, through the property's edit session; `CurveLanes` shows curves authored as keys stacked on a content surface, the workspace taking the pointer; `MapSurface` shows a map as its owner drew it. Used by the shell and by documents a workspace owns. | shell, workspaces |
| `shell/` | The replaceable presentation policy's home (`docs/editor/interaction-grammar.md`); today `ShellWindow`, `TimelineDeck`, `CommandPalette`, `PromptDialog`, `ThemeSheet`, `SurfacePlacement` (the explorer opens in free space, the selection at its place; both moved by the header and sized by the corner), `TransientSurfaces`, the generic open/dismiss/Escape mechanism its popovers, drawers and explorers are presets of, and the `Shelf` (the project's content along a window's bottom, or alone in a window of its own: tiles to open, carry and drop, its file verbs, a tile's wheel and `NewContentWheel`). Workspaces never include it. | Kyusu |
| `ipc/` | `LineSocketServer` and `LineSocketClient`: a local Unix domain socket carrying lines, never blocking, its directory private to the user; `DefaultEditorSocketPath`. | -- |
| `operations/` | Named operations with typed contracts, the one surface every editing client calls (Kyusu's tools, the console, `kyusu_batch`, external agents): `EditorOperations` over an `AuthoredCatalog` of `EditorOperationDefinition`s (each a query, a mutation of the document, which a draft records and a proposal may replay, or a session operation on the editor around it), arguments checked and defaulted by `NormalizeDataValue`, answers checked against the declared result and returned as one JSON object; `OperationArgumentsFromText`, `AnswerOperationLine` and `RunOperationScript`, `OperationReference` (the catalog as compact markdown; `OperationContract`, one operation's entry, which a proposal file digests), events (`Listen`/`Emit`: a selection, a save, a draft accepted), and `OperationSocket` (the operations and their events over a local `ipc/LineSocket`, polled on the owner's thread). Knows nothing about levels. Distinct from `actions/`: an action takes no arguments and acts on the selection. | a provider's `Register` |
| `actions/` | The one table of operations (`ActionCatalog`: id, label, category, chords, no callbacks) and who performs them (`ActionContext` handlers, resolved per window by `ActionContextStack`, closest context first); `ActionWheelModel` offers a context's actions as a wheel. | Kyusu, workspaces |
| `ui/` | The theme palette (`EditorUiStyle`, loaded from `editor/themes/*.json` by `EditorThemeFile`) and its stylesheet (`AuthoredThemeStyleSheet`), the display scale choice (`UiScaleChoice`), material thumbnails as host images, and the wheel's screen (`RadialMenuScreen`). | a palette entry; an SVG in `editor/ui/icons/` |
| `icons/` | `IconId`, the leaf enum a tool or control names an icon by. | -- |
| `workspaces/` | The workspace model: `IWorkspace`, the `WorkspaceKind` row, `WorkspaceHost` (open, close, activate, window placement, requests at the frame boundary; headless-tested), and `ExplorerTable` (a workspace's explorers as rows: each its action, its entry and its paging and choosing). | a row in `WorkspaceKinds.cpp` |
| `render/` | Display-driven offscreen target lifetime (`DisplayLedger`, `DisplayedTargets`), publishing a target as a host image (`TargetImagePublish`), a workspace's feature attached and detached (`AttachRenderFeature`, `DetachRenderFeature`), the overlay pipelines every workspace draws with (`EditorWideLinePipeline` and its `EditorLineSegment`, built on the engine's `ImmediatePipeline`), `LineShapes` (wire shapes: boxes, arcs, a sphere or capsule at any turn; and the engine's debug line shapes as strokes), `DetachRenderFeature`. | -- |
| `viewport/` | `ViewportId`; `PixelProjection`, the one way a world point becomes a pixel and a pixel a ray, for a camera seen through a rectangle of the window; `OrbitCamera`. | -- |
| `project/` | Project resolution + mounting + spawning (`ProjectArgs`, `ProjectContentMount`, `ProcessLaunch`, `MaterialLibrary`); the project's files as content (`AssetQuery`, `ReferenceIndex`), every file stating its id (`AssetAdoption`), and moving, copying, trashing and importing them as journal steps (`ProjectFileSteps`, which open documents follow). | a step kind in `ProjectFileSteps` |

Level editor (`editor/level_editor/src/`):

| Directory | Owns | Extension seam |
| --- | --- | --- |
| `app/` | The composition root (`LevelWorkspace`) and `EditorCookRuntime` (the cook session, the player it feeds, and the serials that hand one to the other). | -- |
| `workspace/` | The per-document authoring hub (`EditorWorkspace`, which owns the `LevelTarget`; `BrushManipulationSink`) plus the mechanisms it composes: `WorkspaceInteractionRuntime`, `PendingBridgeEdit`, `PendingElementEdit`, `SelectionActions`, `GridEditing`, `EscapePolicy`, and `ProposalTray` (the Proposals explorer: open drafts with what they change, unopened `.proposals` files, and `proposal.accept` / `proposal.reject` on the draft shown), `SpawnedPrefabChecks` (what a prefab the game spawns whole is held to), and `DecisionAgentChecks` with `DecisionAgentChecklist` (what an entity still needs for its decision profile to work on it: a problem each, and rows whose verbs edit through `ComponentPropertySource`; `docs/gameplay/decision-agent.md`), and `UndeclaredEntityTags` (the gameplay tags its entities name that no file declares; `docs/gameplay/gameplay-tags.md`). `EntityProblems` words and places what such a check reports, and `SceneStamp` says when to check again. | -- |
| `input/` | Viewport-coupled input (`ViewportNavigation`, `ViewportToolDispatcher`, `SdlEventTranslation`). | -- |
| `editmodes/` | Transform gizmos and manipulator sessions (`TranslateManipulator`, `BoundsManipulator`, `EditSessionHost`). | manipulators |
| `meshedit/` | Polygon mesh-editing verbs (`MeshEditService`). | `IMeshEditTarget` |
| `viewport/` | Viewport layout, camera, picking (`ViewportLayout`, `EditorCamera`, `EditorViewportCameraSystem`, `Picking`). | -- |
| `render/` | Viewport render features and pipelines (`EditorRenderFeature`, grid/gizmo/selection/solid passes, the 14 embedded shaders). Volume brushes stay out of the solid queue, the shadow casters and the wireframe; `VolumeRenderer` draws them, translucent, from the retained `BrushDrawSet`. `DocumentStage` is a scratch document drawn beside the level with its own bakes and queues; the placement ghost (`SceneSourceStage`) and `DraftPreview` (the previewed draft's additions and changes tinted green, its deletions red, each at its world transform) are stages, drawn by `EditorRenderFeature::DrawStage`. | `IRenderFeature` (engine) |
| `ui/` | The level editor's authored surfaces: the views (`LevelViewSurface`) and the cook profiles dialog (`CookProfilesModal`). | -- |
| `authoring/` | The selection's components as properties (`ComponentPropertySource`, walking the serializer registry), the adapters that author a component's own presentation (`EditorComponentAdapter`), what entities show in the views (`EntityMarkers`, `PlaceIcons`), and references to other entities (`EntityReferences`): the candidates a field's `EntityReferenceFilter` admits in every loaded document of the world or in one, by name and zone (same-named ones in one zone with the tail of their identity); whether a picked identity is one of them; a stored reference read as loaded (name and zone), expected in a zone that is not loaded, in no loaded zone, missing with every zone loaded, or malformed; and selecting its target, focusing its document first when it is another. An adapter's entity-reference property names its filter through `ReferenceFilter`, and the source answers its choices, reads every reference it shows and performs its `clear`, `select` and `point` (a click in a view, through `EntityPickTool`), so `Held`'s holder, an equipment slot, a response command's entity argument and a link's ends share one picker and a pick never moves the focus. A component field that is a `PersistableRef` is such a reference with no adapter (`RuntimeField::EntityReference`). `LinkEditorAdapters` author a spatial link on its parts (`docs/zone/links.md`, Authoring): the link's ends, whether it carries live light, and pair verbs, the aperture's size (its partner's with it) and rectangle handles; `WorldConnectionRows` holds the zone, direction and validation rows a dock's and a link's sheets share. A component is a Group keyed by its serializer's JSON key; a field is `<component>/<field>`, one number of it `<component>/<field>[i]`, one asset slot `<component>/<field>#<slot>`, and an adapter's property `<component>:<key>`, so an edit lands by key after the list changed. Several selected entities read as one: a component only some hold says how many, a field they disagree on is Mixed, a set writes every holder, a drag moves each from its own value, and either is one step; an adapter-authored component is edited one object at a time. A scene instance's member carries `reset` on a field or component that differs from its source. Byte fields preview inside the command stack's pending-edit scope and commit as one `RawComponentEditCommand`; an asset field commits its path through `AssetFieldEditCommand`. | `EditorComponentAdapter` |
| `document/` | What the editor does to a document (see below). | -- |
| `project/` | Cooking and Play-In-Editor: `CookSession` (the one active cook), `PlayLoop` (what Play saves, cooks and launches), `LoadableScenes`, `PlayTarget`, `PieDriver` and `PieSession` (the launched game). | -- |
| `operations/` | The level's operations over a `LevelTarget` (the level they read and write: the `LevelDraft` being written, else the focus level; `Mutate` refreshes world transforms on both sides of one edit run under an `EntityChangeRecorder`, puts back a refused edit's changes, and records a successful one in the draft or as an undo step; drafts are copies accepted as one `ApplyChangeSetCommand` after `ChangeSetConflicts`, or rebased by replaying their steps), gathered by `LevelOperations`: `LevelDraftOperations` (`draft.begin`, `write`, `list`, `diff`, `accept`, `discard`, `resume`, `rebase`, and `save` and `open`, which write a draft as a `LevelProposal` file, with each operation's contract digest, and replay one into a new draft, naming the operations whose contract changed since), `LevelQueryOperations` (`level.summary`, `entity.describe`, `query.box`, `query.near`, `plan.section`, `nav.reachable` in `LevelReachability`: the walkable surface asked with unknown traversal kinds blocked and then open, over `LevelNavigation` (the level's navigation built in memory under a scenario of held, denied and unknown kinds, shared by every navigation question); and `measure.clearance` in `LevelClearance`: floor, ceiling and width around a point against the navigation profile's capsule, cast with `viewport/Picking`'s `CastRayAgainstBrushes`, and `conventions.get`), `LevelChangeOperations` (`changes.mark` and `changes.since`: what was created, changed and deleted in the level, never a draft, since a mark, by per-entity digest; the newest 16 marks are held by the executors, and an unchanged revision answers without digesting), `WorldQueryOperations` (`world.summary`: zones and the docks between them; `diagnostics`: the world's validation records), `LevelJson` (how answers spell metres, points, compass bearings and axis directions), `EntityRecords` (how answers name an entity, list one and spell the selection, shared by the selection event), subject resolution (`ResolveEntitySubject`: a persistent id, or `@name`; `ResolveEntitySubjects` for a list; `SubjectRefusal`, which names an ambiguous name's candidates), `LevelMutationOperations` (`entity.rename`, `entity.delete`, `entity.duplicate`, `entity.reparent` over `document/EntityBranches` and `ResolveReparentTargets`, and `entity.move` through `MoveEntities`, which the move gizmo commits through too via `LevelTarget::MutateLevel`, which always edits the level itself), `BrushOperations` (`brush.box` between two corners, painted by the conventions, inside out with `inner`; `brush.extrude` of the face toward a direction, through `MeshEditService::ExtrudeElements` as the gizmo extrude; `brush.clip` through `BrushClipCut`, each extra solid a copy of the brush alone; `brush.carve`, a rectangle or arch through or into a face at a point, through `CarveAcrossSurface`; `brush.subtract`, Subtract added to or taken from the end of a brush's modifier stack; the Brush tool commits its pending brush through `LevelTarget::MutateLevel`), `AssetQueries` (`assets.list`: the project's files through the asset shelf's `FindAssets` query), `MaterialOperations` (`material.apply` to every face or the face toward a direction, refusing a path the project does not hold), `NoteOperations` (`note.add`, about an entity and parented to it or at a point; `note.resolve`; `notes.list`), `WorldCrossingOperations` (`world.crossings`: stretches of a zone's walkable border on its bounds with another zone beyond, less what docks between the two cover, confirmed against the far zone when it is open; `dock.place_at`: a dock built by `WorldDockRecipe` in the world scene, fitted to a crossing or a brush face), `WorldLinkOperations` (`link.place_at`: a world link between two brush faces with an aperture fitted to each by `document/LinkAuthoring`'s `LinkFaceOf`, one undo step across the link host (the world scene, or a level without a world) and both zones through `LevelTarget::RunAcrossDocuments`, which refuses while a draft is written and answers as `Mutate` does), `WorldReachability` (`world.reachable` and `world.bypasses`: travel across zones only through authored docks, mouth to landing, with gates shut for the sure walk unless assumed open), `WorldZones` (`world.focus`; `ZoneNamed`, a zone by id or else by `ZoneDisplayedAs`, which `kyusu_batch --zone` uses too; `ZoneJson`; `FaceInOpenZones`, a brush's face named in whichever open zone holds the brush), `InstanceOperations` (`instance.place`: a scene source at a point, turned about up, recorded as the placement's instance record), `ComponentOperations` (`component.set`: one field, by dotted name, of a component keyed as `entity.describe` lists it, written through the entity's serialized record with `OverwriteEntity`, so any registered component edits without naming its type; the value must be the kind the field holds), `ViewOperations` (registered by the running editor over a `ViewTarget`, its views, selection and level: `view.context`, the active view's eye, the surface at its middle; `view.select` through `SelectCommand`; `view.frame`), `DiagnosticRecords` (how answers spell `ContentRiskRecord`s, for the world's and the level's diagnostics alike), and `FloorPlan` (a level cut at a height through `brush/BrushSection`, rasterized north-up for `plan.section`'s PNG). | an entry in an operations list |

Materials workspace (`editor/material_editor/src/`, flat): `MaterialWorkspace`,
`MaterialDocumentSet` (the open materials as journal documents, one undo
history each, headless-tested), `MaterialEditSession`
(open/edit/save/duplicate, conflict detection by file baseline),
`EditMaterialCommand`, `PreviewPrimitives` (procedural sphere/cube/plane),
`MaterialPreviewRenderFeature` (MeshForwardPass into its own offscreen
target, shown full-bleed by a `presenters/ContentPicture` host image and
turned over by a drag on it), `MaterialProperties` (the open material's
parameters as a property source on the card: a drag previews, letting go is
one step), and a texture opened from the Shelf, which puts its import
settings on the card (`TextureImportProperties`: each change saves the sidecar
and recooks, and the cook is read back). Materials and textures are found on
the Shelf; `project/MaterialLibraryActions` holds the M and rescan actions the
Level shares. Every open material is on the
shell's tabs (`WorkspaceDocumentFacet::Open`,
`IWorkspace::ShowDocument`). Live preview pushes
the working description into the resident material via `AssetSystem::Reload`;
a watched `.smat` that changes on disk is taken by a clean document and kept
out of the stack while a document holds its own changes (`DocumentSource::FileChangedOnDisk`
behind `SourceReloadRoots::SetReloadFilter`). What an operation could not do is
one of the workspace's problems.

Data workspace (`editor/data_editor/src/`): `DataWorkspace` presents the
active document whole, as a sheet (`WorkspaceSelectionFacet::Primary`): its
fields laid out by the schema through `data/DataProperties` (a property per
JSON path; record verbs, and the array verbs of `data/DataArrayEdit`, which
add and duplicate only while the array holds fewer than its schema's
`MaxElements` and say what they came to (`DataArrayEditResult`). Every
insertion, deletion and move of a JSON array element at a place in the editors
goes through them (an insert into a list no schema limits, or whose owner holds
the limit, takes no schema): the data sheet's, a keyed element's removal
(`DataPatch`), an envelope's includes, an animation flow's sections and
branches, a layer's mask steps, an ability's
elements (a phase added or moved, an op inserted or moved, a move between lists
being a delete and an insert, any element removed or duplicated) and a particle
curve's keys. Only appending at the end
(`push_back`) and dropping elements by value (a flow's branches to a removed
section) are written by each list's owner;
a list element's moves offered and named alike in every list (`properties/PropertyMoveVerbs`);
validation errors as notes beside their field and as problems; a list of
`AuthoredParameterValue` whose field says which asset declares it
(`Reference.ParametersOf`) shown as that asset's settings instead,
`data/ParameterRows`: one row for each, by its label, unit and limits, whether or
not the document gives it. A row that differs from what the document would have
without its own changes, a setting's or an inherited value's, is
`PropertyDescriptor::Changed`: its label is lit and a verb leads back;
a rule's question (`Reference.NamedIn`) picked from the names `data/MeasuredNames`
lists, the queries of the `ProjectVocabulary` and the host's
candidate measures, its `arguments` laid out as that query or measure declares them
(`data/ArgumentFields`), and its record offering only what can judge the answer, with a
problem beside one that cannot),
or its JSON through `DataSourceText` (View Source). A subtype with rows of its own
registers them in `SubtypeEditors.cpp`, or from the library of the workspace that
edits it, as a logic graph does (`logic_editor` `logic/LogicGraphAuthoring`).
A new asset is a `DataCreation` card; files move by their path property
(`properties/FilePathProperty`, shared with Materials). Above the fields, `data/DataEnvelopeProperties` chooses what the
definition extends and includes and whether it is abstract. A definition that
composes is laid out as it composes: a keyed list's element is addressed by its
key (`$.data.modifiers{m_armor}`, `data/DataPath`), each row's detail says
where its value came from, and an edit writes only what it changes into the
definition's own data (`data/DataPatch`). Revert, remove, restore and taking a
fragment's value are row verbs. A change to an open definition revalidates the
open definitions composed from it. The rules are in
`docs/assets/composition.md`. Gameplay tags a document names and no file declares are
a section of their own, declared from there (`vocabulary/UndeclaredTagRows`,
`docs/gameplay/gameplay-tags.md`). A subtype makes its
documents read as what they are through `data/DataSubtypeAuthoring`: it
reshapes the laid-out properties, takes the writes, candidates and verbs whose
meaning it knows (`Perform` for a verb that changes the data, as one step),
claims platform events, and may add preview sections. Kyusu composes every
workspace library's authorings into one `DataSubtypeAuthoringSetup`, and each
workspace that shows data documents fills its own registry from it, so an
asset reads the same in Data as in Animation. The
input action set and profile (`input/Input*Authoring`) are built this way:
titled cards, actions chosen among the declared ones they can drive, a
binding's shape setting its slots, and a slot picked or filled by pressing a
control. The movement profile (`movement/MovementProfileAuthoring`) titles
its rules and marks each live or off in a situation the author dials, with
what that situation resolves to and how the profile feels as sections beside
it (`MovementPreviewProperties`). Every subtype that holds a decision profile, whatever a game calls it
(`HoldsDecisionProfile`, `decision/DecisionProfileData` in `common`), gets the
situation lab (`decision/DecisionProfileAuthoring`): a moment set by hand (`DecisionSituation`, `SituationProperties`)
and what an agent would do in it (`DecisionTrial`, `TrialVerdictProperties`, `TrialReasonProperties`), decided by the engine's own
`ChooseTactic` (`docs/gameplay/decision-agent.md`, "The situation lab"). Selectors and slot maps
(`animation_editor` `authoring/AnimationPredicateAuthoring`) title each
condition row as it reads, add tests of the facts and requests the project's
schemas declare, widen a row with an "or", and choose facts, intents and
parameters among the declared ones. A control whose value moved while its rows
were laid out is not a change (`PropertySheet` settles for one presentation).

Particle workspace (`editor/particle_editor/src/`): `ParticleWorkspace`
shows the open effect's selected emitter on the card (`DataProperties` scoped to
its path, refined by `ParticleSubtypeAuthoring`), its emitters added,
duplicated, removed and moved by the same `data/DataArrayEdit` verbs, its curves over life as
`CurveLanes` over the preview, edited through `ParticleLifeCurves`, and the
effect played by `ParticlePreviewSession` (the engine's `ParticleRuntime`,
staged through a `DataAssetLoader` into a cache of the preview's own, on
`FixedTickPreview`) into `ParticlePreviewRenderFeature`'s picture, which
extracts with `ParticleExtractor` and draws with `ParticlePass`. Its transport
is the deck's `timeline.*` actions.

Project workspace (`editor/project_browser/src/`, flat): `ProjectWorkspace`,
`ProjectCatalog` (recent projects JSON in the user config dir,
headless-tested), `ProjectRack` (the catalog as the workspace's content, a
rack of cartridges behind the shell), `ProjectSettings` and `ProjectCreation`
(the picked project's settings, each change saved at once, and a new project
as property sources the shell's card presents), `ProjectRelaunch` (the command
that opens a project in a new process).

### Inside `document/` (the document domain)

The authored document's own types are in `level/src/document/`; the commands, tools,
placement and interactions over them are in `editor/level_editor/src/document/`.

- Document/scene model: `EditorDocument`, `EditorScene`, `DocumentSerialization`,
  `EntitySnapshot`.
- `BrushVolume` (the `volume` tag, in `BrushComponents.h`: a brush enclosing
  air, never geometry) and `BrushCookSettings` (`brush_cook`: the brush's cleanup
  group, collision shape and whether the game draws it; the level's groups are
  `CleanupGroups`, a document setting), declared editor-only. The old `detail`
  tag is retired and loads as Detail cleanup (`LoadRetiredComponent`). `NoteComponent.h` holds `Note`
  (text, author, open or resolved), a remark parented to what it is about,
  editor-only too. The spatial model's `space`, `shell`, `opening` and
  `generated_wall` components are retired
  (`docs/plans/brush-subtract-and-cook-cleanup.md` §8): `IsRetiredComponent`
  names them, and a scene that still carries them loads without them, so a
  former space is a plain volume and its walls plain brushes, and the next
  save leaves them out.
  `EditorScene::RoleOf` says whether a brush entity is a volume;
  `VolumeEvaluations` evaluates volumes with every mesh a volume. Every walk
  over brush geometry (`SceneBrushWalk`'s `BrushRoleFilter`,
  `CollectCookBrushes`, picking) admits per mesh role, so air never cooks,
  collides, navigates or lights.
- Change sets: `EntityChangeRecorder` records the entities an edit touches by
  persistent id, before and after, keeping only those that changed;
  `ApplyEntityChangeSet` puts either side back (overwriting in place, so
  handles and children survive); `ChangeSetConflicts` names entities edited
  since; `commands/ApplyChangeSetCommand` adopts an edit already made as one
  undo step. Applying a change set fires the document's handle observer, as a
  projection rebuild does, so the selection re-resolves. A change set also
  carries placed scenes as their instance records (`InstanceChange`): the
  entities a placement projects come and go with its record, put back before
  the entity changes (a parent made with them first) and taken away after them. And it carries reads
  (`EntityRead`): the entities an edit relied on without changing, by digest,
  which `ChangeSetConflicts` checks like the changes' befores.
- `EntityBranches`: an entity in the hierarchy means its branch.
  `CollectBranches` (parents before children, each once), and `BranchCopy`
  captured and restored for duplication (fresh names and identities claimed at capture,
  parent links and entity references rebound to the copies). The delete and duplicate commands and
  the `entity.*` operations share them.
- Cook (`level/src/cook/`): `DocumentCook` (`CookDocument` turns an `EditorDocument` into a
  runtime level file), `BrushCookInput`, `NavigationCookInput` (the authored links and
  the project's navigation settings); in the editor, `BrushBake` makes a mesh
  asset of a brush, and `DocumentNavigation` builds a
  document's navigation in memory from the same inputs, for analysis.
  `LinkCook` (`CookAuthoredLinks`) compiles a set of zones' links for the world
  cook and for a level without a world (`CollectLevelCookInput`) alike, and owns
  the collectors that read links, apertures and docks out of a document through
  queries, so validation and the cook share them. `CookSourceFiles` reads each mesh and
  material file once for a whole cook, a world's zones included.
- `DecalComponent.h` holds `Decal`, a picture pressed onto what its box holds
  (`docs/renderer/decals.md`, "Placed decals"), editor-only. `DecalCookInput`
  (`CollectDecals`) says which decals can be laid and on what; `DecalCook`
  (`EmitDecals`) cuts them out of the cooked cells and placed meshes.
- `LevelConventions`: the project's `level.conventions` data asset (the
  floor, wall and ceiling materials, and lengths nothing reads since the
  spatial model was retired; see `docs/deferred.md`), its schema, and the
  lookup that finds it once under the content roots. Kyusu registers the
  subtype so the Data workspace edits it. `PaintByConvention` paints a brush's
  faces by which way they face.
- File actions: `DocumentFileActions` (dialogs, content-root material rescan,
  unresolved-ref logging), `AssetFieldIo`.
- `document/commands/`: entity-edit commands (`ICommand` implementations).
  Commands find their entities by persistent identity, never by a handle kept
  from an earlier run, since another step's undo restores entities under new
  handles. `LinkPairCommands` keep a link and its two apertures in step across
  the documents holding them (make, resize both, duplicate and delete the pair,
  a moved end's zone), over the kernels in `document/LinkAuthoring`.
- `document/tools/`: built-in tools (`SelectTool`, `BrushTool`, `EdgeCutTool`,
  `FaceCarveTool`, `PlaceTool`, `ClipTool` and `ChainTool`), and
  `EntityPickTool`, borrowed while a field waits for an entity.
- `document/placement/`: putting things down, one pending placement for every
  tool and carry, a chain included (`docs/editor/placement.md`).
- `document/interactions/`: tool-driven drag interactions (`IInteraction`).

The authoring session that ties these to tools, mesh edit, viewport, and render
lives one layer up, in `workspace/EditorWorkspace`, not here.

Naming note: the editor edits a `Document`; cooking it produces a runtime *level*
artifact, so the on-disk format keeps that vocabulary (`CookDocument` writes
`levels/<name>.smap`). The "level" vocabulary is intentional only at that
format boundary; the editor's own types use document/scene vocabulary.

## The authored level is a library

`sencha_level` (`level/`) is what a level is before it is cooked, and the cook: brushes,
entities, the scenes and worlds that hold them, how a scene file reads and writes, and
`CookDocument` and `CookWorld`. It links `sencha_cook` and names no editor, window or
graphics device, so a program with none of them cooks a level exactly as Kyusu does.
Every bake is computed on the CPU. `level_cook_tests` links it without the editor, and
`level_opens_no_window` checks that it calls neither SDL nor Vulkan.

| Directory (`level/src/`) | Owns |
| --- | --- |
| `brush/` | Half-edge brush geometry kernel: mesh, ops, tessellation, validation, and `BrushClipCut` (a brush cut by a plane, judged as missed, valid or invalid by stage, and the solids a `ClipMode` keeps; the clip tool and `brush.clip` share it). Pure leaf (engine-only), consumed by `document`, `meshedit`, `render`, `editmodes`, interactions, and the test suite. |
| `document/` | `EditorDocument`, `EditorScene`, `WorldDocument` and the authoring components. |
| `cook/` | The document and world cook, its profiles (`CookProfile`), steps, reuse and receipts. |
| `scene_source/` | The `.sscene` file format: reading, writing, upgrading, composing prefabs. |
| `project/` | The `.senchaproj` descriptor (`Project`) and a project's files (`ProjectFiles`). |
| `identity/`, `json/` | Random keys; edits to a JSON object that keep what they do not know. |

It is apart from `sencha_cook` because it is not for games: the model and its cook call
each other, and the SDK would have to install both, with the brush kernel and Manifold,
to install either. A game's own tools import and cook its assets through `sencha_cook`.

**A cooker makes bytes; it does not say where they go.** `DocumentCookOutput` stages what a
cooker made under this document's cooked folder, or restores what an earlier cook kept of
a step, and answers with the artifact the catalog lists. `CookArtifactTransaction` puts
every staged file in place at once, or none. `CookedFilePath`
(`assets/cook/CookedCache.h`) is the one spelling of a path in the cooked folder.

**What a cook does is data.** `DocumentCookOptions` names a `CookProfile`: the steps to run,
what each output family becomes, brush cleanup, and the bake settings. A cook reads no
console variable. A new number or colour is a row in `kCookBakeNumbers` or
`kCookBakeColors`, which the project file, the profile dialog and the cook all read.

## Dependency rules

- Editor depends on engine, never the reverse.
- `level/` includes nothing of the editor; `cook/` and the engine include nothing of
  `level/` (`check_engine_layering.sh`, rule O).
- `editor_common` never includes an application-only subsystem; applications
  link `editor_common`, never each other.
- Workspace trees (level, material, data, animation, ability, particle, UI
  preview, project browser) never include one another's headers; only
  `editor/kyusu` composes them.
- Each application's `app/` (or services) layer sits on top; it composes
  everything and is depended on by nothing.
- Core abstractions (`commands/`, `selection/`, `tools/`, `interaction/`,
  `brush/`) have no editor-domain dependencies; domain code depends on them, not
  the reverse.
- Cross-subsystem composition belongs in `workspace/` (the aggregator), so the
  layer-3 subsystems stay independent of each other.
- Domain commands live next to their domain (`document/commands/`), not in the
  generic `commands/` directory.
- No workspace includes `common/src/shell/`: a workspace exposes what it has
  (actions, properties, resources) and the shell, a replaceable presentation
  policy, decides how it appears. A document a workspace owns outright (a
  dialog, a bench) presents properties through `common/src/presenters/`, which
  the shell uses too; restyling the grammar rewrites both.
- No file under `editor/` names ImGui. Geometry, input, tools and viewport
  math are written in engine vectors (`Vec2d`), and everything a person sees
  is an authored document (`docs/editor/interaction-grammar.md`).
- A workspace never asks whether the window's UI has the pointer before
  acting on a press or a move: whatever reaches it is a gesture the UI did not
  take, because the engine's router gives each gesture to whoever took its
  press (`docs/ui/architecture.md`, Input). A press a document began and the
  shell carries on, like a number scrub, is handed over through
  `PlatformEventRouter::HandGestureToApplication`; one the content takes, like
  a file carried off the shelf, reaches the workspace as `IWorkspace::TakeCarry`
  and its input chain as a `PointerHandedEvent`.
- Within the views, `ViewportToolDispatcher` owns each left-button gesture from
  press (or hand-off) to release, and ends it on Escape, focus loss, a tool
  switch or a rebuilt editing stack (`docs/editor/placement.md`, Gesture
  lifecycle).

Enforced by `scripts/check_editor_layering.sh` (a ctest) plus the include-path
firewall above.

## Where do I add ...

- Something a person reads or edits: a property source (`IPropertySource`)
  the workspace's selection facet hands the shell as a section, which the
  card and drawer present through `PropertySheet`. A data subtype that needs
  more than its schema registers an `IDataSubtypeAuthoring`. A purpose-built
  surface (a pad, a dialog) is an authored document under `editor/ui/` the
  workspace asks the window for by role, presenting its rows through
  `presenters/`. Nothing remembers where it was: settings are archived cvars.
- A tool: implement `ITool` (built-ins live in `level_editor/src/document/tools/`) and
  register it in `WorkspaceInteractionRuntime::Rebuild`. That is the whole cost:
  a tool declares its settings as properties (`Parameters`, `SetParameter`),
  whether it has drafted work (`Draft`) and what to do next (`Hint`), its
  activation key (`GetShortcut`), and how a save should resolve anything it has
  staged (`CommitPending`). It draws nothing: the Level's operation facet hands
  the shell those facts and a `ToolParameterSource`, and the shell's station and
  tool card present them through `PropertySheet`, so the station, the card,
  the tool wheel and the keymap all pick it up without an edit. How the hands
  act -- element mode, gizmo mode and axes, pivot, snapping, the grid -- and
  what the views show are actions with a checked state
  (`workspace/ManipulationActions`), named for the readout by the manipulation
  and view facets; the readout's segments and the view instrument open their
  categories' actions. What the hands hold is the resources facet: per role,
  the active resource and its stash, each named and pictured by a host image
  (`MaterialThumbnailCache::ImageName`); the stash is worked through the
  `resource.*` actions (`resources/ResourceActions`). What is selected is the
  selection facet: a title, the actions that apply now, and property sections
  -- the Level's `ElementVerbs` (every brush, face, edge and vertex verb, and
  the settings the parametric ones read) and `FaceUvSource`, composed by
  `SelectionSummary`, with one object's components as its details
  (`authoring/ComponentPropertySource`; a component adapter contributes its own
  properties and verbs through `InspectorNodes`/`SetInspectorValue`/
  `ActInspector`). The Level's selection is `OnRequest`: it is worked through
  the context wheel (Space) -- a face's material is an asset property there,
  offered from what is to hand -- and the shell shows it in full only when
  asked for (`selection.details`) or while an edit is staged. A workspace
  whose properties are its content keeps the card shown while something is
  selected. What a workspace lets a person browse is
  an explorer: a row in the `ExplorerTable` the workspace hands out
  (`IWorkspace::Explorers`), paged through its `Explore` and chosen from with
  its `Choose`, so a new explorer is a row rather than a branch. A workspace that
  wants one open asks (`Ask`) and hears when it is put away (`Closed`); a workspace
  whose work runs over time hands out an `IWorkspaceTimeline` for the deck.
  The Level's materials are
  `workspace/MaterialExplorer`, which the shell shows as a tray and opens from
  its `explorer.materials` action or the cartridge; its prefabs are
  `workspace/PrefabExplorer` (Shift+P), whose choice takes up the Entity tool
  unless the one in hand takes a prefab too (the Chain tool),
  and its structure is one outline, `workspace/HierarchyOutline` (Tab): the
  world, its graphs and zones (`workspace/PartitionOutline`) with the edited
  zone's entities (`workspace/WorldExplorer`) under it, and a level that is
  not a world is its entities alone. The structural verbs (parent, hide, lock,
  move to a zone, a placement's source) are `workspace/EntityVerbs`; a picked
  zone, graph or world is the selection card when no entity is selected
  (manifest edits, zone load and focus, streaming preview). The partition
  also turns the world's validation into problems, and
  `IWorkspace::RevealProblem` answers the shell's problems popover by picking
  the problem's zone or graph. `IWorkspace::Location` says where the work is
  -- the world, the graph and zone the camera is in, and the selection -- and
  the shell shows it as a breadcrumb whose parts reveal their rows in the
  hierarchy (`ExplorerChoice::Reveal`). Its MAP part (`view.map`) shows the world
  from above in place of the views (`document/WorldMap` lays the zones out
  as plates at their footprint with the docks and links between them;
  `workspace/WorldMapDrawing` draws it for `presenters/MapSurface`): the zone being edited, the open ones, the
  one the camera is in and the ones with problems are marked, and a click on
  a zone edits it with the camera framed on it.
  `workspace/LightingDiagnostics` says how the lighting is doing where it
  applies: a selected light's shadow tier, slot and pool on its card, what a
  baked light or probe volume became at the last cook, unshadowed lights and
  a stale baked preview as problems, and `view.baked_lighting` /
  `view.rerender_shadows` as view actions. F (`view.frame_selection`) frames
  what is selected through `viewport/CameraFraming`. `view.zone_graph` draws a
  world's docks and links between its zones' centres over the views
  (`document/ZoneGraph`, `render/ZoneGraphRenderer`), coloured by validation.
  A tool declares what it consumes (`ITool::Resources`), and the cartridge
  follows the tool in hand's primary role. Cook, play and
  stop are the `transport.*` actions the rail's transport shows.
  Settings only that tool acts on are members on the tool; genuinely shared
  authoring state (the grid, the active material) goes through `ToolContext`.
  A tool with sub-modes exposes them as variants (`GetVariants`,
  `GetActiveVariant`, `SelectVariant`): a label and an icon each, addressed by
  index, resolved by the tool against whatever owns the mode (the select
  tool's is `MeshEditService`'s element kind, the brush tool's its own
  primitive). The tool wheel shows them as a fan outside its rim while the tool is
  hot and the station shows the active one; neither learns the type behind them.
- An undo-able edit: implement `ICommand` next to its domain, run it through the
  `CommandStack`.
- An operation a person can invoke: define it in the `ActionCatalog` (its id,
  label, category and default chords -- data, no callback) and claim it in the
  `ActionContext` of whatever performs it (`OfferAction` does both). The level
  workspace's own are offered in `LevelWorkspace::OfferDocumentActions` and by
  each verb source (`ElementVerbs`, `EntityVerbs`, `FaceUvSource`,
  `ManipulationActions`); the operations every workspace shares (undo, redo, save all) are Kyusu's, in
  `KyusuApp::DefineApplicationActions`, and Save is each workspace's own
  (`SaveAction()`). Kyusu puts the active workspace's context in play in its
  window, so a chord, the hatch, the console (every action is a console
  command of its id) and the palette all reach one table, and a chord belongs to one action whoever
  performs it. Tool activation is generated from the registry, under
  `tool.<id>` (`OfferToolActions`). Any action is rebindable from `keybinds.json`. A held key is
  owned by a `RadialMenuSession` rather than an action handler, which fires on
  presses; its chord is still the catalog's (`tool.wheel`, `gizmo.wheel`). There is
  one radial-menu mechanism (`RadialMenuMath`, `RadialMenuSession`, `FaceOf`
  for what an open wheel shows, and `RadialMenuScreen`, which draws it on the
  window's overlay surface) over `IRadialMenuModel`; the tools are one model
  (`tool.wheel`, `ToolRegistryMenuModel`), the gizmo modes another
  (`gizmo.wheel`, `TransformModeMenuModel` over the `TransformModeItems`
  table the Transform actions read too), and what the pointer is on a third
  (`context.wheel`, Space, `actions/ContextMenuModel`): as it opens the
  workspace aims at what is under the pointer (`LevelWorkspace::AimAt` selects
  it), and the wheel offers that selection's choices as fans with the one in
  effect marked, its enabled actions, and More... (`selection.details`, the
  full sheet), with its values read out in the hub (`IRadialMenuModel::Summary`).
  An entity reference is read out as its target but is never a fan: what it
  may name is a filtered list across the world, so it is picked on the sheet
  that More... opens. A wheel of words is sized by `RadialMenu::Proportions`. An open wheel is
  modal, which is what keeps the others closed. A wheel may instead open on a
  click and be chosen from by the next one (`RadialMenuGesture::Clicked`): the
  shell runs the Shelf's tile and NEW wheels so, each on a router of its own.
  A wheel's screen is open only while its wheel is up.
- A handle on a level object: for one number a component's field holds, a row in
  `workspace/PropertyHandles`'s rule table (component, field, and the function
  that puts it in the world as a `HandleShape`), edited through the component
  property source; a field its component's adapter does not show
  (`IEditorComponentAdapter::ShowsField`) has no handle. For a shape the fields
  alone do not give, the adapter's `Handles`, as a collider's radius and ends
  are (`authoring/ColliderHandles`). Either way `common/handles/ValueHandles`
  runs the drag, and the marks go in the overlay's `Handles`, which no tool
  writes.
- A point on a level object that is dragged through the world: a `PointEditTarget` in the
  adapter's `ViewportAffordanceOutput`, beside its boxes and rectangles.
  `editmodes/PointDrag` runs it for every component. A tool that draws such a component answers
  `ITool::Gizmo` with `ToolGizmo::ComponentHandles`, so they stay in reach while it is in hand.
  `PickLines` make what an adapter strokes clickable.
- A handle in another workspace: a `ValueHandles` given the views it shows in
  and the handles there are now, whose `Publish` returns each view's marks and
  whose `OnInput` joins the workspace's router. A new way of laying a number out
  in the world is a struct in `common/handles/HandleShapes`, added to
  `HandleShape`.
- A viewport visual: a render feature/pass in `level_editor/src/render/`, added in
  `LevelWorkspace::BuildViewportRendering`. A tool's world strokes go through
  `EditorOverlayState` (segments, dials, the drag readout), drawn into each view
  by `AnnotationStrokeRenderer`; what sits at a point (labels, handles, buttons,
  a dial's knob) becomes a `ViewMark` the views document places.
- A scripted walkthrough: `input.pointer`, `input.key`, `input.button` and
  `input.drop` push platform events at a named frame, so an unattended run can
  hold a wheel open, click a view or drop a file before `render.screenshot`
  (or `editor.window.screenshot`) captures it.
- What a file carried off the Shelf means over a workspace's content:
  `IWorkspace::DropAsset`. What it can make new: its kind's `Creates`, the
  same definitions its workspace offers.
- A tunable: a cvar registered where it is read (see `editor.cull_backfaces` in
  `EditorRenderFeature::RegisterCVars`).
- A workspace: a library under `editor/<name>/` linking `editor_common`, with
  an `IWorkspace` that exposes the facets it has (documents, operation,
  selection, resources, explorers, timeline, view) and shows its content on
  the window's content surface, and one row in
  `editor/kyusu/src/app/WorkspaceKinds.cpp` that constructs it with exactly
  the services it needs. It never includes another workspace's headers or the
  shell.
- An instrument or a placement rule: the shell's (`common/src/shell/` and
  `editor/ui/shell.rml`), fed by a facet. A workspace never names a screen
  position.
