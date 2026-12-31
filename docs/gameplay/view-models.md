# View models

A first-person player sees what they hold from inside their body, which the
camera does not draw. A view model is the item as they see it: its own mesh,
before the eye, posed by its own rig. Only their machine shows it; everyone else
sees the body.

## Opting in

A game registers the system beside its first-person camera:

```cpp
RegisterFirstPersonCamera(ctx.Schedule, log);
RegisterViewModel(ctx.Schedule, engine.Content().Assets(), &engine.Console().Registry());
```

and an item names its view model under `equip`:

```json
"equip": { "occupies": [ "weapon.primary" ],
           "view_model": { "data": "asset://view_models/rifle.sdata" } }
```

Nothing else carries a view model, and a game that registers no system shows
none.

## The view.model asset

```json
{ "type": "view.model", "version": 1, "data": {
    "mesh": "asset://meshes/rifle/rifle.skmesh",
    "materials": [ "asset://materials/rifle/body.smat", "asset://materials/rifle/screen.smat" ],
    "rig": "asset://animation/rifle/rifle.rig.sdata",
    "placements": [
      { "name": "centered",   "offset": [0, -0.2, -0.18], "rotation": [0, 180, 0], "scale": 0.85 },
      { "name": "right_hand", "offset": [0.22, -0.2, -0.18], "rotation": [0, 180, 0], "scale": 0.85 } ],
    "modes": [ { "mode": "ice", "materials": [ "asset://materials/rifle/body_ice.smat",
                                               "asset://materials/rifle/screen_ice.smat" ] } ],
    "mode_fade": 0.4,
    "shown_seated": false } }
```

| Field | Holds |
|---|---|
| `mesh` | the skinned mesh |
| `materials` | one per material slot, in slot order |
| `rig` | optional; how it animates, and its sockets |
| `placements` | one or more ways to hold it: metres along the camera's right, up and back, then pitch, yaw and roll in degrees and a scale |
| `shown_seated` | still held while the holder sits, as a gunner's weapon is; off by default, for a driver's hands on a wheel |
| `modes` | optional; its materials while its item is in a mode, by the mode's key (`docs/gameplay/equipment.md`, "Modes"), one per slot as `materials` are |
| `mode_fade` | seconds to go from one mode's materials to another's; 0 by default, at once |

A model with no placement, or with two of one name, is refused when it loads, as
is a mode named twice or given another number of materials than the model's own.

## Modes

The model is drawn with a `MaterialFade` (`docs/renderer/material-fades.md`)
whose set its `SkinnedMeshComponent` holds for as long as it is shown. It is
raised already dressed for the mode its item is in, with no fade. When the
record's mode changes, it fades to that mode's materials over `mode_fade`, or to
the model's own for a mode it does not name. Only the fade's materials change:
the entity, its rig and anything a game laid on it, such as a mesh sweep, stay.
`ViewModelShown(world).Mode` names the mode it is dressed for, from the moment
its fade starts, and `ModeShare` says how far that change has gone, 0 to 1, so
whatever else a game changes with the mode can keep pace with it. Every
mode's materials are held while the model is shown, so a change never waits for
one to load.

## Which placement

The archived string setting `view_model.placement` names the placement, for
every view model. Empty, or a name the model lacks, holds it the first way, so
the first placement is the default. A game offers the choice in its options
catalog (`docs/gameplay/options.md`) as a `choice` row whose values are its
placement names. The engine owns the setting so that no game code picks a
placement and every model reads the same one.

## What is shown

Each frame, `ViewModelSystem` looks at the active camera. When it looks out from
inside its subject (its `CameraSubject` is the entity its `CameraExclusion`
leaves out, as `FirstPersonCameraSystem` makes it), the subject is the holder,
and the first item in the holder's equipment records whose definition names a
loaded view model is shown:

- a child of the camera, in its partition, inheriting its presentation offset,
  so camera shake and kick move it with the view;
- with `SkinnedMeshComponent`, and with the rig as `AnimRig` and the holder as
  its `AnimFactSubject`, so its rig reads the holder's tags and facts;
- placed by the chosen placement, read again every frame;
- as the holder's `BodyStandIn`, so its rig answers first for the holder's
  sockets (`docs/gameplay/attachments.md`) and for what `anim.present` plays on
  the holder (`docs/gameplay/animation.md`).

It is taken away, and the stand-in with it, when the item comes off, the camera
or its subject changes, the holder sits and the model is not shown seated, or
the holder ends. A reload of the item or of the view model shows the new one.
Nothing is shown until the mesh and every material, every mode's included, are
resident. As a run ends, `ViewModelSystem::Close` lets go of those materials, since
their caches go before the systems do (`docs/architecture/engine-lifetime.md`).

The model is cosmetic and local: never saved, never sent, never read by
simulation. An aim or a launch point comes from the body.

## Drawing it apart

`ViewModelShown(world)` gives the model being shown, its holder, its camera, its
item, its mode and how far its mode's fade has gone, with no entity when nothing is shown. A pass that draws the view model
apart from the world, with its own field of view and never cut by a wall, takes
the entity from there rather than from a game's tag. Until such a pass exists
it is drawn with the world's other meshes.
