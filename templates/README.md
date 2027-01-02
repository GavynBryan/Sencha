# Starter templates

Each directory is a complete Sencha game project: a `CMakeLists.txt` that
builds a game module and the program that ships it against an installed SDK, a
`project.senchaproj` that says what the game is and that the editor opens, the
module's sources, and its authored content. Change `id` and `name` in a copy made by
hand; Kyusu does it for one it makes. Copy one to start
a game; nothing in a template refers to anything outside its own directory.

A template composes engine mechanisms and owns every policy. The engine boots,
mounts content, loads a level, spawns scenes, runs frames, and shuts down with
a game whose every hook is empty -- that game is `blank/`. Everything a
player-facing template has beyond that is code in the template, not a feature
the engine assumes.

- `blank/` -- an empty game module and one empty scene. Proof that the engine
  needs no game, and the place to start when none of the others is your game.
- `fps/` -- a first-person game: prefab pawn, mouse look, planar steering,
  jumping, a streamed world, and a test gun made of content alone. The one
  template with world content. No networking: it pays for none.
- `arena/` -- the FPS with a session as its point: `host` and `connect`, every
  peer's pawn spawned by the authority from one prefab and predicted on its own
  machine, and a turret sample that proves possession over the wire. A copy of
  `fps/` by design; the two share by duplication.
- `platformer/` -- third person: a camera of the game's own making orbits the
  body, the stick runs relative to it, the body faces where it runs. No aiming.
- `horror/` -- fixed camera: the level places the camera, the room arriving
  makes it the view, and tank controls walk and turn the body under it.

In this repository the templates are also built in-tree, under
`SENCHA_BUILD_TEMPLATES`, so they rebuild with the engine.
