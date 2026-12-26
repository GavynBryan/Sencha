# Animation Workspace

The animation workspace is being built alongside the data-driven runtime. Its
current surface auditions cooked skinned meshes and clips, simulates rigs under
scenarios, edits request schemas and selectors, authors clip events, edits flow
structure and bone masks, and previews blends: the viewport shows the runtime's
own pose pass, with blend inspection, blendspaces and a blend A/B recorder.

## Content audition

Open the Animation workspace in Kyusu (`workspace.open.animation`, or the tab
strip's +). `animation.audition asset://...skmesh [asset://...sanim]` selects
initial content, from the console or a startup script.

For the repository's two-joint fixture:

```text
kyusu --project test/fixtures/content/animation_preview.senchaproj +workspace.open.animation +animation.audition asset://meshes/dev/golden_rig.skmesh asset://meshes/dev/golden_rig.sanim
```

The left pane selects meshes, skeletons, clips, and a material override. A mesh
selects its own skeleton. Selecting a skeleton directly removes the mesh; the
hierarchy remains inspectable. Incompatible clips are rejected without replacing
the previous valid selection. The viewport uses the runtime sampler, palette
builder, compute skinning pass, and forward material pass. Drag to orbit, scroll
to zoom, and use Frame mesh to restore framing.

The bottom timeline offers play/pause, restart, previous/next fixed tick, speed,
looping, and normalized-time inspection. Playback uses 60 Hz ticks. Clip endings
fall on the first tick at or beyond their duration; a non-looping clip samples its
exact final pose. Inspection pauses playback and samples a scratch pose without
changing the playback tick. Return to playback tick restores that pose; Play
continues from that tick. No audition operation emits an authored verb, modifies
gameplay state, or dirties a content asset.

The right pane reports the selected dependency paths, skeleton joints, and load
errors. Material selection applies one preview override across mesh sections.
Asset values are captured on selection; skeletal-content hot reload is not yet
implemented. Refresh asset list enumerates the mounted registry, not the disk.

## Request schema authoring

A request schema opens as a sheet from the Content explorer or the document
dial, as every animation document does; the fixture project includes
`asset://animation/requests.sdata`. `animation.request_schema` is registered
with the structured-data asset pipeline, and the Data workspace shows the same
sheet (`AnimationRequestSchemaAuthoring`): intent tags, and up to four named
parameters of kind float, int, bool or tag, counted against that budget, which
stops offering more once it is spent. Duplicates, invalid value kinds and
capacity violations report their precise field paths. Names remain text in the
asset; no runtime tag IDs are persisted. Unknown fields are retained and
diagnosed, not silently discarded.

Each edit runs in the document's own transaction; Escape and focus loss cancel
an unfinished one. Undo, redo and Save are the shell's. Open documents keep
independent history, and choosing one does not change the preview subject or
time. Closing with unsaved changes asks whether to save.

The schema is the request contract only; issuing and cancelling requests
against a rig is the Requests lens. Preview clip selections remain transient
and do not dirty documents.

## Rig simulation under a scenario

Pick an `animation.rig` from the Rigs explorer (R), or the rig cartridge. The rig is simulated in an
isolated preview World at the scenario's fixed tick rate, using the runtime's
own binding, fact gathering, derivations and request lifecycle. The editor
replaces only gameplay: each gathered fact reads a scenario-owned input, and
named scenario participants issue requests through the normal request API.
The session runs on the shared preview clock (`docs/editor/fixed-tick-preview.md`):
stepping, playing at a speed, rewinding by replay and branching the scenario.

- The **Facts** lens's card (`AnimationFactProperties`) lists every slot of
  the bound layout. Gathered facts take typed inputs (bool, float, int, tag by
  name), each a recorded scenario edit on the next tick, and Clear; derived
  facts are read-only and show their derivation, and the card says whether
  derived facts are exact or still warming up toward the rig's horizon. While
  paused, a fact's tooltip gives its value on the next tick, from a disposable
  evaluation of the edits scheduled for it. *Plot* puts one fact's history
  along the deck.
- The **Requests** lens's card (`AnimationRequestProperties`) drafts a request
  from the rig's request schema (source, intent, lifetime, layers, typed
  parameters) and issues it on the next tick, lists the live records with age,
  primary-record status, cancel reason and retained tail, each with Cancel for
  a reason, and reports capacity refusals, supersession and impulse
  deduplication on the last tick. On the simulation clock the deck's lane
  shows each request for as long as it lived.
