# Collision channels

What collides with what is data. Everything that collides carries a `CollisionFilter`
(`engine/include/physics/PhysicsTypes.h`): `Is`, the channels it is on, and `Meets`, the
channels it responds to. Two things meet when each is on a channel the other meets
(`FiltersMeet`). Either side can refuse, so a body says what may touch it without
everything else having to know of it.

A clip for characters is on World and meets Character. A shot is on Shot and meets every
channel, so it would strike the clip, but the clip does not meet Shot and the shot passes.

## Channels

There are 32, one bit each. Bits 0 to 7 are the engine's and 8 to 31, 24 of them, a game's.

| Bit | Channel | On it |
|---|---|---|
| 0 | World | static bodies and local collision sets |
| 1 | Prop | dynamic and kinematic bodies; a kinematic one is on World too |
| 2 | Character | a character's body and its movement |
| 3 | Shot | queries for what a shot strikes: projectiles and their splash, the backstop measure, and a game's weapon traces |
| 4 | Sight | queries for what is seen: perception and the sight measures |
| 5 | Debris | dynamic bodies that each machine simulates for itself (`docs/physics/rigid-bodies.md`, "Debris") |
| 6 and 7 | reserved | |

## Profiles

A profile is a named filter. The engine has six:

| Profile | Meets | Taken by |
|---|---|---|
| World | all but World | a collider that does not move |
| Prop | all | a collider with a dynamic `RigidBody` |
| Character | all | a `CharacterController` |
| Shot | all | an authored query that asks as a shot (`kShotQuery`) |
| Sight | all | an authored query that asks as an eye (`kSightQuery`) |
| Debris | World and Debris | a dynamic body that is `simulated_by` each machine |

A collider that names none takes the one its row says, with two exceptions that have no name. A kinematic body is on Prop
and World and meets all (`kPlatformCollision`), so that debris lies on it. A sensor does not meet Debris (`DefaultSensorFilter`), unless
it is a fluid.

"All" here is the engine's six channels and every channel a game adds, so a game's own
profiles decide alone what its channels meet.

A game adds channels and profiles in `physics.collision_profiles` assets, any `.sdata` under
its content root:

```json
{
  "type": "physics.collision_profiles",
  "version": 1,
  "data": {
    "channels": [ "Glass" ],
    "profiles": [
      { "name": "Player Clip", "is": [ "World" ], "meets": [ "Character" ] },
      { "name": "Pane", "is": [ "Glass" ], "meets": [ "Prop", "Character", "Shot" ] }
    ]
  }
}
```

Characters that find their own way do not steer around each other, so a crowd of them jams
(`docs/deferred.md`, "Agents that steer around each other"). Let them pass through each other and still be in a
player's way:

```json
"channels": [ "Enemy" ],
"profiles": [
  { "name": "Enemy", "is": [ "Enemy" ], "meets": [ "World", "Prop", "Character", "Shot", "Sight" ] }
]
```

They are declared with the rest of the content vocabulary (`DeclareContentVocabulary`),
before a scene loads: in a running game, in each Kyusu document and in the cook. All files
are read before any profile is made, in asset path order, so a profile may name a channel
from another file. The World resource `CollisionProfiles` holds the result. Declaring the
same again is fine; a name already taken by a different profile, the engine's included, an
unknown channel, or a 25th channel is reported and left out, and the first stands.

They are read once, when a game starts or Kyusu opens a document. Content hot reload does
not read them again: after an edit, restart the game or reopen the document.

`Collider` and `CharacterController` have a `profile` field, saved in the scene by name.
Kyusu offers the loaded profiles and None, which derives one as above. A scene that names a
profile the content does not declare is refused, by the cook, by Kyusu and by a running
game, with `'profile' names collision profile '<name>', which this content does not
declare`.

## Who asks

| Who | Its filter | Where the rule is asked |
|---|---|---|
| A body in the step | `BodyDesc::Collision`, or its motion's default | `BodyPairFilter::CanCollide` |
| A character's move | `CharacterMoverConfig::Collision` | `MetBodyFilter`, beside its static source |
| A query with a `PhysicsQueryFilter` | `PhysicsQueryFilter::Collision` | `QueryBodyFilter` |
| What enters a sensor | the body's or the character's | `MetBodyFilter` |

- **Queries** default to `kAnyQuery`, on every channel and meeting every one but Debris: it strikes anything else that
  meets anything. `kShotQuery` and `kSightQuery` are on one channel and meet all, so the body
  alone decides. `IncludeTriggers`, `IncludeCharacters` and the static source apply as well.
  A query given no `PhysicsQueryFilter` strikes every body.
- **Authored queries** (`physics.trace`, `physics.overlap`, `physics.clear_path`) take a `profile` by
  name, one of the engine's or the content's, and ask as `kAnyQuery` without it. A name nobody declared
  answers `InvalidArguments`. `physics.clear_path` leaves characters out whatever it asks as.
  `physics.trace` also takes `triggers`, which says which triggers end the ray: `all` unless given, `fluids` for a
  fluid volume at its surface, or `none`. On a miss its `point` is where the ray ended.
  `physics.ray_end` answers that point alone, struck or not, as for the end of a beam.
- **A sensor** senses what it meets and what meets it. To choose by gameplay tag instead, give it a
  `SensorFilter` (`docs/physics/sensor-overlaps.md`).
- **The static source** (`docs/physics/rigid-bodies.md`, "Static collision") is a separate
  choice: which static geometry, not which channels.
- **A body made of parts** (`docs/physics/rigid-bodies.md`, "A body made of parts") is on Character and
  meets Shot alone unless told otherwise (`kShotTargetCollision`), so shots strike it and sight does not.
- **When.** `PhysicsWorld::SetCollisionFilter` changes a body's filter while it lives, for the next step
  or query on. It wakes the body and what may rest on it, so a crate asleep on a floor that stops meeting
  props falls. A body the step does not collide, a character's capsule or one made of parts, wakes
  nothing. Setting what it already has does nothing. An image through a link takes the change at once.
- **A character** is its body's filter: `SetCollisionFilter` on `CharacterMover::Body` changes what
  strikes it, what stops it and what senses it together. A mover made again, as when its zone comes back,
  has the filter of `CharacterController.Profile`. For a character with an anatomy the profile alone says
  whether shots strike it, on its parts in place of its body (`docs/gameplay/anatomy.md`).
- **Editing the component's profile**, a collider's or a character's, changes the filter on the next tick
  (`docs/physics/rigid-bodies.md`, "Editing a live body").

Every default profile meets Shot and Sight, so naming those channels changed nothing.

## How the step decides

Object layers stay the coarse first test (`LayersPair`, `PhysicsLayers.h`): static never
meets static, and in the step a character's capsule meets nothing. Other characters meet it as they
move. Channels narrow what layers pair and never add to it.

A body's two masks are the two ids of its Jolt `CollisionGroup`, which every body has.
The rule is asked by a pair filter, which a body has only while it has something to say
(`docs/physics/rigid-bodies.md`, "Pairs that pass through each other"), and masks other than
a default of its layer (`kLayerDefaults`) are something to say. A character's capsule and a body made of parts never have one for their channels, as the
step asks nothing of them. Back on the default it drops the filter, unless it has
another reason for one; `PhysicsWorld::PairFilterCount` says how many have one. One filter is
enough to ask for both bodies. Two bodies without one are not asked and collide as their layers pair, which is right only
because the defaults meet wherever layers pair. `PhysicsLayers.h` asserts that at compile
time against the live table, and `CollisionChannelTable` against the table as it stood
before channels.

The cost is in `docs/physics/rigid-bodies.md`, "Collision channels".
