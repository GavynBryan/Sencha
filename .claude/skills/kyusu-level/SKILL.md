---
name: kyusu-level
description: Block out, inspect and fix Sencha levels through Kyusu's level operations (brushes, inner rooms, cutters for doorways and passages, materials, prefabs, links between zones, reachability, floor plans), live beside a designer in a running Kyusu or headless with a proposal file. Use when asked to lay out rooms, corridors or doors in a Sencha or Kyusu level, to act on "this", "here" or "where I'm looking" in Kyusu, to check whether a level connects, or to read an existing level's layout.
---

# Kyusu level authoring

Change levels through operations, never by writing `.sscene` text. Operations
keep ids, undo, drafts and the brush meshes consistent; hand edits do not.

## Two ways in

**Live, beside the designer.** Kyusu listens while `editor.operations.socket`
is on (console: `set editor.operations.socket 1`; it stays on).

```
<sencha>/build/editor/kyusu_client/kyusu_client <operation> [key=value ...]
<sencha>/build/editor/kyusu_client/kyusu_client < ops.txt
<sencha>/build/editor/kyusu_client/kyusu_client --events 5
```

One answer per line. `nothing is listening` means Kyusu isn't running or the
socket is off: ask the designer. Operations act on the level open in Kyusu, and
edits made outside a draft land in it directly as undo steps, so draft anything
the designer has not asked to see happen immediately.

**Headless, no Kyusu.**

```
<sencha>/build/editor/kyusu_batch/kyusu_batch --project <project.senchaproj> \
    --level <level.sscene> --script <ops.txt>
```

`--world <x.sworld> [--zone <id or name>]` opens a world at a zone instead;
without `--script` lines come from stdin. The batch never saves the level; it
hands work on as a proposal file. `view.*` needs a running Kyusu.

## Lines and answers

- A line is `name key=value ...` or `name {json5 object}`.
- Vectors are `[x, y, z]`; strings with spaces go in single quotes; lists of
  subjects are `subjects=['@Hall', '@Shed']`.
- A line starting with `#` is a comment, so name entities by their bare
  16-hex id or as `@Name`. Names need not be unique: an `@Name` several
  entities share is refused with `subject.ambiguous`, its `candidates` in
  `detail`, so give every brush you make a name of its own.
- Every answer is `{operation, status: ok|refused|error, code, message, data}`.
  A refusal's `code` says why; the script carries on. A mutation's `data`
  lists what it `created`, `modified` and `deleted`.

## Frame

Metres, +Y up, north is -Z, east is +X. A face is named by the way it looks
(`north`, `up`, ...) or by a point on it, never by index.

## A level is brushes

There is one kind of geometry: the brush. `level.summary` and `query.*` call
each entity one of four kinds:

- `brush`: geometry. An ordinary box (`brush.box min=[...] max=[...]`) is
  solid inside and seen from outside: a pillar, a wall slab, a floor.
  An **inner room** is a brush too: `brush.box ... inner=true` builds the box
  inside out, its faces looking in, so it is a room seen from inside with
  walls of no thickness. Its faces are named by the way they look, which is
  into the room: its west wall is the face looking `east`.
- `cutter`: a brush whose modifier stack ends in an enabled Subtract
  (`brush.subtract subject=@Door`). The brushes it cuts are never changed;
  the cut is worked out from the cutter, so moving (`entity.move`), resizing
  or deleting the cutter moves, reshapes or closes the cut.
  - An **outward cutter** (an ordinary box) is invisible and cuts its shape
    out of every ordinary solid brush it overlaps. A box pushed through a
    wall slab is a doorway; one that stops inside the wall is an alcove.
  - An **inner cutter** (a box made with `inner=true`) is a **passage**: it
    opens every inner room it touches, and its own faces outside those rooms
    are drawn, so a passage box spanning the gap between two inner rooms is
    the corridor joining them.
  - `brush.subtract subject=@Door cuts=false` makes it an ordinary brush again.
- `volume`: air that means something to a component on it (a trigger, say).
  Volumes never cook, collide or draw in the game.
- `entity`: anything without a brush: a light, a prefab placement, a note.

Anything placed under a cutter (`entity.reparent`) travels with it and is not
cut: a door frame, a dock, a nav link.

