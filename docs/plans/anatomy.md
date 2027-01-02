# Bodies: hits that follow the pose, ragdolls, and feet that find the floor

Date: 2026-12-23. Status: approved 2026-12-23, with B11 and B12 added that day. B1 to B7 are built, and the engine half of B10; nothing else is.
Scope: how a character's body is described, what reads that description, and how it is edited.
Code read at `b22028b87` (ABI 221); Loss Function at `38d2897`. Numbers marked *est.* are not measured.
A second reviewer read it against the code, then its author did; what changed is at the end.

## What a player and a designer get

**A player sees**

1. A killed enemy goes limp from the pose it was in, carrying the speed it had. It slides down
   stairs, hangs over ledges and pushes loose props.
2. Characters walk through bodies on the floor. Shots still hit them.
3. A body that reaches a portal goes through it whole.
4. A shot strikes what is drawn. The Praying Man's head is where his head is, mid-lunge included.
5. Feet stand on stairs and slopes, and a head turns to look at what its owner is watching.
6. A foot that is down stays where it landed. The next step is aimed at where the character will be.

**A designer sees**

7. A **Body** view in Kyusu's Animation workspace. The character stands there with its parts drawn
   over it: capsules on its limbs, a coloured fan at each knee, a cone at each shoulder. Everything
   is set by dragging those.
8. A first guess to correct, never a result to accept. The view offers ghost parts fitted to the
   mesh. A part changed by hand is never changed back.
9. **Go limp**, in the same view, from whatever frame is showing. Grab the body and throw it. Change
   a joint while it lies there and it moves to suit.
10. One description. Moving the head's capsule changes where a headshot lands, how the body falls and
   what looks at the player.

**Done when** the owner opens a character with no body, gives it one, and watches it fall down
stairs, with nobody's help and without reading a file.

## What is wrong today

- A character's hit parts are child entities placed by hand. They follow where it stands and not
  what it is doing (`docs/deferred.md`, "Hit regions that follow animation").
- A shot has to strike the character's capsule before its parts are looked at, so a head that leans
  out of the capsule cannot be shot.
- Which part was struck is worked out by reading every hit region in the world
  (`HitRegionResolver::Resolve`), once per strike, in two places: projectiles and the game's guns.
- Dead enemies vanish on the tick they die (`CombatantLifeSystem::Die`).
- A skinned mesh is culled by its rest pose, recorded twice in `docs/deferred.md`. A body lying down
  is far from its rest pose.
- Dragging a limit or a radius in the view exists, in the level editor only
  (`PropertyHandles`, 490 lines). The Animation workspace has its own copy of the projection that
  dragging needs (`ProjectAnimationViewportPoint` beside `ViewportMath::WorldToPixel`).
- Feet slide. In the Praying Man's walk clip his left foot stays still beneath him for about a third of
  the cycle while touching the floor, which drags it roughly 20 cm a stride at walking speed (read
  from the clip, not measured in play).
- Only a box collider has resize handles, and a swing and twist joint's cone is not drawn.

Adding a ragdoll file, an IK file and a hit region list would describe the same arm three times.

## Tried on the Praying Man first

A throwaway script fitted capsules to his mesh with one set of rules and nothing tuned for him.

- It made 18 parts from 62 bones. The shins lean, the blade tips and the top of the head poke out, and
  the thighs came out different sizes.
- **It weighed him by his vertices, and that misled it.** Between 85% and 100% of each part's vertices
  lay within 3 cm of its capsule, yet from ahead a quarter of his outline had no shape on it: hips,
  shoulders, inner legs and half of each blade. His vertices crowd into hands and spikes, so large
  smooth skin barely counted. A fit is weighed by area of skin, and so is any figure for how good it is.
- **The skin of his hips had no part.** A tenth of his skin moves with bones that stand at one place and
  carry both spine and legs. It is the pelvis's, on the bone that holds them all (`Bone`).
- One capsule does not follow a curved blade. The guess gives it one, and a designer splits it.
- **His feet are not attached to his shins.** In his skeleton they hang from two control bones
  under the root. A ragdoll or a leg solver that trusts the skeleton leaves his feet behind.