- The tape deck plays, pauses, steps and restarts the simulation. Speed
  changes how quickly fixed ticks are scheduled, never their length. Scrubbing
  back inspects a recorded tick; Live returns to the running one.
- The rig's bind diagnostics and the scenario's located problems are the
  shell's problems (`AnimationRigProblems`): each reveals the document it was
  found in as a sheet. The entity's decision log is on the Rules card's
  details, and what is unsaved is the document dial's and the cartridge's.

Every live edit is recorded into the working scenario on the next tick, so the
live session and a replay of the saved scenario run the same code on the same
ticks. Acting at a tick the scenario has already scripted past drops the later
actions (a new branch); further edits made while paused on that tick join the
same branch. **Save scenario** writes an editor-only sidecar beside
the rig's source, `<rig>.sanimscenario`; the asset scanner does not register it,
and nothing in the preview writes the rig or its schemas. Opening a rig restores
its sidecar when one exists.

A preview World knows the names the game will: the game module's own, when its
vocabulary hook is loaded, and every name the project's
`gameplay.tag_declarations` assets list, which the runtime registers when
content loads. A scenario may also list `declared_tags` as preview fixtures for
names a module would declare when none is loaded; they are registered only in
the preview World, and **Rig and scenario** adds and removes them (the session
replays to the current tick under the new names). Nothing a scenario names is
registered on its behalf: an unknown fact, intent, parameter or tag is a
located problem.

**New rig** in the same panel starts a rig from a name, a tier and the clips it
plays, ticked in order. It writes `animation/<name>/` into the project's first
content root -- a behavior set, a slot map, a request schema, selectors for the
selector tiers, the rig, a tag declaration listing every name the rig uses, and
its scenario -- and opens it ready to play. The tiers:

- *Prop*: the first clip idles, each other clip plays while a request of its
  name (`Anim.<Clip>`) is held. Doors, machinery.
- *Simple*: rules over the engine's facts. The first clip idles, the second
  plays while `Speed` is above 0.1, and the rest are actions a request plays
  through once. Most enemies.
- *Character*: Simple's idle and locomotion, and an upper-body layer masked
  from a chosen joint that plays the actions over them, shown only while one is
  requested.

The skeleton is the clips' own; clips of different skeletons cannot share a
rig. It never overwrites.

The engine's own content root is mounted under the project's, as at runtime,
so a rig may extend `asset://animation/engine.facts.sdata`.

The fixture project ships `asset://animation/hero.rig.sdata` with a
landing-and-reload scenario beside it:

```text
kyusu --project test/fixtures/content/animation_preview.senchaproj +workspace.open.animation
```

## Selection: rules, behaviors, slot maps, decisions

With a rig open, each simulated tick runs the runtime's selection and content
resolution and records why every rule did or did not win.

The **Rules** lens (the station at the bottom left; Events is the other lens)
puts all of it on the card, `AnimationRuleProperties`:

- With no rule picked, a layer's flattened selector in evaluation order, each
  rule with its verdict on the inspected tick -- winner (entered or stayed), a
  failed row with the value it read, cooldown, blocked by latch, blocked by
  hold, or not reached. While paused, *Next tick* explains the next tick from
  disposable copies, so an edited fact or rule shows its effect before time
  moves.
