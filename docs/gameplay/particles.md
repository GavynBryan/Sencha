# Particles

A particle effect is data: a `particle.effect` asset holding up to eight
emitters. Content plays one with the cosmetic verb `vfx.emit` (once, at a point),
plays one once on an entity with `vfx.emit_on`, holds one on an entity with the cosmetic lease `vfx.attach`, or places one with
a `ParticleEmitterComponent`, so a gunshot, an impact, a trail or a steam vent
shows its effect without any game code. The runtime behind it is described in
[particles/runtime.md](../particles/runtime.md), the drawing in
[renderer/particles.md](../renderer/particles.md).

## Playing an effect: `vfx.emit`

| Argument | Type | Meaning |
|---|---|---|
| `effect` | data asset (`particle.effect`) | what it spawns |
| `point` | vector3 | where, in world space |
| `normal` | vector3, optional | which way a cone faces; the up of whatever emits it when unset or zero |
| `seed` | int, default 0 | the same seed spawns the same particles; 0 picks new ones each time |
| `scale` | float, default 1 | how large it plays, 0.01 to 1: where its particles start, how fast they leave and how large they are. Gravity, counts and lifetimes stay, and a contact effect takes the scale too |
| `color` | vector3, optional | linear red, green and blue, each 0 to 1, that every emitter's `color_over_life` is multiplied by; as authored when unset. A contact effect takes the colour too; a mark it leaves does not |

It only shrinks: author an effect at its largest. It only darkens, too: an effect played in several colours is
authored white to gray, and `emissive` brightens it. It is cosmetic (`AuthoredScope::Cosmetic`): a presentation runs it on each
machine that presents, and nothing in the simulation can read what it does. It
only queues a spawn; the effect starts in that frame's presentation update and
ends by itself once its emitters have finished and its last particle has
expired. Answers:

| Admission | When |
|---|---|
| `Accepted` | queued |
| `Unavailable` | this machine presents nothing (a dedicated or headless host), or the dispatcher has no data assets |
| `Refused` | the effect is not resident, is not a `particle.effect`, or is endless (it would never end by itself) |
| `InvalidArguments` | the point or normal is not finite |
| `QueueFull` | the frame's spawn requests are at `particles.max_spawn_requests` |

What it plays falls the way of whatever asked for it: the character on a wall whose cue, animation or response it is.
A shot's impact falls the way the shot did where it struck, and a splash as water does. Nothing is authored for this
([particles/runtime.md](../particles/runtime.md), "Which way they fall").

There is no other way to start particles from gameplay: no native spawn call
and no effect parameters but `scale` and `color`, only these three verbs and the placed component.

## Playing an effect once on an entity: `vfx.emit_on`

A cosmetic verb that plays an effect once, as `vfx.emit` does, following
`target` until it ends by itself: a muzzle flash that stays at the muzzle while
the gun moves on, a puff from a hand. It takes `effect`, `target`, `socket`,
`position`, `rotation`, `without_socket` and `space` as `vfx.attach` does, and
`seed`, `scale` and `color` as `vfx.emit` does. Nothing holds it, so nothing lets it go:
it ends when its emitters have finished and its last particle has expired.
Should the target be destroyed or stop being drawn first, the effect stops
following it and spawns nothing more, as `expire` does, and the particles it
already made finish where they are. Answers are `vfx.emit`'s, and it is also
`Refused` for a target its rig lacks the socket of (when no `without_socket` is
given) and, in `local` space, for an effect that collides; a dead target is
`UnresolvedReference`.

## Holding an effect on an entity: `vfx.attach`

A cosmetic lease. While it is held, the effect plays on `target`, following its
drawn pose or one of its rig's sockets, on every machine that presents the
phase holding it (a late joiner included). It is the trail on a thrown torch,
the aura of a charging ability, the smoke from a burning hand.