- All 62 bones are called `Bone.0xx`. A list of bone names is unreadable, for him at least.

So fitting is worth having and not worth trusting, what a part *hangs from* has to be something a
designer can see and change, and the tool has to be the model rather than a list.

## Decisions

| Question | Decision | Why not the other way |
|---|---|---|
| How many descriptions? | One asset per skeleton, an **anatomy**. Hits, ragdolls and limbs read it | Three files drift apart, and each needs a tool |
| Whose hierarchy? | Each part says what it hangs from | The skeleton's is wrong for the feet above, and control bones are common |
| What can a joint be? | Stiff, hinge, or cone with twist | These cover a body. The physics side has all three |
| Where does the first guess come from? | The mesh's skin weights, offered as ghosts | Generated silently, it hides mistakes. Left out, eighteen capsules are placed from nothing |
| Jolt's own ragdoll class? | No. Bodies and joints through `PhysicsWorld` | It would be a second way to hold a joint, with its own rules for portals, zones and breaking |
| Are ragdoll parts entities? | No. One entity, one component | `docs/gameplay/attachments.md` already rules joints are not entities |
| What does death do? | The game leaves a body behind and destroys its enemy as it does today | Kept alive, every system in the game must learn to ignore the dead |
| Do bodies block characters? | No. Their profile is a Prop that meets World, Prop and Shot, and neither Character nor Sight | It is data, so a game can choose otherwise |
| How are shots tested? | Against one kinematic body made of the posed parts | Tested after the capsule is hit, as today, a head that leaves the capsule cannot be shot |
| How heavy is each part? | One weight for the character. Parts share it by size, evened out by Jolt's own steadying function | That function holds a part to between 0.8 and 1.2 of what it hangs from. A weight set by hand per part would be overruled, and a control that does nothing is worse than none |
| How do feet stop sliding? | Steps found in the clips, planted feet held, the next landing predicted | Matching playback speed to ground speed helps only when both feet agree with one speed, and turning breaks it |
| Motion matching? | No | It chooses among a large set of clips. The Praying Man has nine for moving and standing |
| Does IK need pole vectors? | No. The knee's fan already says which way it bends | A second answer to the same question |
| Where does IK run? | On the composed pose, in the fixed tick | Done at draw time, shots would miss the leg they see |

## The anatomy

```json
{
  "id": "...", "type": "anatomy", "version": 1,
  "data": {
    "skeleton": "asset://meshes/praying_man/praying_man.sskel",
    "mass": 90,
    "parts": [
      { "name": "pelvis", "bone": "Bone", "region": "lf.region.torso",
        "shapes": [ { "type": "capsule", "radius": 0.16, "half_height": 0.03 } ] },
      { "name": "shin_l", "bone": "Bone.010", "hangs_from": "thigh_l", "region": "lf.region.leg",
        "shapes": [ { "type": "capsule", "radius": 0.06, "half_height": 0.16 } ],
        "joint": { "type": "hinge", "axis": [-1, 0, 0], "min": 0, "max": 130, "grip": 0.1 } }
    ],
    "limbs": [
      { "name": "leg_l", "tip": "foot_l", "does": "plants" },
      { "name": "head", "tip": "head", "from": "chest", "does": "looks" }
    ]
  }
}
```

Parts and limbs are keyed by name, so a variant changes one part through the existing composition
(`docs/assets/composition.md`): a list where they are first written, a map of names where a variant patches them.
Sizes are metres in the bone's frame, with the scale the skeleton was exported at taken out (his is 0.27). Bones bind through the lookup sockets use, with the same located
warning for a bone that is missing or named twice. Left and right are matched by where parts stand, so
nothing about mirroring is stored. A shape can name its own region where it differs from its part's, which
is how one torso has a front and a back. The rig names its anatomy, and a `Ragdoll` can name one
without a rig.

## Who owns what

