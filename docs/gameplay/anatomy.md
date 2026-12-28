# Anatomy: what a character's body is made of

An **anatomy** says what parts a character has: which bone each moves with, what shape it is, what a hit on it counts
as, and how it hangs from the next one. One file holds it, one for each skeleton. Shots read it now. Ragdolls and feet that
find the ground are later tickets of `docs/plans/anatomy.md` and read the same file.

It is made and changed on the character, in the **Body** lens of Kyusu's Animation workspace
(`docs/editor/animation-workspace.md`, "The Body lens"). Nobody has to write the file by hand.

A character with one is struck where its pose is. A head that a lunge carries a metre forward is struck there, and a shot
between the legs goes on past.

## The file

An `anatomy` is a data asset (`docs/assets/composition.md`), `AnatomyData` in `anatomy/AnatomyData.h`:

```json
{
  "type": "anatomy", "version": 1,
  "data": {
    "skeleton": "asset://meshes/guard/guard.sskel",
    "mass": 90,
    "parts": [
      { "name": "torso", "bone": "Spine2", "region": "region.torso",
        "shapes": [ { "type": "box", "half_extents": [0.2, 0.3, 0.06], "center": [0, 0, -0.06] },
                    { "type": "box", "half_extents": [0.2, 0.3, 0.06], "center": [0, 0, 0.06], "region": "region.back" } ] },
      { "name": "arm_l", "bone": "LeftArm", "hangs_from": "torso",
        "shapes": [ { "type": "capsule", "radius": 0.06, "half_height": 0.12, "center": [0, 0.14, 0] } ],
        "joint": { "type": "cone", "axis": [0, 1, 0], "swing": 80, "min": -45, "max": 45 } }
    ]
  }
}
```

The rig names it: `"anatomy": "asset://meshes/guard/guard.anatomy.sdata"`.

| Field | Says |
|---|---|
| `mass` | What the whole character weighs, in kilograms. For ragdolls, whose parts will share it by size; nothing reads it yet |
| `bone` | The joint of the skeleton the part moves with, by name |
| `hangs_from` | Another part. Exactly one part hangs from nothing. The file has to say it, and it is not read from the skeleton, because a rig often hangs feet from a control bone |
| `region` | A gameplay tag a hit on it names. A shape may name its own, as a back does. Without one a hit names no region |
| `shapes` | Spheres, capsules along their own y, and boxes |
| `joint` | `stiff`, `hinge` or `cone`. A part with no `joint` is `stiff` |

Shapes and joint axes are in the bone's frame, **in metres**. Many skeletons are exported with a scale on their root,
0.27 for one of ours; the size a bone has in the bind pose is taken out, so a radius of 0.1 is ten centimetres on every
skeleton. What a clip or the entity itself then does to that size is applied. A scale
that differs between axes moves and stretches a part as it does the mesh, but where the bone is turned against it the mesh
leans and a sphere, box or capsule cannot, so there a part is only near it.

A joint turns about where its bone is, and zero is the bind pose. A hinge goes from `min` to `max` about its axis. A
cone's axis leans up to `swing` from where the bind pose has it, and twists from `min` to `max`. Angles are in degrees.

A cone can be wider one way than the other, as a shoulder is:

```json
"joint": { "type": "cone", "axis": [0, 1, 0], "toward": [0, 0, 1], "swing": 80, "swing_across": 35, "min": -45, "max": 45 }
```

It then leans up to `swing` toward `toward` or away from it, and up to `swing_across` square to that. Between the two it is an
ellipse (`docs/physics/rigid-bodies.md`, "Cones"). Without `swing_across` a cone is round. `toward` is a direction in the bone's
frame; only what of it is square to the axis counts. Without it the way is worked out from the axis (`PlainTowardOf`), which
for a round cone makes no difference. A variant that sets `swing` alone keeps what it inherits of the others, so it widens an
oval one way.

A variant changes one part by naming it, and keeps the rest:

```json
{ "type": "anatomy", "version": 1, "extends": "asset://meshes/guard/guard.anatomy.sdata",
  "data": { "parts": { "torso": { "region": "region.plate" } } } }
```

Parts are a list where they are first written and a map where a variant patches them, as every keyed array is.

The engine reads the format (`ReadAnatomy`, `anatomy/AnatomyData.h`) and only the editor writes it (`AnatomyWriting`,
`editor/animation_editor/src/authoring/AnatomyWriting.h`), so **a change to the format touches both**.
`ReadAnatomy` also reads a file no schema has checked, as one open in an editor is: what is missing or of the wrong kind reads
as its default.

### What is refused

Loading refuses these, naming the asset and the part, and an anatomy already loaded stays as it was. `FaultsOf` is the one
judgement of it, for the loader and for the editor's Body lens:

- more than 32 parts, or more than 64 shapes in all, the most one body holds
- a part with no shape, or a shape with no size
- two parts of one name, one that hangs from a part that is not there, a ring, or two that hang from nothing. That a holder's
  name is no part's is the one fault only the file can show, so loading looks for it itself
- a hinge or a cone with no axis or with limits that do not hold the bind pose
- a cone whose `toward` runs along its axis

A bone that the skeleton does not have, or has twice, is known only once there is a skeleton. It is a warning, once,
`anatomy.bone_unknown` or `anatomy.bone_ambiguous`, that names the asset, the part and the bone. That part is left out and
the others work. `AnatomyBinding` turns names into joint indices, once for each asset and skeleton, and again when either
the asset or the tag vocabulary changes.

