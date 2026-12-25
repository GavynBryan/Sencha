# Animation workspace on the grammar

Status: **accepted on 2026-10-01**, with every decision below taken as proposed,
and **built** in M13: the stage, explorers and cartridge, the tape deck with
lanes and plots, the eight lenses, and the runs as sheets. A ninth, Body, came
with `docs/plans/anatomy.md`. Two choices differ
from the text below: A/B takes sit on the Blends card's details rather than a
sheet of their own, and the blendspace pad is drawn over the stage while Blends
is the lens rather than inside the drawer. It applies `docs/editor/interaction-grammar.md` to the Animation
workspace, whose 23 ImGui panels were the last large ImGui surface in `editor/`.
`docs/plans/animation-authoring.md` §2 still describes a docked layout with
Reset Animation Layout; the grammar has no docking and nothing to lay out, so
that section is to be rewritten to point here when M13 lands.

## What stays exactly as it is

Most of what the panels do already lives below them, toolkit-free, in
`editor/animation_editor/src/authoring/`:

- `AnimationPreviewWorkspace` (the composition root);
- the rig scenario, with its simulation session and navigation;
- the audition selection and clip session;
- the JSON edit helpers for flows, selectors, predicates, rigs and names;
- take comparison, the session lab, the scenario batch and the clip-player scan.

All documents go through the one journal (`DocumentSourceSet`), via data
document transactions, plus the clip events document's own
begin/preview/commit. This proposal touches none of that. It replaces only the
presentation, and it removes two last couplings:

- `authoring/` used `ui/DataForm.h`'s `FieldEdit` and `ApplyFieldEdit`. An
  edit now lands through `DataDocumentSet::ApplyEdit`, as Data's sheet does.
- The preview feature hands out an `ImTextureID` through `DisplayedTargets`.
  It moves to a host image, as Materials did in M10.

## The screen

```
┌─[≡][ ANIMATION ◉ ][ upper.rig ● ]──────────── notices ──────[⚠1][_ □ ×]┐
│                                                     [ORBIT · JOINTS · PATH]│  view
│                      the rig on its stage, full bleed                      │
│        joints as pickable marks · root path and walls drawn in the world   │  ┌ card ┐
│                                                                            │  │ bone │
│                                                                            │  └──────┘
│ [◆ RULES]                                        [▣ hero.rig · walk.scn]   │  stations
│ ═══ TAPE DECK ════════════════════════════════════════════════════════════ │
│ [AUDITION|SIM] ⏮ ▶ ⏭ ⟲ 1.0×  0042 / 0180 · 60 Hz   ▏▏▏ │ ◆ ◆   ● ◆         │  transport + ruler + marks
│ sections ▕▔▔▔ idle ▔▔▔▕▔▔ walk ▔▔▕▔▔▔▔▔ run ▔▔▔▔▕   decisions │  │    │      │  lanes (per lens)
└────────────────────────────────────────────────────────────────────────────┘
```

