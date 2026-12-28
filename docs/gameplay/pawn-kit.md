# Pawn kit

The pawn kit gives each player a body. The engine already decides who needs
one (`ParticipantLifecycle`); the kit answers with which prefab the body is,
where it stands, and when there is somewhere for it to stand.

It is opt in. A game without a player body, or with its own rule for one, does
not add it.

## Opting in

```cpp
void MyGame::OnRegisterVocabulary(World& world)
{
    InstallPawnVocabulary(world);       // the arrival.start tag
}

void MyGame::OnStart(Engine& engine)
{
    Pawns = &AddPawnKit(engine);        // the engine asks it for bodies from here on
}

void MyGame::OnRegisterSystems(SystemRegisterContext& ctx)
{
    RegisterPawnSystems(ctx.Schedule, *Pawns);
    ctx.Schedule.Register<LocalLookFollowSystem>(); // first person only
}
```

`LocalLookFollowSystem` (`controller/LocalLookFollowSystem.h`) is separate on
purpose: it moves `LocalLookControl` to the body this machine drives, which a
first-person game wants and a third-person game, whose body does not aim, does
not. `FirstPersonCameraSystem` requires it.

A kit installed by half does not start. Adding the kit without
`RegisterPawnSystems`, or without `InstallPawnVocabulary`, is a startup error
that names the missing call. So is `FirstPersonCameraSystem` without
`LocalLookFollowSystem`.

## Content

**Which prefab.** `assets/data/pawn.sdata`, of type `pawn.settings`:

```json
{
  "id": "…",
  "type": "pawn.settings",
  "version": 1,
  "data": { "player_pawn": "prefabs/player_pawn.sscene" }
}
```

With no `player_pawn`, nobody gets a body and the log says so.

**Where.** An `ArrivalPoint` tagged `arrival.start`. Each template and Loss
Function ship a Player Start prefab (`prefabs/player_start.sscene`) that is
exactly that; place it from the shelf. A level with none spawns at (0, 2, 0)
with a warning. A level with several uses the one with the lowest persistent
id, also with a warning. Peers after the first stand 2 m apart along the start's own x. The
player faces the way the start is turned about its own up, aim and body both; a
start tilted any other way still stands the player along that up. It is turned
with `FaceYaw`, a turn in place (`docs/gameplay/relocation.md`), on every machine
alike: a peer's own machine starts its pawn from the aim the authority gave it
(`docs/plans/networking.md`, section 6.3), and a turn the authority makes later
reaches it through the pawn's relocation turns (section 7.5).

A start that carries a `GravityFrame` gives it to the body, which is created standing along
that up. One without gives the World's, and so does a level with no
start. The start decides whatever the pawn's prefab authors, from the body's first tick. `pawn.return_to_start`
does the same for a character that is already there. It gives no frame to a body that has none, where spawning it
at that start would have: such a body has no `CharacterMovement` and nothing makes it fall, and only creating an
entity gives it a frame (`docs/physics/rigid-bodies.md`, "An entity's own gravity").

**When.** Not before the play zone has arrived. A player admitted earlier gets
a body when it does, and a request still in flight when the zone leaves is
cancelled.

`PawnSettlementSystem` runs in `FrameUpdate`: it settles the bodies that landed
this frame, before `LocalLookFollowSystem`, so the new body takes look input in
the frame it arrives.

## The rest of the kit

Each is its own opt-in; a game registers the ones its body wants.

| System | What it does | Who uses it |
| --- | --- | --- |
| `PawnSteeringSystem` | steers each controlled body along its own `LookOrientation` | fps, arena, Loss Function |
| `OrbitSteeringSystem` | steers in the orbit camera's frame; the body faces where it runs | platformer |
| `FirstPersonCameraSystem` | looks through the body's camera child: pitch, crouch height, seat lean | fps, arena, Loss Function |
| `OrbitCameraSystem` | a boom behind the body, turned by the look action | platformer |
| `AuthoredCameraSystem` | the level's first camera is the view | horror |
| `PawnStreamingSystem` | the world streams around the body; a room that is not ready holds it back | fps, Loss Function |

Steering reads the actions the game names in `MovementInputBinding` (move, jump,
crouch). Register it with `RegisterPawnSteering` or `RegisterOrbitSteering`, which
give it a logger: a controlled body with no binding set is then warned about
once rather than left standing still. A game with rules of its own over steered intent, such as Loss
Function's slower crouched walk, writes a system whose `Order` calls
`OrderSteeringRule`: it then runs after the engine's steering and before
movement. `RegisterFirstPersonCamera` and `RegisterOrbitCamera` register a camera
with the physics world it keeps the eye out of the water with.

Frame order, where the systems share a frame step:

- `ZoneResidency`: streaming focus, settlement, the authored camera.
- `FixedLogic`: streaming's held-back placement and steering, then any steering
  rule, then movement.
- `FrameUpdate`: settlement, look follow, then the camera.

## Verbs

`pawn.return_to_start target=<character>` puts a character on the start of its
own zone (any start, if its zone has none), turns it to the start's facing and
stops it. A remote peer's view does not turn with it, as at spawn. Refused when
there is no start, or the character is dead or not placed.