| Thing | Owner |
|---|---|
| The parts, joints and limbs of a skeleton | `AnatomyData`, a data asset |
| Names turned into joint indices, pairs that never meet | `AnatomyBinding`, once per asset and skeleton |
| Where the parts are this tick | The pose slot (`AnimPosePool`), as now |
| The body shots strike | `PosedHitBodySystem`, in `anatomy/` |
| The bodies and joints of a limp character | `RagdollSystem`, in `ragdoll/`, through `PhysicsWorld` |
| Bending a limb to a point | A pure function in `anim/`, given plain joint ranges |
| What a limb reaches for | `PoseGoalSystem`, in `anatomy/` |
| When and where each foot lifts and lands in a clip | A pure function in `anatomy/`: clip and anatomy in, steps out. Kept with the binding |
| Where a planted foot is held | `PoseGoalSystem`, in the space of what the character stands on |
| Fitting parts to a mesh | A pure function in the editor's authoring library: vertices, triangles, weights and skeleton in, parts out, all weighed by area of skin |
| What happens at death | The game |

`anim/` and `physics/` still do not know each other. `anatomy/` and `ragdoll/` sit above both, as
`carry/` sits above physics now. A layering rule holds that.

## How each piece works

**The order of a tick.** Shots and abilities, then physics, then movement's poses, then limbs, then
the body that shots strike. So the next shot meets the pose last drawn, as it meets the capsule now.

**Hits.** A posed character with an anatomy gets one kinematic body holding its parts. It sits on
the backend's character layer, which touches nothing by itself, so a query that leaves characters
out leaves this out too. Its profile meets only Shot. One new `PhysicsWorld` call sets the parts and
the body together, at once, and wakes nothing: `SetBodyTransform` would keep every prop and corpse
near an enemy awake. A ray or a sweep then returns the part it struck and its region. Splash still
names the character once, as now.

The system that owns this body also decides whether the capsule meets Shot: it does until the parts
exist and again when they go, so an enemy that is still loading can be shot. That needs a way to
change a body's profile while it lives.

`HitRegion` stays for characters with no skeleton (the Soldier and the Threader are boxes). One
function answers "which part was that" for projectiles and for a game's guns, and looks for hit
regions only when the strike did not name a part.

This changes play: **a shot between his legs misses.** Today it hits his capsule.

**Poses count.** A server with no window evaluates poses for characters with an anatomy. Layers that
play only where there is a window are added last, to a copy for drawing, so hits do not depend on
them. 256 characters pose in 1.84 ms on one thread and 0.42 ms on seven (measured earlier).

**Going limp.** `ragdoll.leave {target, seconds?}` queues a request. It is met just before
the tick's destroyed entities go: an entity is made with the target's place and mesh, a copy of its
pose, and a `Ragdoll`. Each part starts where it is, at the speed its last two poses give it. After
each physics step the bodies' places are written to the pose slot, so drawing and shadows need no
change. The entity follows the main part's position.

- Parts that hang from each other never meet. Pairs already touching at the start do not meet for the
  body's life, since his hands start clasped.
- A part can start through a wall, as a 1.1 m blade does. The line from the part it hangs from to it
  is tested, not overlap: levels are shells, so a limb wholly behind a wall overlaps nothing. A part
  across a wall ignores it and is drawn back until the line is clear. A foot that only touches the
  floor keeps the floor.
- Before the bodies are made, their weights and inertia go through Jolt's steadying function
  (`RagdollSettings::Stabilize`), behind one call on `PhysicsWorld`. Bodies and joints stay ours.
- Water lifts one body per entity, and only an entity with a `RigidBody`. A ragdoll has many bodies and
  no `RigidBody`, so it would drop to the bottom as if through air. B7 has water follow bodies as portals do
  (`docs/physics/rigid-bodies.md`, "Body groups"). Rings and splashes still follow entities that have a `RigidBody`, so
  B8 decides what a ragdoll that falls in shows.
- Shots treat a body as a body. `StruckLevel` asks the struck body, where guessing from components
  would call it a wall.

**Portals.** The portal code follows one body per entity. A ragdoll is eighteen bodies on one entity,
and jointed bodies are held out of openings altogether. So first the code learns to follow bodies, in
groups with one that leads. Single bodies and vehicles become groups of one, and nothing changes in
play. Then a ragdoll is a group that crosses when its main part does, joints kept. Chains stay as they
are: `docs/plans/physics-overhaul.md` 6f plans a joint that reaches through the link for those.