- *Inspect* on a rule shows its band, enter and stay (read from where each row
  was authored, however deeply it was delegated), hold and cooldown, where it
  was authored (*Edit* opens that selector as a sheet, below), the behavior it
  selects with that behavior's policy (kind, blend, latch and what may
  interrupt it, late join, entered and exited events), the slot rows that
  resolve the behavior with which layer is playing each now (*Audition*,
  *Edit*), and the other rules that select it. Escape goes back to the list.
- A selector or slot map document is a sheet whose conditions read as they
  do on the card ("Speed > 2.2"): *Add condition* adds a test of a fact or
  request the project's schemas declare, or of time in behavior; *Or* widens a
  row into an any-of group; a test's fact, intent and parameter are chosen
  among the declared ones; and a rule's stay starts as a copy of its enter.
  The Data workspace shows the same sheet.
- The card's details are the inspected tick: each layer's winner, latch,
  content and time, and the decision records written on it.
- On the simulation clock the deck shows a lane for the layer: one span per
  stretch a rule held, picked to inspect that rule. Inspecting history never
  changes the live session.

Picking a rule, a slot row or a span moves one shared
navigation state and nothing else. Valid edits to any open animation document
reach the running preview as soon as they are committed (and on undo or redo);
an invalid working edit leaves the preview on the last valid version and says
so. Only Save writes the file.

The fixture rig carries a locomotion selector with a stay-hysteresis sprint,
a latched landing and a request-latched reload. Its content is the fixture's one
cooked clip on every row, so the rules and decisions change visibly while the
pose does not; `AnimationSelectionEditingTests.cpp` covers content switching
headlessly.

Not yet: tag-set (tag container) inputs, selectors and content resolution,
recorded-tick inspection without replay, and loading a project's module
vocabulary. `AnimationPreviewSessionTests.cpp` covers the session headlessly:
next-tick application, derived history, capacity/primary/retention, exact
replay of a saved take, branching, unknown names, and asset immutability.

## Clip events

A clip cooked from a mesh source (`asset://<source>#anim:<clip>`) carries
events: timeline marks that invoke authored bindings. They are authored in the
source's import sidecar, `<source>.meta`, because the cooked clip is rebuilt
from the source on every import; the cook copies them into `.sanim`. A clip's
events document reads the whole sidecar, edits that clip's entry, and writes
every other clip's entry back as it found it.

- The auditioned clip's events are marks on the tape deck: circles are
  cosmetic events, diamonds gameplay events. **E** adds one at the playhead,
  a click picks it, a drag moves it, Delete removes it. A drag is one undo
  step and the preview plays the marker's new time once it is released;
  Escape, focus loss or hiding the workspace cancel it and put the marker
  back. The events document sits on the dial as "<clip> events", and Ctrl+S
  saves it while its card is up.
- The event card (`AnimationEventProperties`) edits name, normalized time,
  scope and a cosmetic event's own weight threshold, then the binding: choose
  one of the rig's bindings, open the file that declares it, or create one from
  any declared verb (each argument becomes an input of its name, for you to
  narrow). Each input the binding takes gets a field typed by the argument it
  fills, names every argument it fills, and is checked against all of them
  with the rig binding's own conversion; a missing one can be supplied and a
  stray one removed. The verb's contract is shown beside it.
- Valid working events reach the preview at once through the production rig
  binding; invalid ones leave it on the last valid events, and say why. Only
  Save writes the sidecar, and it refuses a sidecar changed on disk.
- The Events card's details (`AnimationAdmissionProperties`) show the latest
  crossings and lifecycle events the simulation produced, with what each
  binding answered: accepted, unavailable, unresolved,
  invalid arguments, stale, or refused past capacity, and suppressed or
  skipped crossings that were never offered. The preview runs no game: a verb
  answers Unavailable unless a recorder stands behind it, and a recorder's
  accepted invocations are listed as a recorder's, with their argument values.
  The preview's role (authority or client) decides whether gameplay events
  are produced at all. Role and recorders are scenario state, saved with it;
  changing either replays to the current tick.
- A rig names the `authored.bindings` files its events draw from in its
  `bindings` list. Bindings resolve by key when the rig binds; nothing holds a
  verb id or a compiled binding across a reload, so an edited, reordered or
  removed binding takes effect on the next tick.
