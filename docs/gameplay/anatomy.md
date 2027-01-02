# Anatomy: what a character's body is made of

An **anatomy** says what parts a character has: which bone each moves with, what shape it is, what a hit on it counts
as, how it hangs from the next one, and which of its limbs do something by themselves. One file holds it, one for each
skeleton. Shots read it, and so do feet, heads and hands. Ragdolls are a later ticket of `docs/plans/anatomy.md` and will
read the same file.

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
- more than 12 limbs (`kMostAnatomyLimbs`)
- a limb whose `tip` or `from` is no part's name, whose tip does not hang below its `from`, or that `does` nothing known
- a limb that plants or reaches and does not have two parts that bend above its tip, or one that looks and turns nothing
- a part that two limbs would turn
- a limb with a condition that cannot be read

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

## Limbs

A limb is a tip, the parts that turn to put it somewhere, and what it does:

```json
"limbs": [
  { "name": "leg_l", "tip": "foot_l", "does": "plants" },
  { "name": "head", "tip": "head", "from": "chest", "does": "looks" },
  { "name": "arm_r", "tip": "hand_r", "does": "reaches",
    "when": [ { "fact": "Armed", "compare": "eq", "value": false } ] }
]
```

| Field | Says |
|---|---|
| `tip` | The part that is put somewhere: a foot, a head, a hand |
| `does` | `plants`: finds the ground. `looks`: faces what it is given. `reaches`: goes to what it is given |
| `from` | The first part that turns. Without it, a limb that plants or reaches turns the nearest two parts above the tip that bend, and one that looks turns the tip alone |
| `when` | The conditions of a rig's rules (`docs/gameplay/animation.md`), read from the rig that names the anatomy. The limb eases back to the clip while they do not hold. Without it they always do |

A variant changes, adds or removes one limb by its name, as it does a part. `PoseGoalSystem` does the rest: no component is
added by hand. It changes the pose the simulation has, after the layers are blended and before the parts are placed, so a
shot meets the leg that is drawn. No limb turns a joint further than the range it has, and a clip that does is brought inside
it for the joints of a limb that is doing something.

**A foot that plants** finds the ground under it along the character's own up, up to 0.45 of the leg's length above and below
the ground its clip was made for. That ground is the bottom of the character's capsule, or the rig's origin where there is no
character. The foot keeps the height its clip lifts it to over what it finds, and tilts with it as far as its own joint goes.
What it stands on is its sole, read from the tip's shapes: a foot without shapes stands on its joint. The whole
figure drops so that the lower foot reaches. A foot over nothing within that distance, over something it is inside of, or
of a character in the air or in a seat, eases to the clip. Ground steeper than the character can walk counts as level where it was
found. The feet see what the character's capsule meets, except characters, and look through openings. Where the character's
up changes in the rig's space, ground kept against the old one says nothing under the new, so each foot keeps only the height
it was shown at and eases from there. A host without physics poses looks and reaches, and its feet keep to the clip.

**A head or a hand** follows what two verbs give it:

| Verb | Gives |
|---|---|
| `anim.look {who, target or point, limb?, socket?}` | Every limb of `who` that looks, or the one named. A target is looked at where it aims from |
| `anim.reach {who, limb, target or point, socket?}` | The limb named. A target is reached at its origin, or at a socket of its rig |

`who` is the entity with the rig. Both are leases, held until their holder lets go, and can be moved while they are held. When two
holders want one limb the latest to ask has it, and the one before gets it back when they let go. Someone who asks twice
holds one goal. A target that no longer exists, or a socket its rig no longer has, lets go. A point is a place in the world. One that is
nearer through an opening the character can see into is faced where it is seen, one opening deep, so whoever goes through
goes on facing the same thing. A character's socket is where the pose puts it before that character's own limbs move, so two
that reach for each other's hands do not depend on who comes first. The target's rig has to have that socket, and needs no anatomy.
Asking for the socket has the target posed for the simulation from then on. Goals move the character's own body. A
[view model](view-models.md) standing in for it on one machine does not follow them.

A look is shared evenly along the chain, and each joint that runs out of room leaves the rest to the others. It eases as a yaw
and a pitch against the character's up, so a neck that cannot pitch still turns all the way to what is above and aside. What is
right behind is looked at over the shoulder the head is already turned to, and what is straight overhead without turning round. A
reach that is too far stretches the limb toward it.