An anatomy is for the one skeleton it names. Many exporters give every character bones of the same names, `Bone.001` and on,
so another character's anatomy would fit and lie on the wrong limbs. One that is named by a rig with a different skeleton is
reported as `anatomy.other_skeleton`, with both skeletons, and none of its parts are struck. The capsule is.

A rig still loads when its anatomy does not load (`docs/assets/pipeline.md`, "Without a dependency"). The fault in the file is
logged, `anim.rig.anatomy_unavailable` names the rig, and the character moves and is struck on its capsule, or on the parts of
another rig under it. Mending the file, or one that it `extends` or `includes`, while the game runs gives it its parts.

## What shots strike

`PosedHitBodySystem` gives every posed rig that names an anatomy one body holding the parts
(`docs/physics/rigid-bodies.md`, "A body made of parts"). Nothing is added by hand: `PosedHitBody` and the
`AnimSimulatedPoseConsumer` that has the pose evaluated on a server with no window come with the rig.

In a tick shots fly first, then physics and movement, then poses, then the parts are placed. A shot therefore meets the
pose last drawn, as it meets the capsule.

**The parts or the capsule, never both and never neither.** The capsule meets `Shot` until the parts exist, and again when
they go. An enemy whose rig is still loading is struck on its capsule. What else the capsule meets is untouched. The parts
are in the same collision channels as the capsule (`docs/physics/collision-channels.md`). Shots pass the parts of a
character whose own profile lets them through, from the tick after it takes that profile, in a seat too. A character with no `CharacterController` is
struck on its parts from the first pose.

| The character | What shots strike |
|---|---|
| Rig still loading, or no pose yet | The capsule |
| Mover made again, by a changed radius or a zone that came back | The parts, with no tick between |
| In a seat, so that its capsule is set aside | The parts, where the seat has them |
| Slowed or stopped by its own clock | The parts, where its slowed pose is. They are placed every tick |
| Moved by a relocation, a link or `PlaceEntity` | The parts, at once |
| Placed somewhere by writing its transform | The parts, there from the end of that tick |
| In a zone that has physics and no logic | The parts, held where they were |
| In a zone with no physics | Nothing. Its parts go with its capsule |
| Anatomy reloaded | The new parts, from the end of that tick |
| Anatomy or rig taken away, or the entity destroyed | The capsule if there is one, else nothing. No body is left |
| One of two rigs under it gone | The parts of the other. The capsule comes back with the last |
| Physics world full | The capsule, or the parts of another rig under it that did get a body. Counted by `PosedHitBodySystem::Refused`, logged when it starts and when it ends. The first refusal in a tick stops the trying until the next |

**Whose body it is.** An anatomy at or under a character is that character's body. The rig may be on a child, as a mesh is,
and several under one character add up: a hit on any of them names the character, and its capsule gives way until the last has
gone. So a rigged thing that hangs from a character with no anatomy, a creature on its shoulder say, also takes that
character's capsule, since nothing in the data tells the two apart. **What hangs from a character and is struck for itself
is a character of its own**: give it a `CharacterController`. Its parts then name it, and the one it hangs from keeps its
capsule. `CharacterPartsBodies` is the one owner of which capsules shots pass.

The parts are for queries. They stop nobody, wake nothing and push nothing, and a character is still stopped by its
capsule. A query that leaves characters out leaves them out, sight does not see them, and a splash names the character once.

**A gun of a game's own has to ask as a shot.** Pass `kShotQuery` as the query's `Collision`, or `"profile": "Shot"` to
`physics.trace`. The default asks for every channel, which the capsule is still on, so it is struck before the parts in it.

**Letting shots through.** Whether shots strike a character with an anatomy is its `CharacterController::Profile`'s to say.
`PhysicsWorld::SetCollisionFilter` on the capsule does not: the capsule's `Shot` is taken and given back with the parts.

**Which part was struck.** `HitRegionResolver::RegionStruck` answers for a projectile, and for a game's own guns:

```cpp
const GameplayTagId region = Regions.RegionStruck(
    world, { .Target = hit.Entity, .Region = hit.Region, .From = muzzle, .Direction = aim, .Distance = hit.Distance });
```

It is the region the hit itself names. Where the hit names none it is that of the first `HitRegion` the shot goes into
(`docs/gameplay/projectiles.md`, "Hit regions"), which is for characters with no skeleton. A character that has an anatomy
wants no placed regions: a hit on an arm that names nothing would find the one behind it.

## Between machines

Nothing here is sent. Each machine makes the parts of its own copy of a character from its own pose, and the authority's are
the ones that decide a strike. A client's pose follows the replicated facts, so its parts are near the authority's and not
the same. On one machine they are the same for any number of workers, with a window or without.

## Looking at it

`physics.debug.draw 1` draws the spheres, boxes and capsules the physics world holds, the nearest first, up to a limit
(`docs/physics/rigid-bodies.md`, "Seeing bodies"). A character's parts are orange and move with it. Its
capsule is dark orange while shots pass it, and bright when they strike it.

## Cost

256 characters of 18 parts, on a skeleton of 62 joints and all moving, take 0.77 ms a tick on one thread in a release build,
everything but evaluating their poses (`docs/physics/benchmarks/posed-hit-bodies.json`, made by `PosedHitBodyBench`). About
0.18 ms of that is moving the bodies. It grows with the parts and joints of the characters whose zones have physics, seen or
not. The bodies count against the physics world's 10,240, one for each rig that has an anatomy.

Where the shapes are for a pose and a scale is `PlaceAnatomyShapes` (`anatomy/PosedAnatomyShapes.h`), and each shape of a
binding names its part, for whatever else needs them.