- Behaviors may declare `on_entered` and `on_exited` bindings, handed the
  behavior's tag as their `behavior` input. The Behavior panel shows them and
  whether they resolved; they are edited in the behavior set (Data Editor).

When the project has a game module, the editor loads it for its vocabulary hook
only -- the verbs and tags the project declares reach each preview World -- and
never starts it.

`AnimationEventPreviewTests.cpp`, `AnimationEventEditingTests.cpp` and
`AnimationClipEventsDocumentTests.cpp` cover these headlessly: admissions with
and without recorders, role, replay, audition isolation, binding removal and
restore, marker placement through admission, drag cancel, binding creation, and
per-destination input checks.

## Flows, layers and masks

A slot row may play a flow (`animation.flow`) instead of a clip: forward-only
sections, each a clip or a slot resolved when the section is entered, that loop
while a predicate holds or as many times as a request parameter says, branch to
a later section, and go to one cancel section at once or at the section's end.

- The **Flow** lens's card (`AnimationFlowProperties`) shows the flow a layer
  plays on the inspected tick, the section it is in and how far, the loop
  pass, where a cancel goes, and how each section is left. On the simulation
  clock the deck's lane runs the sections the layer played, one span per pass.
  *Edit* opens the flow as a sheet (`AnimationFlowAuthoring`): its loop and
  branch conditions read and add as every condition does, a branch names only
  a later section, a count loop's intent and parameter are chosen among the
  declared ones, a move that would turn a branch backward is refused, a removed
  section takes its branches and the cancel with it, and changing a loop's
  kind drops what the old kind needed. The Data workspace shows the same sheet.