| Place | Animation's meaning |
|---|---|
| Content | `AnimationPreviewRenderFeature` publishing a host image through `ContentPicture`. Orbit is a drag, zoom is the wheel, F frames. Joints are marks you can pick (the way Level's light and camera markers are), and picking one gives the bone card. The root path and the walls are world strokes. |
| Bottom left (operation) | The **lens** station: Q and a click on the station choose among Rules, Layers, Flow, Blends, Events, Root motion, Requests, Facts and Body. A lens decides what the card, the drawer and the deck's lanes show. It never changes the clock or the preview subject. |
| Bottom right (holding) | The **rig and scenario** cartridge, which is the preview subject. Clicking it opens the Rigs explorer. "New rig" is a creation card, as Project and Data do it, using the recipe presets. |
| Top right (view) | Overlays: joints, path, ghost of take A, plus mute and solo state. Frame and orbit reset are here too. |
| Bottom edge | The **tape deck**: one transport for both clocks, a ruler, marks, and lanes the lens chooses. The card, the drawer and sheets end above it. |
| Right edge | The selection card, then the drawer: a bone, an event, a rule, a layer, a fact, a request. |
| Problems lamp | Load problems, undeclared names (with "Declare beside the rig" on the rig card they reveal to), content risk, unresolved bindings and validation. |
| Document dial | The rig's open data documents and the clip events documents, with dirty lamps. Save and Save All work as everywhere else. |

The authoring plan has three selections, and they map like this:
- The **preview subject** is the cartridge.
- The **authoring selection** is the card.
- The **inspection time** is the deck's playhead: live, or a recorded tick.

None of the three moves another. Auditioning content is an explicit action:
"Audition" on a content row or a slot row switches the deck to the audition
clock and says so on the deck.

## The tape deck

This is the one new shell instrument. It is presented from a new
`WorkspaceTimelineFacet`, which the grammar already reserves.

- **Clock:** the source (Audition or Simulation), time, range, rate, playing,
  speed, loop. Simulation adds the recorded range, which is what makes
  scrubbing back a history inspection (`Navigation.InspectRecord`), not a
  replay.
- **Actions:**
  - `timeline.play`, `timeline.restart`, `timeline.step_back`,
    `timeline.step_forward`, `timeline.loop`, `timeline.speed.*`,
    `timeline.source.*`, `timeline.live`.
  - Each is offered through `OfferAction`, so each is a chord, a console
    command and a hatch entry.
- **Seek:** a drag on the ruler scrubs and a release stays there. In
  simulation it inspects a recorded tick; dragging past the live tick runs to
  that tick.
- **Marks:** clip events (diamonds for gameplay, circles for cosmetic),
  request issue and cancel, behavior changes, corrections. A mark is
  selectable, and that gives its card. An event mark is draggable: retiming is
  one edit session on `AnimationClipEventsDocument`
  (begin/preview/commit/cancel), so every interruption cancels it.
- **Lanes:** the lens chooses at most two.
  - Flow sections, with the playhead and the cancel lane.
  - Per-layer winners and decisions.
  - Fact plots, root x/z/yaw curves, A/B residual, lab agreement.
  - A plot lane is a row of samples presented as bars, which is a generic
    presenter rather than an animation one.

## Lenses, and what each puts on the card and in the drawer

| Lens | Card (selection) | Drawer (everything) | Deck lanes | Replaces |
|---|---|---|---|---|
| Rules | A rule, with its verdict now, next tick or recorded. Links: Behavior, Used by. | The active selector document as a sheet, with rules, predicates, stay, and verbs to add, remove and move. | Decisions | Rules, Behavior, Slot map, Decisions |
| Layers | A layer: mode, weight and its source, mask summary, mute and solo. A **bone**: coverage per layer, add and remove mask steps. | The layer table and mask steps. The Skeleton explorer is the joint tree. | Winners per layer | Layers, Skeleton and masks |
| Flow | A section: loop, while/count, branches, ends. | The flow document sheet. | Sections (draggable) | Flow |
| Blends | The fade or inertialization in progress. | Recent blends and pairwise overrides. The blendspace pad is a purpose-built document: dragging sets the axis facts, as now. | Fade progress | Blends, Blendspace |
| Events | An event: name, time, scope, min weight, binding (choice, or "Create binding…"), inputs. | The clip's events, and admissions as authority or client. | Event marks | Clip events, Event admissions |
| Root motion | Move character, walls. | Walls editor; carried vs achieved. | Root curves | Root motion |
| Requests | A live request with Cancel. | Issue form, outcomes, the request schema sheet. | Request marks | Requests, Request schema authoring |
| Body | The body: guesses to keep, the slider, its weight, its problems. A **part**: what it hangs from, what a hit there counts as, how it bends, numbers folded. | The anatomy as a sheet. | None | A file written by hand |
| Facts | A fact: now, next tick, input or derivation, set and clear. | All facts. | Plot of the selected fact | Facts |

Every document sheet is the M11 machinery: `DataProperties` plus a registered
`IDataSubtypeAuthoring` for each animation subtype that needs more than its
schema (selector predicates, flow structure, rig masks, request schema
budget). This is the same path input and movement took, so the animation
sheets and the Data workspace's sheet of the same asset are one
implementation.

## Documents, as built

- **Every document is the journal's.** The rig's data documents are shown
  through a `DataDocumentSheet`, the one Data uses, so an animation subtype's
  sheet captures writes, claims events and shows previews here as there. The
  rig's scenario (`.sanimscenario`) is a `SnapshotDocument`: every edit to it,
  a live fact and a request among them, is a step undo takes back, and a pad
  drag is one step. Save and Save All write it, and closing, exiting or opening
  another rig over unsaved changes asks first (`OpenRigAsking`).
- **One document is being edited.** The lens's (Events: the auditioned clip's
  events), the card's data document, or the stage's scenario. Save, Close and
  the dial's current mark all read that one answer.
- **Every open clip's events is on the dial**, so an earlier clip's unsaved
  events stay reachable; choosing one auditions its clip, and Close asks
  before it drops changes. Edits to events go through `AnimationClipEventsSet`,
  which tells the preview. A retime on the deck is cancelled when its lens or
  its clock changes, as every other interruption cancels it.
- **The deck has three clocks**: the session lab's while its sheet is up and
  it has run (looked through, never played), the simulation's, and the
  audition's (`AnimationTimeline`).

