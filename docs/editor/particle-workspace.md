# The particle workspace (Hoshi)

Kyusu's particle workspace (`editor/particle_editor/`) authors `particle.effect`
data assets. Designers know it as **Hoshi**: that is its tab's name and nothing
else, since every type behind it is named for what it does. It opens a `.sdata`
of subtype `particle.effect` (its row in `editor/kyusu/src/app/WorkspaceKinds.cpp`)
and makes new ones (`particles.new`). Effects are ordinary data documents in the
session's `DataDocumentStore`, so the Data workspace and Hoshi showing one file
edit one document, and every edit is a step of the shared journal. What an
effect means at run time is `docs/gameplay/particles.md`; the runtime it plays
on is `docs/particles/runtime.md`.

## Two libraries

- `particle_authoring` is GUI-free and is what the editor tests link: the
  emitter edits, `ParticleEffectWorkbench` (the open effect and its selected
  emitter), `ParticleLifeCurves` (the curve lanes' model), the preview
  (`ParticlePreviewSession`, `ParticlePreviewControls`, `ParticlePreviewMarks`),
  the explorers' outlines and the subtype's authoring.
- `particle_editor` is `ParticleWorkspace`, the `IWorkspace` Kyusu builds, and
  `ParticlePreviewRenderFeature`, the preview's picture.

## Emitters, keys and selection

Each emitter may carry a `key` (`DataFieldKind::StableKey`), which the schema
reads as optional, so effects written before it load unchanged. Selection holds
an emitter by its key, so it follows the emitter through a reorder and an undo.
`ParticleEffectWorkbench::Edit` keys every keyless emitter in the same step as
the edit it applies, before applying it, so an effect written by hand gains its
keys the first time Hoshi changes it, and undoing that change takes them away
again; while an emitter has no key the selection holds it by its place. Because
the emitters list now has exactly one `StableKey` member, an effect that composes
from another (`extends`, `includes`) merges emitters by key
(`docs/assets/composition.md`).

Adding (a small burst of sparks, `NewParticleEmitter`, after the selected
emitter), duplicating (keyed afresh, under the same name), removing and moving
an emitter one place earlier or later are the data arrays' own verbs
(`data/DataArrayEdit`), the ones the Data workspace's sheet offers, made through
`ParticleEffectWorkbench::EditEmitters`, which keys the emitters first as `Edit`
does, so the selection follows the edit. Enabling or disabling is
`ParticleEmitterEdits`' own. Each is one step through the workbench; a refused one
is none. The verbs say what they came to (`DataArrayEditResult`: applied, full, or
no element there), and `EditEmitters` adds what stops it before them
(`EmitterEditResult`: no effect open, no schema), so Hoshi's note for a refused
add, duplicate or removal names its own reason (`EmitterEditRefusalText`). The
schema's `emitters` field holds at most `kMaxParticleEmitters` (8)
(`MaxElements`), so adding or duplicating past it is refused, by Hoshi with that
limit as the note and by the data sheet, which offers neither verb on a full list.

**Enabled.** An emitter's `enabled` flag, default true, is authored data the
game honours too: a disabled emitter is checked like any other and kept in its
place, so the emitters after it keep their index and their particles' seeds, and
it spawns nothing. The Emitters explorer (E) shows each emitter with an eye that
turns it on and off.

## The card

With an emitter selected the card is that emitter, docked at the window's side
so the preview stays in view: `DataProperties` scoped to its path through the
generic data sheet, so every plain field is edited the way every data
document's is. A dragged number previews inside the document's open edit and is
one step when let go; Escape, a lost focus, a hidden tab and a closing document
cancel it (`Interrupt`). The emitter's name is the card's title and renames it.
Duplicate, Delete and the two moves (Ctrl+D, Delete, Alt+Up, Alt+Down) are
workspace actions in the palette, never a row of buttons under the card.

`ParticleSubtypeAuthoring` makes the fields read as what they are, wherever the
document is shown: grouped as a designer looks for them (Emission, which starts
open, then Spawn, Motion, Collision, Over life and Look, closed), a sphere's
radius only on a sphere, a cone's angle only on a cone, sorting only on an
emitter that is not wholly additive, and the blend labelled as alpha to
additive. Motion holds wind and turbulence, the turbulence's frequency only once
it has turbulence. Collision starts with Collides; what it does on contact,
whether it hits characters, its rays per frame, what it does out of rays, its
contact effect and its contact mark show only once it collides, bounciness,
friction and bounces per frame only while it bounces, and the contact chance
only with a contact effect or mark. Look starts with what the emitter is drawn
as (quads, a ribbon or meshes); the mesh and its orientation show only for
meshes; the facing, the flipbook and sorting only for quads; the stretch and
longest stretch only when a quad faces its velocity; the blend and the opacity
over life for anything but meshes, which are solid; and rotation and spin only
for something that turns (a quad facing the camera or lying flat, or a mesh;
never a ribbon). The mesh is an asset field filtered to static meshes, picked
from the Shelf like the texture. The contact effect and the contact mark are
data asset fields, picked from the Shelf like any other reference to a
`particle.effect` or a `decal.mark`. Every label is the schema's designer term
with its summary as the tooltip. Which fields apply is not Hoshi's to decide: it
asks `ParticleEmitterFieldUse` and `ParticleEffectFieldUse`, the table the
compiler's refusals read (`docs/gameplay/particles.md`, "Authoring an effect").
Nor is whether a value that does not apply matters: a field that does not apply
shows only while the compiler refuses what it holds
(`IsParticleEmitterValueRefused`, the compiler's own check), so the refusal has
a row to stand beside and to be fixed from. Anything else stays hidden: an inert
value (a mesh's opacity over life that stays solid, a ribbon's rotation of
nothing) changes nothing, and an idle one (a collision setting while the emitter
does not collide) is kept for when it applies again. A curve key's colour is a
colour field (the schema's `color` widget hint). Hoshi registers it with
`ParticleCurveFields::InLanes`, so the curves over life are left out of the card
(the lanes edit them; a picked key's numbers are the card's Curve key section);
the Data workspace shows them as fields.

What can be done about a row sits at its right end, as every sheet's does
(`OfferedVerbs` in `presenters/PropertySheet`): a list's or record's add as a
plus, a field that may be left out returned to its default by a cross, a list
element's other verbs (duplicate, move earlier, move later) gathered under one
control and its cross deleting it.

With no emitter selected the card is the effect as the data sheet lays it out,
its own settings in a Level of detail group beside the emitters: when unseen, the
far distance, and the far rate only once there is a far distance.
How the preview plays and what its last tick did are the selection's details
(DETAILS), so the card holds only what is authored.

## Curves

The selected emitter's size, opacity and colour over life are lanes over the
preview's top left (`ParticleLifeCurves`, drawn by `presenters/CurveLanes`), one
for each curve the card would offer (`IsParticleEmitterFieldOffered`, the same
rule the card's contextual fields follow): a mesh emitter has no opacity lane,
since a mesh particle is solid, unless it states an opacity the compiler
refuses, which keeps its lane so it can be put right
(`AMeshEmitterIsOfferedNoOpacityLaneUnlessItStatesOneTheCompilerRefuses`). The
lanes left share the area.
Each lane draws the table the runtime bakes from the same keys
(`BakeParticleLifetimeTable` in `particles/ParticleLifetimeTable.h`, which the
compiler calls), so what a lane shows is what the particles do, sample for
sample, not a second evaluation. A curve left at its default draws that default
with no keys.

- **Drag** a key (or a colour stop along the band's bottom edge): one live edit,
  a step when let go, nothing when cancelled. A key stays between its neighbours
  and on the span (`curves/KeyedCurve`), so the compiler's order always holds; a
  size lane's range is fixed for the length of a drag.
- **Double-click** a lane to add a key there, one step. On a curve left at its
  default, its default is stated at both ends first. A colour stop takes the
  colour the gradient already has there, so adding one changes nothing seen.
- **Right-click** a key to remove it, one step. A curve keeps its last key.

A picked key's place and value (or colour) show in the card's Curve key section.
The key math is plain values in `editor/common/src/curves/KeyedCurve.h`, shared
with the next curves authored as keys (`docs/editor/curve-editing.md`).

## Preview

`ParticlePreviewSession` plays the effect on the real `ParticleRuntime`, its
`ParticleExtractor` and `ParticlePass`, never a copy of them:

- **Its own runtime, cache and clock.** The working document (including a
  dragged value not yet let go) is staged through a `DataAssetLoader` into a
  `DataAssetCache` the preview owns, under the document's path. The first stage
  commits, later ones reload in place, exactly the engine's data path. Nothing it
  stages reaches the resident asset, so the game, the level and the out-of-process
  player see none of it; the document's saved and committed versions reach the
  resident asset through the store as every data document's do.
- **Fixed ticks.** It runs on `FixedTickPreview` at 60 Hz (`docs/editor/fixed-tick-preview.md`):
  each tick advances the runtime by exactly 1/60 s, so the same seed and ticks
  give the same particles; speed schedules ticks and never changes their length;
  stepping back is a replay from zero.
- **Edits restart it.** The engine's hot-reload policy restarts an effect's
  instances on reload, and the preview does the same: a playing preview plays an
  edit from tick zero; a paused one replays to the tick it shows (up to a minute
  of ticks, then from zero), so an edit made while paused shows at the same
  moment.
- **Ribbons and meshes.** The picture draws the frame's mesh particles through
  the runtime's `ParticleMeshPass` before its quads and ribbons through
  `ParticlePass`, from one extraction. A mesh is the effect's dependency, so
  staging the effect loads it into the engine's mesh cache, which the
  extraction reads. With no scene light, meshes are lit by a fixed hemisphere
  (cool sky above, warm ground below) rather than a level's ambient.
- **A placed instance.** The preview starts a held instance and places it every
  tick at its emitter frame, as anchoring places one that follows an entity, so
  endless effects play and a moving emitter (still, around a circle, back and
  forth along a line) draws trails, distance emission and inherited velocity.
- **Always seen.** The preview passes no camera to its runtime, so nothing in
  it pauses and nothing thins for distance: `when_unseen` and the far settings
  play in the game, and the preview always shows the whole effect.
- **Solo** plays only the selected emitter: the others are staged disabled, so
  it keeps the particles it has in the whole effect.
- **Loop** starts a finished effect again on the next tick.
- **Ground.** The preview owns a small `PhysicsWorld` holding one static slab
  whose top is the drawn ground, and passes it to the runtime as the frame's
  collision, so a colliding effect bounces, stops or dies on it exactly as on a
  level's floor. The Ground toggle shows the grid and the slab together. An
  effect that collides plays only in world space: in local space the readout
  says so and plays nothing. Contact effects are not played in the preview
  (`docs/deferred.md`, "Contact effects in Hoshi's preview"); the readout says
  so when a contact asks for one, and likewise for contact marks. Wind is still
  in the preview: it has no presentation settings.
- **Capacity.** The preview's runtime holds every particle a valid effect can
  hold (eight emitters of 16384, 4.5 MiB while the workspace is open), so it
  never refuses one the game would draw; a refusal would still be counted and
  shown in the readout. It draws at most `render.particles.max_instances`, as the
  game does.

Transport is the deck's `timeline.*` actions: play (Space), restart (Home),
step back (,), step forward (.), slower ([), faster (]) and loop (L). The deck
plots live particles and marks each burst. The details' Preview section holds
which emitters play, playback speed, loop, seed, the instance's space, the
emitter's motion (its radius or length and speed shown only while it moves),
and what is drawn over the particles; the details' Preview now section reads
the last tick: time, live particles, spawned and expired, the simulation's
microseconds, rays and contacts while anything collides, and anything refused.

The marks (`ParticlePreviewMarks`) are the ground grid, each emitting emitter's
spawn shape and the way it sends particles (a cone or a sphere as long as its
fastest particle goes in a quarter second, at most 2 m; a sphere's radius; a
point's marker), the emitter's axes, and the bounds of what is drawn, built from
the engine's debug line shapes and drawn with the editor's wide-line pipeline.
`editor.particles.mark_width` and `editor.particles.backdrop` tune how they and
the backdrop look.

The picture renders only while shown (`StagePicture`). Closing the workspace
cancels any edit in flight, closes the preview (its instances and its lease on
the effect go first), and detaches the render feature; textures it leased are
released through the texture cache, which defers their destruction until the
frames that read them retire.

## Problems

Validation errors, the particle compiler's refusals among them, are the data
sheet's: each is a note beside its field and a problem located by its path, and
revealing one opens the effect and selects the emitter it is in. A working
version that validates but cannot be staged for the preview (a texture that does
not load) is a warning of its own; the preview keeps playing what it last could.

## Outstanding limitations

- Editing a curve key's colour goes through the card's colour picker; the lanes
  edit a stop's place only.
- A size lane spans from zero to a little past its largest key; a curve meant to
  go beyond its range is typed in the card.
- Bursts are marked on the deck but not dragged there.
- The preview starts its emitter at the origin facing up; the ground is the one
  surface colliding particles strike, and nothing collides with particles that
  do not ask to.
- The preview has no wind, plays no contact effects and shows no contact marks.
- The preview cannot show an effect's level of detail: it always plays as seen,
  close up.
- The preview lights meshes by its own fixed hemisphere, not the ambient of the
  level the effect will play in.
- The preview's simulation time includes the admit and placement of its one
  instance, and is one machine's wall clock: a reading, not a benchmark.
- Hoshi's pointer interactions (dragging a key, double-clicking a lane, the
  orbit) are covered by headless tests of their models; a scripted Kyusu run
  opens an effect and captures the window, but no person has driven it yet.