- The **Layers** lens's card (`AnimationLayerProperties`) lists the rig's
  layers with mode, weight on the inspected tick, mask size and what each
  plays, with Mute and Solo, which change only what the stage shows; the
  simulation, its events and the rig are untouched. The stage composes every
  shown layer: override layers blend toward their pose over their mask,
  additive layers add what their clip changed from its first frame, each at
  its weight. *Inspect* adds where the weight came from (a weight rule, or the
  rig's constant) and the mask's steps in order, each removable, with Clear
  Mask; each is one undo step on the rig document. The first layer is always
  unmasked. On the simulation clock the deck shows what won each layer, a
  lane per layer.
- A joint picked on the stage or in the Skeleton explorer (J) gets the bone
  card: the layers covering it and the steps that add it to the selected
  layer's mask or take it out, with or without everything below. Joints are
  named as the skeleton names them, so an unknown or ambiguous joint is a
  located problem.

A selector rule can result in a layer weight, a constant or a float fact,
instead of a behavior; the first weight rule to pass weights its layer.

The fixture project carries the six flow shapes the architecture was checked
against, under `asset://animation/examples/`, each a rig with a runnable
scenario: pump reload (inserts until fire cancels at once), melee combo
(advanced by a superseding request), charge attack (hold while held, release
variant by parameter), draw and fire (masked upper layer over walking), ledge
climb (a failed climb drops through the cancel section) and door (a fixed
request swings it; a fact rests it). `AnimationFlowExamplesTests.cpp` runs each
through the asset pipeline and checks its sections and ticks;
`AnimationLayerEditingTests.cpp` and `AnimationLayerDisplayTests.cpp` cover the
mask and flow edits and the composed layers headlessly.

Not yet: section events on the event timeline.

## Blends and blendspaces

The viewport shows the pose the runtime's pose pass made for the simulated
subject, not a preview composition: the same pass a game runs after movement.
A change to what a layer plays blends by the destination behavior's policy, or
by a pairwise override in an `animation.blend_overrides` asset the rig lists:
snap, crossfade (the outgoing playback stays alive beside the incoming one), or
inertialize (the default: each joint's offset and velocity from what was shown
decays to rest along a quintic, and a change mid-decay folds into it). A
behavior whose blend carries phase starts where the one it replaces had got to
in its sync group.

- The **Blends** lens's card (`AnimationBlendProperties`) shows each layer's
  blend in progress -- a crossfade's source and progress, an
  inertialization's progress and remaining offset -- the blendspace the
  selected layer plays (where its axes' facts put it, its phase, each sample's
  weight), and the recent blend records (mode, duration, the offset it began
  from, whether an override chose it). On the simulation clock the deck's lane
  shows each blend as long as it ran.
- While Blends is the lens, the blendspace is a pad over the stage
  (`presenters/PlanePad`): samples on their axes sized by weight, and the
  point the facts put it at. Dragging the point sets the axes' facts for the
  next tick, as a recorded live edit, never an asset change.
- The card's details are the bound overrides against
  `anim.blend.override_cap`, and **A/B**: *Record A* takes the simulation's
  pose on every kept tick with the scenario as written. Edit a blend, then
  *Replay B against A*: the scenario runs again from tick 0 with the same
  inputs, clock, seed and start pose, and the two compare tick by tick, with
  where the worst residual fell. A is drawn as a ghost. Takes of different
  scenarios are refused rather than compared.
- Inspecting a recorded tick (scrubbing the deck) shows the pose the pass
  made then.

The fixture examples include `moving`: a blendspace on Speed entered with
carried phase and an inertialized change, and an override that crossfades back
to idle.

Not yet: a blendspace or blend override pane (they edit in Data Editor), and
per-layer ghosts.

## Two machines: the session lab

**Session Lab** (`animation.run.lab`, a sheet: `AnimationLabProperties`) runs
the working scenario on an authority, and on a client
that gets the authority's requests only as snapshot bytes. Those bytes go
through the production change store, snapshot writer and applier, request codec
and prediction journal, across a link with a join tick, a latency in ticks and a
loss rate. The loss rate drops a fixed pattern of snapshots, so a run repeats.
The sheet's first line always says which machine is which, and that facts
are synthetic scenario inputs on both.

Both machines read the same scenario facts on the same ticks, standing in for
replicated gameplay; only requests cross the link, and the client hears nothing
before its join tick. The client shares the authority's clock: latency is
modelled by when snapshots are delivered, not by a clock offset, and
acknowledgements return at once.

- **Client guesses** inject a request the client predicts on a tick, plus the
  tick the authority decides the command behind it, confirming or refusing it.
- While the sheet is up the deck runs the lab's clock instead of the
  preview's: an Agreement lane marks where the client plays what the authority
  does (behavior, content, time, flow section), where it does not, and before
  the client joined, and a Residual lane plots the client's pose against the
  authority's. The preview's transport rests meanwhile.
- **What the joiner received** lists the requests of the client's first
  snapshot with their anchors and tails. Scrubbing the deck, picking a span or
  setting the tick lays the two machines' layers, sections, requests (guesses
  marked) and decisions side by side.

`AnimationSessionLab` is the headless model; `test/editor/AnimationSessionLabTests.cpp`
covers a late join over a lossy link on the `pump_reload` example, a refused
guess, repeatability and the sheet.

Not yet: the client's pose drawn as a ghost in the viewport.

## Root motion

A clip carries the character when its source's sidecar asks for root motion
and a behavior flagged `root_motion` plays it on the base layer. A scenario
with a `movement` block puts the character on a floor and runs the game's
movement pipeline and mover after content resolves, so the clip carries it
and a wall can stop it.

- The **Root motion** lens's card (`AnimationRootMotionProperties`) toggles
  *Move the character* and edits the walls: add one ahead, set its centre and
  half size, or remove it. Each change replays the scenario to the current
  tick. It names the base layer's clip, whether it carries the character, and
  where along its root curve it is (right, back, turn), and totals the
  distance carried against the distance achieved, naming the ticks a wall cut
  short. On the simulation clock the deck plots both per tick, carried above
  achieved.
- The stage's path draws the character's path on the floor, each move a
  collision cut short (red, where it would have gone), and the walls. The
  character is drawn where it stands.