## Cards

| Card | What it shows |
|---|---|
| Rules | A layer's rules and how each fared on the inspected tick, or on the next while paused; one picked: why it won or lost, what it reads, where it was authored, the behavior and its policy, the slot rows that resolve it, and the other rules selecting it. Details: what every layer decided. |
| Layers | Each layer top to bottom with mode, weight, mask and what it plays, muted or soloed on the stage; an inspected one's weight source and removable mask steps. |
| Bone | A picked joint's parent, the layers covering it, and mask steps putting it into or out of the selected layer's mask, with or without what is below it, each an edit of the rig. |
| Flow | The flow a layer plays on the inspected tick, the section and how far, where a cancel goes, and how each section is left (loop, branches, the end). |
| Blends | Crossfading, inertializing or settled, per layer; the selected layer's blendspace and its samples' weights; the latest blends. Details: pairwise overrides and A/B takes. |
| Root motion | Whether the scenario moves the character, the walls it may meet (both scenario state), what the base clip carries and where along its root curve it is, and carried against achieved. |
| Facts | Every fact the rig reads, now and on the next tick while paused; an input driven or cleared as a scenario edit, a derived one described; one plotted on the deck. |
| Requests | A request drafted for the next tick (participant, intent, lifetime, layers, parameters), the live ones with Cancel for a reason, and how the last tick's fared. |
| Body | See "The Body lens" below. |
| Events | The picked clip event: name, time (a live edit), scope and a cosmetic one's weight threshold, its binding and inputs checked as the runtime would, and a new binding to raise instead. Details: admissions, the role the preview plays and the verbs a recorder stands behind. |
| Stage | The audition, and the open rig's scenario: name, file, participants and fixture tags (an edit replays it); details: what `anim.risk` says of the rig and what the previewed entity carries. |
| New rig | Name, tier (prop, simple, character), the clips (the first idles; all on one skeleton) and a character's upper body joint. |
| Migration run | The scenes still naming a clip on the retired clip player, converted to one-layer rigs under `animation/migrated/` with their names declared. |

## The Body lens

Makes and edits a character's anatomy (`docs/gameplay/anatomy.md`) on the character. The stage is the tool.

| On the stage | What it is | What you do |
|---|---|---|
| A faint violet shape | A **ghost**: a part guessed from the mesh | Click it to keep it, or *Keep all* on the card |
| A blue shape, or a green one | A part: blue as guessed, green once you have shaped it. Orange is the picked one, red one with a problem | Click it for its card and its knobs |
| Several shapes on one part | A limb one shape cannot follow, or a torso whose back counts as something else | Click the picked part again for the shape behind, as often as there are more |
| The bare limb | No part here | Click it to add one |
| Knobs on a shape | A capsule's ends and side, a sphere's edge, a box's faces | Drag |
| A fan | How far a hinge goes, or how far a cone twists | Drag either edge |
| A cone | How far the part leans | Drag its rim |
| A pale band on either | How far the character's own clips bend it | Nothing: it is there to compare with |
| A line between parts | What the part hangs from, dashed where the skeleton says otherwise. A ghost's line asks *hangs from the shin?* | Drag its end onto another part |

**The first part makes the file.** Keeping a ghost on a rig with no anatomy writes one beside the rig, under a name nothing
there has, and names it in the rig. Undo takes back all three, file included.

**The slider** divides the body more or less finely, in five steps. It moves guesses and kept parts that are still as guessed.
A part shaped by hand is one that no step of the slider would have made, so nothing about it is stored; the card says
*Shaped by you*, and *Use the Guess* gives it back. A part that hangs elsewhere, bends otherwise or is called something else
keeps that whatever the slider does.

**A part of several shapes** has one picked at a time: its knobs, its numbers and what a hit on it counts as are that shape's.
Shapes that all but coincide are reached by clicking again, each click going one deeper. *Split in Two* on the card halves
the picked shape's flesh across its longest way and fits each half, which is how a curved limb gets the shapes it needs.
*Remove It* takes the picked one away.

**Mirror** makes the other side follow: keeping, adding, dragging, re-hanging, naming and removing. Two parts are a pair where
their bones stand across from each other in the bind pose. A right leg that is not a left leg reflected still gets the
same change, taken through where each bone stands. Mirror is how you are working and not a fact about the body, so it is not
saved.

**A variant** (`extends`) stays one. An edit writes what differs from what it extends and nothing else, and removing a
part it inherits writes `null` for it.

**One drag is one undo**, both sides together. Escape, losing focus, another lens, another workspace, undo and closing the
document each put it back. A drag moves the part dragged and the one across from it.