**Limbs.** After the layers are blended there is one more step:

- *Plants*: a ray, on the owner thread, below each foot along the character's up; the pelvis drops to
  let the lower foot reach; each foot keeps the height its clip lifts it to and tilts to the ground.
  The mover climbs a step of up to 0.35 m in one tick, so the pelvis eases there instead of jumping.
- *Looks*: a turn shared along a chain, each joint inside its own cone.
- *Reaches*: a tip to a point, a socket or an entity.

Goals ease in and out and are switched by the same conditions the rig uses elsewhere. `anim.look` and
`anim.reach` are leased verbs, like `anim.hold`. Blends start from the layers' own poses, so a goal
is never blended on top of itself.

**Steps.** This follows what Valve published for Half-Life: Alyx ("The Right Foot in the Wrong Place",
SIGGRAPH 2021), without its motion matching.

- When an anatomy meets a clip, each foot's steps are found once: when it lifts and lands, where, and
  its path between as a share of the step. Nothing is authored and no format changes.
- A foot that is down is held where it landed, in the space of what is under it, so a lift or a moving
  platform carries it. It lets go when it lifts, when the leg would pass its reach, on losing the
  ground, and when the character is moved by a portal or a teleport.
- When a foot lifts, the clip says how long until it lands. Where the character will be then comes from
  its path if a navigation agent moves it, and from its velocity if not. A linked ray finds the ground
  there, and the foot swings to it with the clip's own lift and timing. A change of mind moves the
  landing until late in the swing.
- Alyx slowed characters to suit their steps. Here movement sets the speed and animation follows. So a
  step stretches only so far, and past that the foot lets go early or slides.
- Clips in a blendspace share one phase. Their steps blend where each foot steps as often in each clip;
  where not, the heaviest clip's are used and the binding warns.
- A foot meant to drag can be marked *drags*, and is left alone.
- A character with feet reports its real landings to `FootfallLog`. Counting by distance stays for those
  with none, such as a first-person player.

**Draw bounds.** `PosedWorldBounds` joins the whole mesh's box under every joint, so it can be far
bigger than the character, and only outlines use it. Each joint gets the box of the vertices it moves, worked out as the
mesh loads. Both users take the tight one.

## The Body view

A ninth lens beside Rules and Layers. The stage is the tool, and the card shows the part you clicked.

Parts and joints are built (`docs/editor/animation-workspace.md`, "The Body lens"). Limbs come with B10 and *Go limp* with
B8. Two things differ from the text below. A part's shape and its joint are dragged at the same time, with no switch
between them. A cone is drawn as two flat fans crossing at the joint, one for each of its widths, since a dome over a cone that
leans past a right angle folds back over itself and cannot be read. Pointing at a width's knob draws the limb where it would
stop. An oval is turned by a number on the card and not by hand.

- **Parts.** Ghosts show the guess, with one slider from *few* to *many*. Click a ghost to keep it, or
  keep all. Drag a capsule's ends or its side. Click a bare limb to add a part there. With **Mirror**
  on, the other side follows. A shape changed by hand is marked, and the slider leaves it alone.
- **Joints.** Click a knee: a fan with two edges to drag. Click a shoulder: a cone, wider or taller by
  the edge of each fan. A pale band shows how far the character's own clips bend it, so a limit that would fight
  an animation is visible. A line runs from each part to what it hangs from; drag its end to another
  part to change that. Where the guess disagrees with the skeleton, as at his feet, the line says so.
- **Limbs.** Click a foot, a hand or a head and choose *plants*, *drags*, *reaches*, *looks* or nothing. Drag a
  ramp under the foot, or a target for the others, and see it.
- **Go limp.** From the frame showing. Grab, throw, shove. Let it fall down the stage's stairs. Edits
  apply while it lies there, and *Stand* returns to the clip.

With B11 the deck shows a bar for each foot, filled while it is down, so a step found wrongly is seen
where it happens.

The card holds a name, what a hit here counts as, and how it bends, in those words. The whole body has
one weight.
Numbers for each are folded beneath. Problems are said on the part: "the left foot hangs from nothing",
"this knee's clips bend 20° past its limit". Every drag is one undo, and Escape cancels it.