`test/editor/AnimationRootMotionPreviewTests.cpp` covers a carried character, a
wall stopping it, movement as scenario state, the travel lanes and the card.

## A character's body

The **Body** lens makes and edits the rig's anatomy on the character: ghosts guessed from the mesh, parts and joints dragged on
the stage, and a card in plain words. What each mark is and what is written is in
[docs/editor/animation-workspace.md](../../docs/editor/animation-workspace.md), "The Body lens".

| File, in `src/authoring/` | Owns |
| --- | --- |
| `AnatomySubject` | Which character: the rig's anatomy document, its skeleton, mesh and clips, and the fits, worked out again only when one of them changes |
| `AnatomyFit`, `AnatomyFolding`, `AnatomyBends`, `AnatomyCharacter` | The guess: parts from flesh, joints from clips. Values in, values out |
| `AnatomyNames`, `AnatomyNamesByPlace` | What a part is called, and how that is said |
| `AnatomyReading` | What the document says beside the guess: ghosts, parts still as guessed, problems |
| `AnatomyChanges`, `AnatomyActs`, `AnatomyMirror` | A body in, the changed body out. An act is a change with the other side following |
| `AnatomyWriting` | A changed body written into the document as the least that says it, a variant's patch included |
| `AnatomyEditing` | The one edit open at a time: begin, preview, commit or cancel, and the step that makes the first file |
| `AnatomyStageTool`, `AnatomyHandles`, `AnatomyHangDrag`, `AnatomyDrawing` | What the stage draws and what the pointer does to it |
| `AnatomyLens`, `AnatomyBodyProperties`, `AnatomyPartProperties` | The two cards |

A tool on the stage is an `IAnimationStageTool`: the blendspace's pad is one and the body's is another. `AnimationStage` gives it
the pointer first and orbits with what it leaves. `AnimationLenses` is the table of lenses, with what each shows and which
document it edits; a new lens is a row there.

## Documents, undo and saving

An animation document opens from the **Rigs** explorer (R) onto the card, as
the same schema-laid sheet the Data workspace shows (`data/DataProperties`),
and every open document is on the document dial. Closing one with unsaved
changes (Ctrl+W) asks Save, Discard or Cancel. Every field of a rig, behavior
set, slot map, selector, flow, blendspace, blend overrides, fact or request
schema, bindings file and tag declaration is editable there; the purpose-built
views are the richer ones of the same documents. **New Animation Document**
(Ctrl+N) creates any of those types through the same creation card Data uses
(`data/DataCreation`).

A name content introduces as a gameplay tag -- a new behavior, intent or
layer -- fails the rig's binding until something declares it. One problem
lists those names and reveals the stage card, where **Declare Names Beside the
Rig** adds them to the rig's
tag declarations as one undo step there; working declarations reach the
preview before they are saved.

Undo and redo take the newest step across every open document and clip's
events, whichever the author is looking at, and bring its document forward.
Any interaction still open is cancelled first; switching documents commits it.
Only a committed version reaches the preview, never an edit in progress. An
edit to an asset the preview has not loaded yet -- a selector edited before
the rig names it -- reaches the preview once something loads it.

**Save all** (Changes tab, the File menu and the exit prompt) saves every
changed document it can and holds back each whose file changed on disk since
it was read. Each held-back file is settled with **Keep mine**, which writes
the working version over it, or **Take the file's**, which adopts the file's
version as an undo step. Keeping a clip's events re-reads the sidecar first,
so another clip's change there survives. Closing the editor with unsaved
documents asks first.

The journal, save report, document tabs and exit prompt are the shared document
layer in `editor/common` (`documents/`, `data/DataDocumentSet.h`), the same one
Data Editor uses; clip events join it as `AnimationClipEventsSet`.

## Qualification