| Argument | Type | Meaning |
|---|---|---|
| `effect` | data asset (`particle.effect`) | what it plays; may be endless |
| `target` | entity | what it follows |
| `socket` | string, optional | a socket of the target's rig; the target's origin when absent or empty |
| `position`, `rotation` | vector3, optional | offset from the socket in its space, metres and pitch/yaw/roll degrees; a cone faces the turned up axis |
| `without_socket` | vector3, optional | metres from the target's origin, in its space, to play at while its rig lacks `socket` (a body with no view model); left out, such an acquire is refused, and an effect whose socket goes away is hidden |
| `space` | `world` (default) or `local` | world leaves particles behind as the target moves; local keeps them with it (they follow its position and turn, not its scale). An effect that collides is refused in `local` |
| `on_release` | `expire` (default), `destroy`, `continue` | how it ends when let go |
| `on_target_lost` | `expire` (default), `destroy`, `continue` | how it ends when the target is destroyed |
| `seed` | int, default 0 | as for `vfx.emit` |
| `color` | vector3, optional | as for `vfx.emit` |

Its particles fall the way the target does, or the way of what the target hangs from.

`expire` stops spawning and lets the particles fade; `destroy` removes them at
once; `continue` leaves the effect where it was last drawn to finish its
emission there (an endless emitter stops). An acquire that is refused (the
effect not resident, the target dead, a socket its rig lacks with no
`without_socket`) holds nothing and
lets go of whatever that holder held before. Acquiring again for the same
holder with the same arguments (a seed of 0 matching whichever was picked) keeps
the effect playing rather than starting it over, so a late joiner's first sight
of a held lease changes nothing. An acquire that changes any argument (the
offset, `without_socket`, a policy, the seed, the colour) is a new one: the old effect ends by its release
policy and the new one starts with what it names, as a camera shake or an audio
loop starts afresh for each acquire. While the target is not drawn (its zone is not
visible) the effect holds its emission, and it resumes without drawing a trail
across wherever the target went meanwhile. The full rules are in
[particles/runtime.md](../particles/runtime.md), "Instance kinds".

From a phase's presented cue:

```json
{ "key": "k_aura", "cue": "cue.charge", "sustain": [ { "lease": "vfx.attach", "arguments": {
    "effect": { "data": "asset://effects/trail.sdata" }, "target": { "port": "actor" },
    "socket": { "const": "hand_r" } } } ] }
```

## Placing an effect: `ParticleEmitterComponent`