## Limits

| Limit | Value | Past it |
|---|---|---|
| Parts in an anatomy | 32 | The asset is refused with its name; the view stops offering |
| Bodies left behind (`ragdoll.max_kept`) | 32 *est.* | The oldest out of view goes, else the oldest. Counted, logged once |
| Physics bodies left for others | 1,024 of the world's 10,240 | A ragdoll that would go below it is not made, the mesh is not left, and it is counted |
| Skinned poses in a frame | 128, as now | A body asleep keeps its last pose without spending one. 32 falling at once spend 32, and past the budget poses are held, as now |
| How far a step may stretch | 1.5 times its length *est.* | The foot lets go early, and is counted |
| Seconds a part ignores a wall | 1 | It meets the wall again, and is counted |

A body asleep costs no solving. Bodies go with their zone and are not saved.

## Tickets

In order. Each is one pull request, merged before the next starts, with focused tests, the code
checks and a cold reader. Gemini's quota is out until about 2026-12-26, so tickets merged before then
say they went without it.

| Ticket | You see | Debt it removes |
|---|---|---|
| B1. Dragging a shape belongs to every editor | Capsule and sphere colliders resize in the level view. Ball joints show their cone | The second projection, the second wire capsule. `PropertyHandles::OnInput` (26) and `Publish` (20) split by kind. Half of "Handles for a joint's points" |
| B2. Poses count in the simulation | Limbs no longer vanish at the edge of the screen | Both culling entries. The per-layer transition leaves `EvaluateAnimPose` (24). The one switch that stood for "has a window" and "needs a pose". `PosedWorldBounds`, too big to cull with |
| B3. A body shots strike | Nothing yet; B4 uses it | "Authored physics queries on a channel". Profiles that cannot change while a body lives. Guessing what is level from components |
| B4. The anatomy, and the Praying Man's hits | Headshots land through a lunge. `physics.debug` draws the parts moving | His three placed regions. The region lookup written in two places. "Hit regions that follow animation" |
| B5. The Body view | Parts and joints, edited on the model | B4's hand-written file gives way to one made in the view |
| B6. Joints that grip (built) | Hanging props stop swinging; a swing and twist joint, and a character's cone, can be wider one way | The circular-only cone, which the backend never needed. The cone drawn twice |
| B7. Portals and water follow bodies, in groups (built) | Nothing: a change of structure, proven on props and vehicles | One body per entity, assumed by portals, relocation and water |
| B8. Going limp | Dead enemies fall. Go limp in the Body view. A part's joint gets its `grip` | "A character's collision profile at a link's exit" |
| B9. Bodies through portals | A body falls through a floor portal whole | The refusal B8 leaves at portals |
| B10. Limbs | Feet on stairs, a head that watches you. **The engine half is built** (`docs/gameplay/anatomy.md`, "Limbs"); the Limbs tool in Kyusu and his feet and head are left | None old. It lands on the split B2 made and adds no second solver, ray or range |
| B11. Planted feet stay put | No skating. Footsteps sound when a foot lands | Footfalls guessed from distance for characters that have feet |
| B12. Steps aim ahead | Steps land on the stair, not across its edge, and lead into turns | None old. It uses B11's steps and B10's solver |

`grip` in the anatomy, as in the example above, is not in B6. It does nothing until a character can go limp, and a control that
does nothing is worse than none, so it comes with B8. What it needs of the physics is built.

B3 and B7 show nothing by themselves. They are apart because each changes something every shot or
every prop uses, and is easier to get right alone.

**What each must prove**

- **B2:** the same poses with 0 and 7 workers, and with and without a window, using a rig that has a
  window-only layer. Cost at 256 characters, most of them out of view, before and after.
- **B3:** one test per kind of query: no characters, any channel, sight, shot. A prop beside the body
  stays asleep. Cost at 256 characters; the gate is 1 ms *est.*
- **B4:** a lunge test that fails on today's code. An enemy still loading can be shot.
- **B5:** the fit on the Praying Man and on a plainly built skeleton. A cold reader given only the
  screen says what each mark means.