**Easing.** `anim.goal.plant_seconds`, `reach_seconds` and `look_seconds` say how long most of a change takes, in the
character's own time: one that is slowed eases slowly, and one that is stopped not at all. Ground that a foot has is kept in the
world while the character moves over it, so when the capsule climbs a step in one tick the hips follow over several. A hand
follows a point that moves, but what moves farther in a tick than the whole limb in `reach_seconds` (a goal moved by an
update, or a place seen through an opening giving way to the direct one) has jumped, and the rest of the way is eased.
That is measured from the character, so one who runs past a fixed point trails it: an arm of 0.6 m keeps up to 4 m/s.

**What is kept.** `PosedLimbs`, on each rig whose anatomy has limbs, holds how far each limb has come. All of it is in the rig's own
space, so a crossing or a teleport needs nothing done to it. It is neither saved nor sent. A loaded or late
character starts from its clip and eases, in a tenth of a second or so. `LimbGoals`, on whoever was given a goal, is sent
and not saved: whoever holds a lease takes it again after a load.

| Limit | Past it |
|---|---|
| 12 limbs in an anatomy | It does not load, and the fault says so |
| 8 goals held for one character | The verb answers `no_room` and nothing changes |
| A limb whose bones the skeleton lacks | That limb is left out and `anatomy.limb_unbound` says so once |
| A limb with a joint bound mirrored or scaled unevenly | The same: turning cannot pose it |
| A limb that starts at the part that hangs from nothing | It does not load, and the fault says so |
| A condition the rig cannot answer | That limb does nothing, and the fault is logged once for each anatomy and rig |

The mathematics are `ReachWithTwoBones` and `TurnChainToFace` (`anim/LimbSolver.h`), which know nothing of characters.

## Between machines

Of a character's body only the goals of its limbs are sent, and each machine moves the limbs of its own copy. Each machine
makes the parts of its own copy of a character from its own pose, and the authority's are the ones that decide a strike. A client's pose follows the replicated facts, so its parts are near the authority's and not
the same. On one machine they are the same for any number of workers, with a window or without.

A client predicts `anim.look` and `anim.reach` for the character it owns by holding the goal in its own `LimbGoals`. What the
authority changes there overwrites the same fields of the client's. A goal the authority never takes is let go with the lease
that held it, as when the authority refuses the ability that asked. A goal the client let go of and the authority still holds
is not sent again (`docs/deferred.md`, "A limb's goal the owner let go of too soon").

## Looking at it

`physics.debug.draw 1` draws the spheres, boxes and capsules the physics world holds, the nearest first, up to a limit
(`docs/physics/rigid-bodies.md`, "Seeing bodies"). A character's parts are orange and move with it. Its
capsule is dark orange while shots pass it, and bright when they strike it.

## Cost

256 characters of 18 parts, on a skeleton of 62 joints and all moving, take 0.77 ms a tick on one thread in a release build,
everything but evaluating their poses (`docs/physics/benchmarks/posed-hit-bodies.json`, made by `PosedHitBodyBench`). About
0.18 ms of that is moving the bodies. It grows with the parts and joints of the characters whose zones have physics, seen or
not. The bodies count against the physics world's 10,240, one for each rig that has an anatomy.

Limbs cost what moves. 256 walking characters with two feet and a head each take 1.09 ms a tick on one thread and 0.61 ms
with four workers, in a release build and over the 0.005 ms the same crowd takes with no limbs
(`docs/physics/benchmarks/pose-goals.json`, made by `PoseGoalBench`; the middle of three runs on 2026-12-29, with the
machine's load average near 9). 0.33 ms of either is the 512 rays and the goals, on the owner thread; the rest is solving
and posing, which is what the workers share. One thread is just over the 1 ms profile gate, and the rays and goals are
the part to attack, being what more workers do not shorten. A character whose anatomy has no limbs has
no `PosedLimbs`, casts no ray and is not posed; each tick only its rig is asked whether it has any.

Where the shapes are for a pose and a scale is `PlaceAnatomyShapes` (`anatomy/PosedAnatomyShapes.h`), and each shape of a
binding names its part, for whatever else needs them.