An authored, placeable component (`ParticleEmitter` in a scene, chunk `PEMT`):
the effect plays from its entity while the entity is drawn, so a vent placed in
a room steams while the room is visible and stops when it is not. It is placed
from the level editor's place tool like a light, but the level viewport shows
only its marker and does not play the effect (`docs/deferred.md`, "Placed
particle emitters playing in the level viewport"); Hoshi's preview and the
running game do.

| Field | Default | Meaning |
|---|---|---|
| `effect` | none | the effect it plays; it may be endless |
| `active` | true | clear it to stop spawning (its particles fade); set again, it carries on where it stopped. Gameplay sets it; so does a projectile's flight |
| `space` | `world` | as for `vfx.attach` |
| `when_destroyed` | `expire` | what its particles do when the entity is destroyed |
| `seed` | 0 | the same seed spawns the same particles; 0 picks new ones each time it starts |
| `color` | white | as for `vfx.emit`, but not held to 1: above it, a darker colour is brightened as far as 1. Set while it plays, it colours the particles already out as well |

The component is authored data and nothing more: the playing instance lives in
the particle runtime, found by the entity. It is never saved as run-time state
(its persistence is `Authored`, so a save holds nothing of it on an entity
content placed) and never replicated: every machine plays what the content it
loaded places, and `active` changes made by gameplay on one machine reach
another only through whatever replicated state drives them there. It is
reconstructed with its zone, since it is part of the zone's content: an
emitter whose zone streams back in starts again from the beginning (there is no
prewarm).

**On a projectile prefab** an emitter is the projectile's trail. The projectile
system shows and hides a projectile's prefab group by its flight ticks; it sets
`active` on every emitter of the group the same way it sets the meshes'
visibility, so a mirrored projectile trails only from its presented launch to
its presented end. A trail left in world space belongs to no zone: it outlives
the projectile crossing a zone boundary, its source zone going dormant or
unloading, and the projectile itself.

### From a cue

A cue presentation's `once` entry names the verb and reads the cue's ports
(`docs/gameplay/abilitykit.md`, "Presentation"):

```json
{ "key": "k_impact", "cue": "cue.impact",
  "once": [ { "verb": "vfx.emit", "arguments": {
      "effect": { "data": "asset://effects/impact_burst.sdata" },
      "point": { "port": "point" }, "normal": { "port": "normal" }, "seed": { "port": "seed" } } } ] }
```

The presentation asset lists the effect as a dependency, so it is resident
whenever the cue can be presented. A projectile's impact cue arrives the same
way (`AppendSourcedCue`).

## Authoring an effect

```json
{
  "type": "particle.effect",
  "version": 1,
  "data": { "emitters": [ { "name": "sparks", "bursts": [ { "count": 40 } ], "lifetime": [0.25, 0.5],
                            "shape": "cone", "angle": 70, "speed": [6, 12], "gravity": 1, "drag": 2,
                            "additive": 1, "emissive": 4 } ] }
}
```

Ranges are `[least, most]`, and each particle picks its own value between them.

| Field | Default | Meaning |
|---|---|---|
| `key` | none | the emitter's stable identity within the effect (`StableKey`); Kyusu mints one, and a file written without keys loads unchanged |
| `name` | — | what the emitter is called |
| `enabled` | true | false keeps the emitter, checked as any other, in its place but spawning nothing; the emitters after it keep their particles |
| `max_particles` | 256 | the most alive at once, at most 16384; spawns past it are skipped |
| `bursts` | none | `{ "time", "count" }`: particles spawned at once, seconds after the start |
| `delay` | 0 | seconds before anything spawns; burst times and the window count from its end |
| `rate` | 0 | particles a second while the window is open |
| `per_metre` | 0 | particles for each metre the emitter travels, spread along its path; nothing while it stands still |
| `duration` | 0 | seconds the window stays open for `rate` and `per_metre`; 0 keeps it open until the effect is stopped |
| `loop` | false | repeats the bursts and the window every `duration` seconds until stopped; needs a duration of at least 0.05 s |
| `inherit_velocity` | 0 | the fraction, 0 to 1, of the emitter's own velocity each particle starts with |
| `shape` | `point` | `point` (every direction), `sphere` (inside `radius`, outward), `cone` (within `angle` degrees of the normal) |
| `lifetime` | required | seconds a particle lives |
| `speed` | `[0, 0]` | metres a second it starts at |
| `size` | `[0.1, 0.1]` | metres wide: a quad's width, a ribbon's width, the ball a mesh fits in |
| `rotation`, `spin` | `[0, 0]` | starting turn in degrees, and degrees a second; a particle that comes to rest stops turning; not for a ribbon |
| `gravity` | 0 | how much of the world's gravity pulls it, against the up of whatever emits it: to the wall, for somebody standing on that wall; negative rises |
| `acceleration` | none | metres a second squared, world space, added to gravity |
| `drag` | 0 | how quickly it slows, per second |
| `size_over_life`, `opacity_over_life` | 1 | keys `{ "at", "value" }` over life from 0 to 1, straight lines between them |
| `color_over_life` | white | keys `{ "at", "color": [r, g, b] }`, linear, each 0 to 1 |
| `render` | `billboard` | what each particle draws: `billboard` (a quad), `ribbon` (one strip through the particles in the order they spawned, reaching the emitter) or `mesh` (a mesh, solid) |
| `mesh` | none | `mesh` only, and required there: the static mesh asset each particle draws, scaled to fit in a ball `size` across |
| `orient` | `tumble` | `mesh` only: `tumble` turns about an axis of its own by `rotation` and `spin`; `velocity` points the mesh's forward (-z) the way it moves, turned about it |
| `texture` | none (a plain square) | a texture asset, straight alpha; across a ribbon and along its life; on a mesh at its first UV |
| `flipbook` | 1 x 1 | `billboard` only: `{ "columns", "rows", "start_frame": [least, most] }`, up to 16 x 16, frames read left to right, top to bottom |
| `additive` | 0 | 0 covers what is behind, 1 only adds light; not for a mesh, which is solid |
| `emissive` | 1 | multiplies the colour; above 1 glows and feeds bloom. A mesh is lit by the scene's ambient light and adds its colour times what `emissive` is above 1 |
| `lit` | false | takes the scene's ambient light and its lights, without their shadows, so it is dark in a dark room; `emissive` above 1 then adds a glow. Not for a mesh, which is always lit |
| `soft` | 0 | fades the particle out where it comes this many metres or less in front of something solid, at most 2.5, so it has no hard edge there; not for a mesh |
| `sort` | false | draws this emitter's particles farthest first; not for an additive emitter, a ribbon or a mesh |
| `wind` | 0 | how strongly the wind carries it, through its `drag`: 1 drifts with the wind; needs a drag |
| `turbulence` | 0 | metres it wanders from its path |
| `turbulence_frequency` | 1 | how many times a second its wandering turns |
| `collides` | false | strikes the level's surfaces with its size: a particle rests half its size off a floor (a flat quad lies on it); costs a ray per moving particle each frame, and only changes how it looks |
| `on_contact` | `bounce` | `bounce`, `stop` (stays where it struck) or `destroy` (gone at once) |
| `restitution` | 0.5 | `bounce` only: of its speed into the surface, what a bounce keeps |
| `friction` | 0.2 | `bounce` only: of its speed along the surface, what a bounce takes away |
| `bounces_per_step` | 2 | `bounce` only: the most surfaces it bounces off in one frame, 1 to 4 |
| `hits_characters` | false | strikes characters' bodies as well as the level; triggers are never struck |
| `max_rays` | 0 | the most collision rays this emitter casts a frame; 0 leaves it to its share of `particles.max_collision_rays` |
| `out_of_rays` | `skip` | when the frame's rays run out: `skip` moves the particle without one (it may pass through a surface), `destroy` removes it (it never does) |
| `contact_effect` | none | a `particle.effect` played where a particle strikes, facing away from the surface |
| `contact_mark` | none | a `decal.mark` left on the surface where a particle strikes, such as a scorch or a drop of blood ([decals.md](../renderer/decals.md#marks)) |
| `contact_chance` | 1 | the share of particles whose contacts play the contact effect and leave the contact mark: the same particles do both |
| `facing` | `camera` | `billboard` only: which way each quad turns: `camera` (faces the camera, turned by its rotation), `velocity` (long along the way it moves, stretched by its speed), `upright` (stands along the `facing_axis`, turning only about that), `flat` (lies across it, like a puddle on its floor, turned by its rotation) |
| `facing_axis` | `up` | `upright` and `flat` only: `up` is the up of whatever emits it, `normal` the way the effect itself was put to face, as a contact effect or a `vfx.emit` with a `normal` faces out of the surface: a ring that lies on the wall it struck |
| `stretch` | 0.05 | `velocity` only: seconds of travel the quad is drawn longer by |
| `max_stretch` | 1 | `velocity` only: the most, in metres, the stretch adds to its length |

Beside `emitters`, three fields on the effect itself choose what a held or
placed instance of it does away from the camera
([particles/runtime.md](../particles/runtime.md), "Level of detail"); an
instance started by `vfx.emit` or `vfx.emit_on` always plays in full:

| Field | Default | Meaning |
|---|---|---|
| `when_unseen` | by kind: a placed emitter pauses while it stands still, an attached one simulates | `pause` holds the effect still, costing nothing, while none of what it holds or could spawn could be on screen, and carries on where it stopped when it could be; `simulate` keeps it playing |
| `far_distance` | 0 (none) | metres from the camera past which it emits only its `far_rate`; scaled by `particles.far_distance_scale` |
| `far_rate` | 0 | the share of its rate and per-metre emission it keeps past `far_distance`; 0 stops it there |

A ribbon joins its particles one at a time in the order they spawned, so it has
no `bursts` and emits by `rate` or by `per_metre`, not both. A mesh particle is
solid: it takes no `additive` or `sort`, and its `opacity_over_life` stays 1 (it
shrinks away with `size_over_life` instead). Hoshi offers each of these only
where it applies.

An emitter that loops, or has a `rate` or `per_metre` and no `duration`, is
endless: the effect then never ends by itself, so `vfx.emit` and `vfx.emit_on` refuse it and it
is played by `vfx.attach` or a placed emitter. `per_metre` and
`inherit_velocity` do nothing for an effect played at a point by `vfx.emit`,
which never moves, and in `local` space distance emission spawns at the emitter
and no velocity is inherited.

**Wind** comes from the presentation settings' `wind` (speed and heading,
layered game, world, graph and scene; `docs/renderer/presentation-settings.md`)
and carries a particle through its drag, so a leaf with drag and `wind: 1`
drifts with the air while a spark with no drag ignores it. **Turbulence**
wanders each particle off its path by a smooth, seeded noise, the same at any
frame rate.

**Collision** is cosmetic: particles strike the physics the game registered
where their zone has physics, never become bodies and never affect gameplay. A
bouncing particle whose bounces die away comes to rest and stops costing rays;
it does not slide. Every frame's rays are bounded by
`particles.max_collision_rays`, shared fairly among colliding emitters; what
`skip` and `destroy` look like when they run out is in
[particles/runtime.md](../particles/runtime.md), "Collision". A contact effect
starts the frame after the contact through the same queue as `vfx.emit`, at most
`particles.max_contact_effects` a frame and two levels deep; an effect whose
contact effects lead back to itself does not load. Collision needs world space.

A **contact mark** stays on what was struck and moves with it. At most
`particles.max_contact_marks` are left a frame, and they are the first to go
where there is no room for more marks, so a spray never costs a weapon the holes
it left. Give a mark that particles leave a `lifetime`, and an emitter that
strikes often a low `contact_chance`: a few scorches read better than a carpet.

The compiler refuses, naming the field: an emitter that would spawn nothing,
a loop without a duration of at least 0.05 s or with a burst at or after its
duration, ranges with the most before the least or out of range,
a radius on anything but a sphere or an angle on anything but a cone, curve
keys out of order, a start frame outside the flipbook, a sorted additive
emitter, a `lit` or `soft` on a mesh, a `restitution`, `friction` or `bounces_per_step` on an emitter that
does not bounce, `wind` without `drag`, a `stretch` or `max_stretch` on an
emitter not facing its velocity, a `rotation` or `spin` on one facing its
velocity or standing upright, a `far_rate` without a `far_distance`, more than
eight emitters, sixteen bursts or sixteen keys. Collision settings are kept, unread, while `collides` is off,
so turning it off and on again loses nothing.

A world-space effect's particles go on through a link they reach
(`docs/particles/runtime.md`, "Through a link"). At most four of an effect's
emitters may hold particles through links at once (one linked state for each
emitter, link, side entered and way of falling past it, four together): the rest expire at the aperture
and are counted as `RefusedCrossings`.

Which members an emitter reads, given its other settings, is one table,
`ParticleEmitterFieldUse` (and `ParticleEffectFieldUse` for the effect's
`far_rate`) in `particles/ParticleEffect.h`. A member is read; idle, kept unread
while what it serves is off (the collision settings without `collides`, the
turbulence frequency without turbulence, the contact chance without a contact
effect or mark); or refused, unread under the emitter's other choices (an angle on
anything but a cone), which the compiler refuses unless what it holds is inert:
read as its absence would be (an angle of 180, a curve that stays at 1, a
rotation of nothing). Each refused member's inert test sits in the same table,
and `IsParticleEmitterValueRefused` (and `IsParticleEffectValueRefused`) answers
it for one member, so the compiler's refusals and the editors' choice of which
fields to offer are one answer. The schema's defaults are all inert.

Kyusu's particle workspace, Hoshi, edits effects: emitters added, duplicated,
reordered and turned on and off, their fields on the card, their curves over
life dragged as keys, and the effect played as it changes by the real runtime in
a preview of its own (`docs/editor/particle-workspace.md`). The Data workspace
shows the same document laid out by its schema.

## Splash textures

The engine has four textures to make splashes of, each a 2 x 2 flipbook of variations with straight alpha, white so
that the emitter's colour is the water's: `asset://textures/engine/splash_droplet.png` and `splash_sheet.png`, whose top leads
(for `velocity` and `upright` facing), `splash_spray.png` (for `camera`) and `splash_ring.png` (for `flat`).
`scripts/gen_splash_textures.py` draws them, the same every run. `templates/fps/assets/effects/splash.sdata`
uses all four.

## Examples

`test/fixtures/content/assets/effects/`: `impact_burst.sdata` (a flash, sparks
and smoke, the sparks and flash additive, the smoke a sorted flipbook),
`vent.sdata` (endless steam at a steady rate, for a placed emitter) and
`trail.sdata` (an endless trail: glowing streaks and puffs of smoke spawned by
the metre, for `vfx.attach` or an emitter on a projectile prefab) and
`ribbon_trail.sdata` (the same trail with its streak drawn as a `ribbon`
reaching the projectile; `TheRibbonTrailFollowsAProjectileToItsTip` flies it at
80 m/s), with their textures under `textures/particles/`. The collision demonstrations:
`bouncing_sparks.sdata` (sparks that bounce, fade and die, disappearing rather
than passing through when rays run out), `settling_debris.sdata` (chunks drawn
as `mesh` particles of `meshes/dev/cube.smesh` that tumble, bounce, come to rest
still, and shrink away), `spray.sdata` (a jet whose droplets die where they
land and play `splash.sdata` there) and `falling_leaves.sdata` (an endless,
placed fall carried by the wind, wandering, and lying where it lands).
`TheDemonstrationEffectsDoWhatTheyAreFor` plays each against a floor. The
contact marks are in the fps template, `templates/fps/assets/effects/`:
`bolt_impact.sdata`, whose sparks leave small scorches round the bullet hole the
cue leaves, and `blood_spray.sdata`, whose drops leave blood where they land. The
facing demonstrations: `spark_shower.sdata` (a shower of sparks streaked along
their flight by `velocity` facing) and `splash_ring.sdata` (rings lying `flat`
on the ground, an `upright` column and streaking droplets);
`TheFacingDemonstrationsDrawTheirQuads` draws each. `vent.sdata` thins to a
quarter of its rate past 40 m (`far_distance`, `far_rate`). `trail.sdata` says
nothing about `when_unseen`: a placed emitter whose anchor moves is never
paused, so a projectile's trail has no gap where it flew unseen.
`golden_particles.sdata` is the still
effect the `vfx.emit` golden image draws; `golden_facing.sdata` the still flat,
upright and velocity-facing effect the `particle_facing` golden image draws; `golden_placed.sdata` is the one the
placed emitter in `levels/golden_particle_emitter.sscene` draws, in local space
on a turned entity, for the `particle_emitter` golden image; `golden_ribbon_mesh.sdata`
the still ribbon and cube chunks the `particle_ribbon_mesh` golden image draws.

## Hot reload

Saving an effect while it plays restarts every instance of it at its own place
with the new definition. See [particles/runtime.md](../particles/runtime.md),
"Hot reload".