**Modifier stacks.** A brush's stack is a list of modifiers applied in order:
Mirror, Array and Subtract, which is always last. An Array above Subtract
makes a row of cuts from one cutter: a row of windows. Only Subtract has an
operation; Mirror and Array are edited in Kyusu's Modifiers rows, so ask the
designer for them, or make copies with `entity.duplicate offset=[...]`.
Apply (in Kyusu, on a cutter's Subtract row) bakes a cut into the brushes it
cuts as one undo step; leave it to the designer.

Faces take the project's floor, ceiling and wall materials by the way they
face (`conventions.get` lists them); `material.apply` paints others.

## Building rooms

Two ways, mixed freely:

1. **Inner rooms and passages.** `brush.box name=Hall inner=true min=[0, 0, 0]
   max=[8, 3, 6]`; another room beside it; then a passage box, `inner=true`,
   overlapping both rooms where they should join, and `brush.subtract` on it.
   The passage's floor, walls and ceiling are its own faces.
2. **Solid walls and doorway cutters.** Floor, wall and ceiling slabs as
   ordinary boxes; a doorway is an ordinary box through the wall (sticking
   out on both sides, its bottom at the floor), then `brush.subtract`. To
   move the doorway, `entity.move` the cutter.

`brush.carve` cuts a rectangle or an arch straight into one brush's mesh, for
a hole that will not move; a cutter is better for anything the designer may
adjust. `brush.extrude`, `brush.clip` and `brush.carve` reshape brushes, never
a cutter or a volume (`brush.not_solid`); to reshape a cutter, turn it into a
brush (`cuts=false`), reshape it, and turn it back.

## "This", "here", "where I'm looking"

`view.context` answers them from the running editor:
- `aim`: the first solid surface at the middle of the view: `point`, `normal`,
  `distance`, and the `entity` it belongs to with its `kind`. "Here" on a
  wall is `aim.point`: a doorway there is a cutter box around `aim.point`,
  through the wall along `aim.normal`.
- `selection`: what "this" means, with face indices when faces are selected.
- `camera`: the eye, `facing` as a compass bearing, and `pitch`.

`view.select subjects=[...] frame=true` hands a selection back;
`view.frame subjects=[...]` turns the view onto something without selecting it.

## Loop

1. Look: `conventions.get`, `level.summary`, `world.summary` for a world,
   `view.context` when live, and `plan.section height=1.2 image=<absolute
   path>.png`, then read the image. Live, also `changes.mark`.
2. `draft.begin label='...' rationale='...'`: everything after edits a copy,
   and queries read the copy. Live, the designer sees the draft drawn over the
   level in green.
3. Build: `brush.box` (with `inner` for rooms and passages), `brush.subtract`
   for doorways and passages, `entity.move`, `brush.extrude`, `brush.clip`,
   `brush.carve`; `entity.duplicate`, `entity.delete`, `entity.reparent`,
   `entity.rename`; `assets.list query='t:material stone'` then
   `material.apply`; `assets.list query='t:scene'` then `instance.place`;
   `component.set` for a field `entity.describe` shows.
4. Check: `nav.reachable from=[...] to=[...]` between rooms, with points just
   above a floor (pass `held=[...]` and `denied=[...]` for a scenario);
   `measure.clearance` in corridors and doorways; the plan again. In a world,
   `world.crossings` lists floor that runs into the next zone with no dock;
   `world.focus target=world` and `dock.place_at` (in a draft) propose one.
   `world.reachable` and `world.bypasses` ask across zones: a zone is left
   only through a dock or a link (a dock in a floor is a drop), and gates stay
   shut unless `open_gates` says. `diagnostics` lists what the world's
   validation reports.
5. Hand it over. Live: tell the designer what the draft proposes; they accept
   in Kyusu (Ctrl+Enter in the Proposals tray) or ask you to `draft.accept`.
   Before accepting, `changes.since mark=<mark>` says what they changed
   meanwhile; an accept that touches the same entities refuses with
   `draft.conflict`, and `draft.rebase` replays the draft over their edits.
   Headless: `draft.save path=<project dir>/.proposals/<name>.sproposal
   author=claude`, then tell the designer the file, what it proposes and what
   to look at.

Leave what the designer should look at, or what you could not decide, as a
note: `note.add text='...' subject=@Name` (or `at=[...]`); `notes.list` shows
the open ones, including theirs to you.

A refused step fails the draft. Fix the cause, `draft.resume`, and carry on;
the refused step is not kept. `draft.diff` shows the steps and what changed.
A proposal opened with `draft.open` that stops partway stays failed, its
`failure` naming the step, operation and code: it cannot be accepted or
resumed, and `draft.rebase` replays the rest once the level allows it.

## Links between faces

A world link joins two places that do not touch (a portal), in one zone or
two: `link.place_at brush_a=@HallEnd face_a=east brush_b=@Cellar face_b=west`,
with the world scene focused (`world.focus target=world`; a level without a
world holds the link itself and needs no focus). The faces may lie at any
angle: `face_a=up` on a floor slab and `face_b=west` on a wall drops a
traveller through the floor and out of the wall. An aperture lies on each face,
as wide and tall as the smaller of the two: its bottom edge on the middle of
the face's bottom edge, or in the middle of a floor or ceiling, which has no
bottom. There `up_a=north` (or `up_b`) says where the top of the opening
points, snapped to the nearest edge of the face; without it the top runs along
the longest edge. On any other face the hint is ignored, and `problems` says so
(`link.top_hint_ignored`). The two faces must
differ (`link.same_face`). The link writes up to three documents, so no draft
holds it.

Each aperture looks into the air its face borders, which is where a traveller
walks up to it from:
- on an inner room's wall, into the room (its west wall is the face looking
  `east`);
