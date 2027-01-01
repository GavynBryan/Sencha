# Singleplayer FPS template

A first-person game on Sencha: a pawn spawned from a prefab at the level's
player start, mouse look, planar steering, jumping, and a world that streams
around the player. It is the template with world content, and the one to copy
for a game that walks between rooms.

```
project.senchaproj      what the editor opens (name, module, content roots)
CMakeLists.txt          find_package(Sencha) + sencha_game_module(game ...)
src/FpsGame.*           the game module: composition root and console commands
src/FpsSessionPolicy.*  which gameplay features this game's world carries; its input
assets/                 authored content; the cook writes assets/.cooked/
```

The engine's pawn kit does the rest (`docs/gameplay/pawn-kit.md`):
`assets/data/pawn.sdata` names the pawn prefab, the body stands on the level's
Player Start (`assets/prefabs/player_start.sscene`, an `ArrivalPoint` tagged
`arrival.start`), `PawnSteeringSystem` steers it along its aim,
`FirstPersonCameraSystem` looks through its camera child, and
`PawnStreamingSystem` streams the world around it.

What this template deliberately lacks: animation clips and networking. It pays
for neither; the arena template is this game with a session as its point.

## The test gun

Left mouse fires a bolt from the eye along the aim; holding it fires again
every 0.2 s. The bolt flies straight, stops at what it meets, and throws a
burst of sparks there, some of which scorch what they land on. It leaves a hole in stone
and a dent in metal, which the crates in the pool room are made of. It is content only, with no code in `src/`:

```
assets/data/input_actions.sdata    the fire action
assets/data/input_default.sdata    fire on mouse.left
assets/prefabs/player_pawn.sscene  AimOrigin at the eye (keep it at the camera's height); the bolt ability granted as "fire"
assets/abilities/bolt.sdata        fire -> projectile.launch, again every 12 ticks while held
assets/effects/bolt_cooldown.sdata the least time between presses, as cooldown.bolt
assets/prefabs/bolt.sscene         the projectile: Projectile, a cube mesh and material
assets/presentations/bolt.sdata    cue.bolt.impact -> vfx.emit of effects/bolt_impact.sdata, and decal.place by surface
assets/effects/bolt_impact.sdata   the sparks, and as their contact_mark:
assets/marks/scorch.sdata          the mark some of them leave where they land
assets/marks/bolt_metal.sdata      the mark on surface.metal
assets/marks/bolt_stone.sdata      the mark on everything else
assets/materials/decals/           the marks' materials, four pictures in each
assets/data/tags.sdata             cooldown.bolt, cue.bolt.impact, cue.splash and surface.metal
```

To change it:

- **Speed, size, range:** `Projectile` in `prefabs/bolt.sscene` (`speed`,
  `radius`, `lifetime`; a `gravity_scale` above zero makes it fall).
- **Rate:** `every` in `abilities/bolt.sdata` is the held rate in 60 Hz
  ticks; `seconds` in `effects/bolt_cooldown.sdata` is the fastest a player
  can press again. Keep them the same length.
- **Look:** the bolt's `StaticMesh` and `Transform` scale in
  `prefabs/bolt.sscene`; the sparks in `effects/bolt_impact.sdata`
  (`docs/gameplay/particles.md`).
- **Marks:** size, depth and lifetime in `marks/`. For another kind of
  surface, add its tag to `data/tags.sdata`, name it as the `surface` of the
  materials and colliders made of it, and give it a row in
  `presentations/bolt.sdata` above the last one
  (`docs/renderer/decals.md`, "Marks from play"). How many sparks scorch is `contact_chance` in
  `effects/bolt_impact.sdata`. This game has no session; in one that has, replicate the crates,
  or other players see no marks on them.

The bolt prefab is cooked like the pawn's (`docs/renderer/linked-views.md`,
"Demo", lists both). Launches are the authority's
(`docs/gameplay/projectiles.md`). This template hosts no session, so here the
gun is singleplayer; in a game with a session the launch still happens on
the authority (the ability does not predict), though no test covers that here.

**Blood** is here to copy, for nothing in this game bleeds: `effects/blood_spray.sdata` throws drops that leave
`marks/blood.sdata` where they land. Play it from a cue as `bolt.sdata` plays the sparks, with `vfx.emit`.

## The pool

`levels/pool` has water to swim in and crates to float. What goes in fast throws a splash up, also without code:
the pool's `fluid_volume` names `cue.splash` as its `splash_cue`, `assets/presentations/splash.sdata` answers it
with `effects/splash.sdata`, and the effect is played larger the harder the thing hit
(`docs/physics/fluid-volumes.md`, "What it shows of what moves in it").

## Build

Against an installed SDK:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/sencha-sdk
cmake --build build
```

This produces `build/game.so`. Nothing here rebuilds the engine.

## Play

Open it in the editor (`kyusu`, which starts on its Project workspace, or
`kyusu --project $PWD/project.senchaproj`)
and use Cook / Play, or run the host from this directory so its working
directory is the content root:

```sh
/path/to/sencha-sdk/bin/app --game build/game.so --content-root assets +map levels/room_2
/path/to/sencha-sdk/bin/app --game build/game.so --content-root assets +world traversal3
```

Right mouse looks, WASD moves, Space jumps, left mouse fires.