- **Scenario Batch** (`animation.run.batch`, a sheet:
  `AnimationScenarioBatchProperties`) runs every saved scenario in the project
  -- each under its own rig, or all under the open rig -- twice from tick 0,
  in a session of its own. A scenario fails on an error or a second run that differs from the
  first, and warns on a warning or a request no layer played.
- **Clip Player Migration** (`animation.run.migration`, a sheet:
  `AnimationMigrationProperties`) finds scenes that still name the retired
  clip player and turns each into a one-layer rig that plays the clip as the
  player did.
- The stage card's details (`AnimationRigReportProperties`) show the open
  rig's risk measures, the previewed entity's footprint and its unplayed
  requests -- what `anim.risk` reports in a game.
- **Recorded Decisions** (`animation.run.recording`, a sheet:
  `AnimationRecordingProperties`) reads a recording of play
  ([docs/gameplay/play-recordings.md](../../docs/gameplay/play-recordings.md)):
  the decisions of each rig `anim.trace` followed, filtered by what they say,
  and how many went unrecorded.

The runtime side of these is described in
[docs/gameplay/animation.md](../../docs/gameplay/animation.md).

## Ownership

`animation_authoring` is a GUI-independent library. `AnimationPreviewWorkspace`
is its composition root: it holds the parts below, in destruction-safe order,
and runs only the operations that span them (opening or creating a rig,
migrating clip players, the scenario batch, advancing the clocks, extracting
the viewport).

| Part | Owns |
| --- | --- |
| `AnimationContentTags` | Declared tag names, unsaved declarations included, and the vocabulary hook. |
| `DocumentSourceSet`, `DataDocumentSet`, `AnimationClipEventsSet` | Open documents, the one journal, saves and conflicts. |
| `AnimationContentLists` | The project's assets by kind and data subtype. |
| `AnimationAuditionSelection` | The auditioned mesh, skeleton, clip and material, their leases and `AnimationClipPreviewSession`. |
| `AnimationViewportExtraction` | The `AnimationPreviewScene`, display modes and ghost; it reads clocks and never advances them. |
| `AnimationRigScenario` | The rig under simulation: `AnimationPreviewSession` (World, fixed clock, history), its scenario sidecar and navigation. |
| `AnimationTakeComparison`, `AnimationLabRun`, `AnimationClipPlayerScan` | Take A and its replay, the session lab, and scenes still naming the clip player. |

Document edits that touch the rig (`AnimationRigDocumentEdits.h`) are free
functions over the document set. A panel takes the parts it uses; one that
spans many parts or runs a cross-part operation takes the workspace. The
rendering feature consumes the extracted scene, never a simulation World. The
application removes its render features before destroying the asset stack. No
game module is activated during content audition.

Playback tests in `test/editor/AnimationClipPreviewSessionTests.cpp` exercise the
production sampler without graphics. `AnimRequestSchemaTests.cpp` covers the
schema compiler, diagnostics and document transactions; `AnimRequestSchemaAssetTests.cpp`
covers loading through the headless runtime asset composition.

## Remaining paired runtime/editor stages

The runtime these build is specified by
[docs/plans/animation-runtime.md](../../docs/plans/animation-runtime.md), and
the staging by [docs/plans/animation-authoring.md](../../docs/plans/animation-authoring.md).
These are required implementation work, not capabilities of the current editor:

1. Tag-set scenario inputs and the predicate text form.
2. Purpose-built panes beyond the Document panel's form: a behavior policy
   inspector linked to every rule and row that reaches it, a slot map view of
   overlay precedence, a blendspace layout editor, and fact derivations with
   their dependencies. Lifecycle bindings edited in their owning inspector.
3. Event marks drawn on the shared timeline beside sections and requests.
4. Fading a layer's weight over time rather than stepping it.
5. The take-A ghost drawn where the character stood, and a composed-motion
   view beside requested and achieved.
6. Picking up edits made to open documents by another editor, before save.

Selection remains facts + requests -> selectors -> behaviors -> slot maps ->
content. There is no animation transition graph. Shipping gameplay receives
animation output only through the authored API; editor inspection is not a new
gameplay dependency.