**A problem is said on the part**, by a red shape with a label on the stage, and on both cards: a part that hangs from nothing, a bone the
skeleton has not got, clips that bend a joint past its limit. Making a ring is refused as the line is dragged, with the reason
beside the pointer. At 32 parts or 64 shapes nothing more is offered, and the card says so.

The guess is `FitAnatomy` (`AnatomyFit.h`): points on the mesh, the bone that moves each, and a skeleton in; parts out, and no
files. The points are spread evenly over the area of the skin and are not its vertices, so a finely modelled spike does not
pull a limb's shape toward itself. A bone that moves too little to be a part goes into the one it comes from. Where a spine
and two legs begin at one place, that flesh is the pelvis, on the bone that carries them. Each part gets a capsule along its
flesh, or a sphere where it is as wide as long, widened by up to half until 85% of the part's skin is within 3 cm of it. Parts hang as the skeleton says. One whose bones lead to
no other part hangs from the part its flesh is nearest to: a rig that hangs its feet from control bones gets feet that hang
from shins, and the view says that the skeleton does not. Past 32 parts the smallest go into their neighbours.

A part is called what its bone is called. Where the bones say nothing (*Bone.030*), it is called by its place: up the middle
from pelvis to head, legs for the pairs that reach the ground, arms for those that do not (`AnatomyNamesByPlace.h`). How a
joint bends is read from the clips of the skeleton (`AnatomyBends.h`): one that turns about one axis is a hinge.

Later tickets of `docs/plans/anatomy.md` add limbs and going limp to this lens. Each is a tool on the stage and properties on
the card, as these are.

## Explorers and benches

- **Explorers:**
  - Content (C): meshes, skeletons, clips, materials. Picking one sets the
    audition subject; Enter auditions it.
  - Rigs and scenarios (R).
  - Skeleton (J): the joint tree, which picks the bone card.
- **Benches:** the work there is a run, not a selection. A bench is a sheet,
  as Data's sheet is, and the deck shows its own clock while it is up.
  - Session lab: join, latency, loss, injections, the agreement strip.
  - Scenario batch: verdict table.
  - Clip-player migration.
  - Imported trace: file and filter.
  - A/B takes.
- **The Document panel goes.**
  - `NewDataAssetForm` is replaced by `DataCreation` (moved into common data
    code), and `DataDocumentTabs` by the document dial. Both are deleted in
    M13a.
  - `DataForm` and `SchemaWidgets` went with their last users, the Rules,
    Flow and Request panels, in M13c-e; its neutral half became
    `DataDocumentSet::ApplyEdit`.

## Decisions (accepted)

1. **One deck for both clocks?** The proposal is one deck with a source switch
   on it. The alternative is a deck per clock, which is clearer about which
   clock is running but takes twice the edge.
2. **The lens set.** Eight lenses, as above. Flow is a lens of its own because
   its sections are the deck's main lane. The grammar's list has seven and
   folds Flow into Layers.
3. **Plots.** Bars in deck lanes, a generic sample-strip presenter, instead of
   line plots in the drawer. Line plots need either a polyline primitive in
   Shoji (an engine addition) or a host-rendered image per plot. Bars need
   neither.
4. **Benches as sheets** that take over the content while they run, rather
   than drawers beside the stage.
5. **Chords.**
   - Explorers: C, R, J.
   - Deck: Space for play, comma and period to step, Home to restart, L for
     loop, and the bracket keys for speed.
   - All rebindable. C is also Level's edge cut, which is fine: since
     1c1dc0ee a chord shared across workspaces reaches the one in use.

## Stages (one commit each)

- **M13a:**
  - The stage as a host image, with orbit, zoom, frame and joint marks, and the
    bone card.
  - The cartridge, the Content, Rigs and Skeleton explorers, and the document
    dial.
  - Animation documents as sheets.
  - Delete the Document panel, `NewDataAssetForm` and `DataDocumentTabs`.
- **M13b:**
  - The timeline facet and the tape deck, with both clocks, history scrub,
    event marks with drag-retime, and the event card.
  - Delete Content timeline, Simulation, Clip events and the Decisions slider.
- **M13c:** the Rules lens with selector authoring. Delete Rules, Behavior,
  Slot map and Decisions.
- **M13d:**
  - The Layers, Flow, Blends (blendspace pad) and Root motion lenses, and plot
    lanes.
  - Delete the matching panels.
- **M13e:**
  - The Facts and Requests lenses, request schema, admissions, and problems
    with Declare.
  - Delete the matching panels.
- **M13f:** the benches (lab, batch, migration, trace, takes). After this the
  animation editor has no ImGui allowlist entries, which unblocks M14.