- on an ordinary brush's face, out of the brush, the way the face looks;
- on a cutter or a volume, into it: the far end of an alcove cutter is its
  face looking into the wall, and a traveller walking into the alcove meets
  it.

What goes in at the front of one aperture comes out at the front of the
other. `dock.place_at brush=@Gate face=east` fits a dock to a face the same
way, facing out of the air the face borders; that face must be upright
(`dock.face_not_upright`).

`minimum_exit_rise` is how high, in metres, a character always rises out of an
end that lies in a floor, so that one walking in slowly can step off onto the
edge. It defaults to 1. Below half the character's height plus 5 cm (0.95 m at
1.8 m) the link warns that it may sink back in, and 0 gives no help.

`gravity=carried` turns a character's own down with the doorway, so it can walk
in at an upright doorway and on along a wall; `preserved`, the default, leaves
it as it was. To stand arrivals on a wall, link to a floor patch against that
wall and point the top away from it: `face_b=up up_b=west` on a patch at the
foot of the east wall. A carrying link has no minimum rise, and
`world.reachable` lists one that ends on a wall or a ceiling as `unconsidered`.

In Kyusu the designer does it by hand: select a face, **Mark Face for Link**,
select a face in another zone (or the same one), **Link to Marked Face**. On a
floor or ceiling the top of the opening points away from where they are looking
from; **Turn 90°** on the aperture's sheet turns it.

## The designer's side, in Kyusu

The Proposals tray (Shift+D) lists open drafts and the files in
`<project>/.proposals`; picking one shows it, drawn over the level in green
(deleted entities in red). Ctrl+Enter accepts the shown proposal as one undo
step and Ctrl+Backspace rejects it. From the console the same is `draft.open
path=<file>` (its `moved_since` lists entities edited after the proposal was
written), `draft.accept` and `draft.discard`. `kyusu_client --events` shows
what they do as they do it: `selection`, `saved`, `draft.accepted`,
`draft.discarded`.

## Pitfalls

- A cutter cuts only in its own zone, only while it is visible, and never
  what is under it.
- An outward cutter does not open an inner room, and a passage does not cut
  an ordinary solid brush. Doorways in slabs are outward cutters; corridors
  between inner rooms are passages.
- An entity means its branch: deleting, moving or copying a brush takes what
  is under it.
- `nav.reachable` needs the project's navigation settings; `nav.unavailable`
  means it has none.
- In a world, operations read the focused zone; choose it with `--zone` or
  `world.focus`.
- Levels saved while Kyusu had spaces, shells and openings still open: a
  space loads as a plain volume and its generated walls as plain brushes.

## Reference

[reference.md](reference.md) lists every operation, its parameters and the
keys its answer carries. It is generated, never edited:
`kyusu_batch --reference > .claude/skills/kyusu-level/reference.md`.