- **B6:** a pendulum on each kind of joint that grips comes to rest and sleeps, and without grip still swings. A real joint
  leans as far each way as `SwingLimit` says.
- **B7:** every existing portal, water and vehicle test unchanged.
- **B8:** clasped hands, standing feet, a blade through a wall, a zone unloading beneath a body, the
  limit and one past it, and water. Thirty dropped bodies all come to rest and sleep within ten
  seconds *est.*, blades included. Cost with 32 falling at once. An enemy that dies partway through a portal leaves no body until B9.
- **B9:** floor to wall, a portal closing on a body halfway, and 2 km from the origin.
- **B10:** a goal out of reach, a straight leg, a foot over a ledge, a gravity change, a stair climbed
  without a jump. Cost at 256.
- **B11:** how far planted feet move, for each of his clips and speeds between them, before and after. A
  moving platform, a teleport, a stop, turning on the spot.
- **B12:** the predicted landing against the real one, on a path, on stairs, and with the direction
  reversed mid-step.

Loss Function changes with B4 (his anatomy), B8 (every enemy with an anatomy leaves a body), B10
(his feet and head) and B11 (his footsteps).

## Compatibility

New asset type. The rig gains one optional field. The two joint descriptions gain fields whose
defaults behave as now, and saved joints load unchanged. Query results and joint descriptions are in
the SDK, so B3, B6, B8 and B10 at least move the ABI number. No existing cooked format changes.

## Left out

Each gets an entry in `docs/deferred.md` with the ticket that makes it possible.

- **Shots pushing anything.** What a projectile does to physics is out of scope, by the owner's decision
  of 2026-12-23. A body falls with the motion it had, the killing shot adds none, and shots at a body on
  the floor hit it without moving it.
- **Knocked down and getting up.** The parts allow it, but it needs a get-up clip, and none exists.
- **Bodies on other players' machines.** Each machine would drop its own, and they would differ.
- **Limp but trying to stand**, driven by motors at each joint.
- **Hands on a wheel or a ledge.** *Reaches* is the piece they need.
- **Worn items on a body.** They go with the enemy, as today. A body has no rig to hang them from.
- **A weight for each part.** It needs a steadying step of our own in place of Jolt's.
- **Carrying or dragging a body.** Carrying holds one body per entity.
- **Stepping on the spot to follow a turn.** B11 lets the foot go; it does not invent a step.
- **Limbs with three or more bends**, such as a tail or a spider's leg.

## Where this is likeliest to go wrong

- **Shaking bodies.** Joint limits, overlaps and light parts on heavy ones all cause it. Go limp shows
  it while the limit is being dragged. The blades, 1.1 m long on thin arms, are the hard case.
- **Portals (B7, B9).** Every prop and vehicle uses that path.
- **Feet that hold on too long (B11, B12).** A foot kept a moment late looks worse than a small slide, so
  letting go is the default whenever the two disagree.
- **Misses that feel wrong (B4).** Shots pass where the capsule used to catch them. If enemies become
  too hard to hit, the shapes can be fattened in the view.

## What the reviews changed

The second reviewer:

- The portal ticket was described as a small generalisation. It is not: it is now two tickets, one
  with no change in play, and chains are left to the plan that already owns them.
- The struck body would have been hit by rockets and room checks that leave characters out, and would
  have kept everything near an enemy awake. It moved to the character layer and got its own call.
- Nothing had said how the capsule stops meeting shots. An enemy still loading would have been
  impossible to shoot.
- "Ignore the wall until clear" would have dropped feet through floors.
- Splash was said to return a part, worn items were said to follow, and the limbs ticket claimed a debt
  that is not there. All three were wrong.
- The second ticket was five tickets' worth. It is three.

The author, reading it again:

- Bodies would have sunk through water as if it were air.
- `PosedWorldBounds` was to cull every mesh. It is far too big, and would have drawn characters that are
  out of view.
- "How heavy" for each part would have done almost nothing once Jolt steadied the weights. It is gone,
  and so is a stored list of mirrored parts, which can be worked out.
- Sleeping bodies cost no solving but would still have spent a quarter of the pose budget.
- The profile bodies use was called data and never written down.
- Climbing a stair would have thrown the hips up 0.35 m in a tick.
