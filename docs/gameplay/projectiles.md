# Projectiles

A projectile is something launched that flies on its own and does something to
what it meets: a bolt, an arrow, a fireball, a mortar round, a thrown rock. It is
a prefab whose root carries `Projectile`; everything else it is -- its mesh, its
light, its sound -- is the rest of the prefab. Nothing about it assumes a gun, a
first-person camera, or any particular game.

| Piece | Owns |
|---|---|
| `Projectile` (`projectile/Projectile.h`) | how it flies and what a contact does, authored on the prefab root |
| `ProjectileSystem` (`projectile/ProjectileSystem.h`) | launching, flight, contacts, consequences on the authority; presentation elsewhere |
| `ProjectileFlight` (`projectile/ProjectileState.h`) | what every machine knows: instigator, launch tick, end tick |
| `ProjectileMotion` | the authority's working state while it flies; never leaves the authority |
| `projectile.launch` (`projectile/ProjectileVerbs.h`) | the authored way to launch one |
| `projectile.hit` (`projectile/ProjectileHit.h`) | the event announced at what it strikes |

## Authoring one

Make a prefab whose single root carries `Projectile` beside whatever it looks
like. One with anything else at its top can never be launched; Kyusu reports it
when it is saved or cooked (`docs/editor/level-design.md`, "Play"). Its fields:

| Field | Meaning |
|---|---|
| `speed`, `gravity_scale` | metres per second at launch; how much of the world's gravity bends its path, towards the floor of whoever launched it (zero flies straight) |
| `radius` | the sphere it sweeps along its path; zero sweeps a ray |
| `lifetime` | seconds before it ends on its own |
| `max_hits`, `passes_through` | how many entities it may strike, at most 16; an entity carrying the `passes_through` tag is struck and passed through while hits remain, anything else stops it |
| `hit_effect`, `scaled_effect` | effects applied to each entity struck that has attributes; the scaled one at the launch's magnitude, skipped at zero |
| `splash_radius`, `splash_effect`, `splash_needs_sight`, `splash_on_expire` | an area around where it ends that its effects also reach -- the splash effect, or the hit effects when none is named -- optionally only in sight, optionally when its time runs out as well as when it strikes |
| `hit_kind` | a gameplay tag carried by `projectile.hit`, so responses tell one kind of shot from another |
| `impact_cue` | a cue appended to the instigator's cue log wherever it strikes or ends |
| `hits_characters`, `ends_with_instigator` | whether walking characters stop it; whether it ends when its instigator is gone |
| `ignores` | a gameplay tag: what carries it is neither struck nor in the way |
| `hit_scale_query` | an authored query `{target, region, kind}` whose number scales the hit and scaled effects, as the game reads where it struck; empty applies them as authored |
| `front_half_angle` | degrees either side of its path over which it spreads as it flies ("A front"); zero, the default, is one sphere |
| `kept` | a save keeps it while it flies ("Kept in a save"): a grenade or a slow rocket; false, the default, for a bullet |

Tags are named fields (`docs/core-systems-map.md`, "Named-id fields"): the
prefab states a tag's name and the component holds its id, so a tag nobody
declared refuses the prefab where it is read, naming the field and the tag.
Effects are named as `asset://effects/<name>.sdata` and resolved the first time
the prefab is launched; an effect nobody declared refuses every launch of that
prefab, with the prefab and the name in the log. Effect names stay text until
effects can be reserved by name (`docs/deferred.md`, "Effect names in
projectiles and contact lines as ids").

The root's mesh is drawn facing its path: +Z is forward, and its scale is the
prefab's own, except a front's. It is level with the floor of whoever launched it, whichever way it is aimed.

The FPS template's test gun is the smallest whole example: a bolt prefab, an
ability that launches it on a press and again while held, a cooldown, and an
impact cue presented as a particle burst, all content (`templates/fps/README.md`,
"The test gun").

## Launching one

From content, `projectile.launch`: the instigator, the prefab as a Scene asset
(`{"asset": "asset://prefabs/<name>.smap"}`), then an optional origin and
direction (the instigator's aim when absent), a spread in degrees, a speed scale,
a magnitude, a splash scale and a place `across` the spread. From native code,
`ProjectileSystem::Launch(ProjectileLaunch)`. Both are the authority's only, and
both refuse rather than queue: at `projectile.capacity` in flight a launch is
`Full`, and a prefab that is not a projectile is `Unresolved`.

A shot scatters anywhere in the cone of its `spread`. One with `across` goes to a set place in it instead, level with the
instigator: -1 is the spread's left edge, 0 its middle and 1 its right edge. Three launches at -1, 0 and 1 are a fan as
wide as the spread. `scatter_across` and `scatter_up` let it land around that place, as shares of the spread: to either
side, never past the spread's edges, and above and below. Two barrels that each scatter over their own side of a wide, flat
spread are `across` -0.6 and 0.6 with `scatter_across` 0.4. Aimed straight along the instigator's own up there is no level,
and it goes along the aim.

`ProjectileSystem::AuthoredOf(prefab)` answers what a prefab is authored with
before anything has launched it, so an aim can lead its first shot by its speed.

The prefab is a dependency of the content that names it
(`docs/gameplay/authored-api.md`, "The value contract"): an ability or cue
presentation naming a missing scene, or an asset of another kind, is reported when
the content is declared, and the scene is resident for as long as that content is
published, so no launch loads it. The binding names the prefab by id, so a launch
resolves no path. The limit is the World's: `ProjectileCapacity` beside
`ProjectilesInFlight`, so whatever admits a launch ahead of committing to it --
a phase's hold, before its cost and cooldown -- compares exactly what the launch
will.

A launch builds the prefab in the instigator's partition, or in that of the zone
past an opening its muzzle is through ("Which side it starts on"), so a projectile
lives and unloads with the zone it was fired in, places it at the origin facing its
scattered direction, and marks it for replication. Scatter is uniform over the
cone and chosen by the launch's seed alone; the verb seeds from the instigator,
the tick and which of that instigator's launches this tick it is
(`NextShotSeed`, `strike/ShotSeeds.h`), so two launches in one tick scatter
apart, a replay of the same launches scatters the same way, and no other
instigator's launches change it. The cone itself is `ScatterInCone`
(`math/geometry/3d/ConeScatter.h`), so a hitscan weapon's spread means exactly
what a projectile's does.

A kept projectile, in a game that keeps level state, is built the same way and
then moved, with the rest of its prefab, into its instigator's zone by the rule
every run-time spawn follows (`ZonePartitionOf`, `docs/gameplay/inventory.md`,
"Where a drop lands"): the instigator's zone partition, else the zone of the
focus that follows it, else the zone whose bounds hold the origin. It is marked
`KeptWithZone`, which gives it a runtime persistent id ("Kept in a save"). One
launched where no zone answers stays where it was built, unmarked.

### Which way it falls

A shot falls towards the floor of whoever fired it. One fired by a character whose up is not the World's is launched
with a copy of its `GravityFrame` (`InheritGravityFrame`, `docs/physics/rigid-bodies.md`, "An entity's own gravity"),
whether or not it is made to fall, since what it gives off falls by it too. One fired by anybody else, or by nobody, has
none and falls as the World does, whatever its prefab was authored with.

- **Fixed at launch.** Its launcher turning over afterwards bends no shot in the air. A link that carries gravity does
  ("Through a world link").
- **Rolled alike.** Its scatter and the way it is turned onto its path are worked out in its own frame, so a shot fired
  from a wall is the floor's shot turned with the wall.
- **Past an opening from the start.** A shot that starts past a link its instigator is not through falls as one that flew
  through it does ("Which side it starts on").

### Which side it starts on

A muzzle held ahead can be past an opening before its owner is, and one still behind them short of an opening they have
come out of. `Launch` starts the shot on the side the muzzle really is (`RayStartFromOwner`, `docs/zone/links.md`,
"Which side a shot starts on"), so a slow walk through a doorway with a long gun loses no shot:

- **Going in,** it starts in front of the far opening, as far out as the gun reaches in, going the way the gun points there.
- **Coming out,** it starts in front of the opening they went in by, goes through it as any shot does, on its first tick or
  as soon as its speed takes it there, and comes out on their side. That is its one link that tick, and it is not going back.
- **Stored** in the zone it starts in, so views of that zone draw it from its first tick, on every machine.
- **Where that zone is outside the Logic set** nothing would fly it, so it is stored with its instigator and recorded as
  standing there (`docs/zone/membership.md`, "Standing in another zone"). The authority draws it from its first tick. A
  client's mirror has no such record, so there it is drawn by views of its instigator's zone only (`docs/deferred.md`,
  "Displaced entities on a client").

`ProjectileLaunch::Origin` and `Direction` are always given in the space the instigator stands in. An origin farther
than `kHeldOriginReach` (2.5 m) from its instigator, or of a shot with none, is where it was put and stays. The flash and the
sound of a shot belong at `aim.start`, which a launch is not given (`docs/gameplay/abilitykit.md`, "Ability definitions").

A projectile flies on the tick it is launched: the system runs after the ability
pass, where most launches come from, and before attributes resolve, so what it
strikes that tick is resolved that tick.

## Flight and contacts

Each tick the authority moves a flying projectile along the chord of its arc --
exact for straight flight, within a tick's curvature for a falling one -- and
sweeps its sphere along that chord through `PhysicsQueries::SweepShape`,
ignoring sensors, its instigator and everything it has already struck. Walking
characters are struck through the body each carries (`CharacterBody` in
`docs/gameplay/movement.md`) unless `hits_characters` is false.

Contacts are taken nearest first. Each is struck at most once in the
projectile's life: its effects are applied, `projectile.hit` is announced at it,
and the impact cue is appended. Level geometry with no entity of its own is cued
and stops the projectile, and is told nothing. A projectile then passes through
what carries its `passes_through` tag while its hits last, and ends against
anything else.

### A front

A projectile with a `front_half_angle` is an arc that widens as a ripple does: `kProjectileFrontRays` (31) rays fan
out level from where it was launched, each sweeping the projectile's sphere, the middle one its path.

- **Each ray stops at what it meets,** and the rest go on, so a pillar shields only what is behind it. The front ends
  once nothing of it is left, at its `max_hits`, or with its lifetime.
- **Each thing is struck once,** however many rays meet it. What is struck still stands in the way of the others, unless
  it carries the `passes_through` tag. Level geometry with no entity is cued once a tick.
- **What it looks like is drawn at its full size.** The root's scale runs from almost nothing to 1 over its lifetime, so
  author its children as they are to look at the end of it, `speed` times `lifetime` metres from the root. The whole
  of it is drawn, the part a wall has stopped too.
- **Raise `max_hits`.** At its default of 1 the whole front ends at the first entity it strikes.
- **It splashes** where the last of it was stopped, or, with
  `splash_on_expire`, at the end of its path if nothing stopped its middle ray.
- **It flies straight.** One with a `gravity_scale`, or wider than 90 degrees either side, is not launched.
- **Through a link** its middle ray takes it, and it spreads again from the other opening from the next tick. The other
  rays stop at an opening.

At 25 m of reach and 30 degrees either side two rays are 0.9 m apart, so give a wide or far front a `radius` that closes
the gap to what it should not miss. It costs a sweep a ray a tick, 31 times a bolt's.

### Through a world link

A tick's sweep continues through the first linked aperture it enters from the
front, in a direction the link lets a traveller go (`SweepShapeThroughLinks`,
`docs/zone/links.md`, "Queries through a link"), meeting each aperture's local
collision set (`ProjectileSystem::Services::LocalCollision`) wherever its sphere could touch
the opening, so a door set flat on a wall is open and its rim solid wherever the
tick ends. Anything met before the aperture is met
there. Otherwise the projectile is relocated through the link
(`RelocateEntity`) at the fraction of the tick where its sphere's centre
crossed: its velocity is turned by the relocation's own rule, its gravity with it
where the link carries that, its serial
advances so no machine draws it between the two apertures, and the rest of the
tick flies on from the other aperture, meeting, striking and splashing there.
One link a tick: past one, the rest of the tick flies on, but stops in front of
any other aperture it would reach, to cross it on the next tick, as a character
does, and a tick that ends on the exit's plane ends in front of it
(`docs/zone/links.md`, "Far from the world's origin"); a refused one leaves the
rest of the tick to fly straight, every aperture solid to it. Whether it may
cross is `AdmitCrossing` (`docs/zone/links.md`, "Who may cross"), which no
crossing rule claims a projectile for: any valid link whose `Directions` let it
in and whose far zone is in the Physics set. It stays stored where it was
launched, at a link as at a dock, so its logic runs where it ran and a far
zone outside the Logic set does not stop it. Where it now stands is recorded
(`RelocateThroughLink`, `docs/zone/membership.md`, "Standing in another
zone"), so the views of the zone it crossed into, the main view and a linked
view through the link alike, draw its meshes, lights and shadows, and a view
holding only the zone storing it does not; crossing back into the zone storing
it, or its end, forgets it. Past `kMaxDisplacedEntities` (256 group members, a
projectile and its attached children each counting) it is drawn only where it
is stored, counted and logged. A link into a zone outside the
Physics set, or a relocation that refuses (a component of the prefab refuses
relocation), leaves the projectile to fly on as though the link were not there,
into whatever is behind the aperture. A crossing is instant, so it takes no
participation lease.

What the link does to it is `RelocationThrough` (`zone/CrossingAdmission.h`), the same as for a character whose gravity
goes along:

| The link | A shot that falls to the World's floor | A shot fired from a wall |
|---|---|---|
| preserves gravity | goes on falling to the World's floor, and still has no frame | goes on falling towards that wall |
| carries it | is given a frame there, and falls the turned way from then on | falls the turned way from then on |

Through a link that carries gravity the whole arc is carried, the tick it crosses in included. Through one that
preserves it, that tick bends the entry side's way, within the chord of one tick. A link that carries gravity and leaves
the World's up where it was gives no frame. The strength is the World's, not the physics world's.

A sphere's front can meet geometry the exit's set carried through the opening
before its centre reaches the entry's plane, so its contact lies behind the exit's
plane. It crosses there, at the point of the opening nearest its centre, and the
contact counts as made at the exit, so a projectile that passes or ignores what it met
resumes from the exit rather than from inside the wall the exit is set on. Every
sweep from the exit on, in the rest of the tick, meets the exit aperture's set
while it could touch that opening (`SweepShapeFromLinkExit`), so a sphere
resting on the plane of a door set flat on its wall is not stopped by the wall
behind it.

A sphere whose radius is not under `LocalCollisionSets::QueryShapeReach` cannot
meet the sets and meets the level's wall at a door set flat on it. Each sweep that
reaches such an aperture is counted (`ProjectileSystem::BeyondReach`), and a run of
ticks with any is logged once when it starts and once when it ends.
Nothing on the wire changed: the pose and serial travel as for any mirrored
entity, and the mirror holds across the serial change
(`docs/plans/networking.md`, section 7.5).

A projectile ends where it stopped, or wherever it is when its lifetime runs
out. Ending splashes if it has a splash -- when it struck, or on expiry if it was
made to -- reaching, in identity order, the bodies and characters within the
radius, except its instigator and what it already struck, and only what has a
clear line from the end point when it needs sight.

### What a strike is not

Splash is not a strike: it applies effects and announces nothing. A projectile's
consequences are effects, the announcement and the cue, and nothing else: damage is
an effect, death is the owning system's, and anything a struck entity does about
being struck is its responses' (`docs/gameplay/responses.md`).

`projectile.hit` carries `instigator`, `projectile`, `kind`, `point`, `normal`,
`region` and `surface` (what was struck is made of, `docs/physics/rigid-bodies.md`), with the instigator as its instigator. `strike.trace`
announces the same `ProjectileHit` with no projectile, so a door that opens to
any shot answers one event. Strikes, splash and `strike.trace` share their
delivery and their area (`docs/gameplay/strikes.md`).

## Hit regions

A `HitRegion { region, shape, priority }` names a part of an entity: a shape in
its own entity's frame and a gameplay tag. It belongs to its entity or its
entity's parent, so a character's head is a child entity placed at the head. It
collides with nothing and no query sees it.

`HitRegionResolver::RegionStruck` (`physics/HitRegionResolver.h`) says which part a
strike landed on, for projectiles, `strike.trace` and a game's own guns. A
character with an anatomy is struck on a part that names its region itself
(`docs/gameplay/anatomy.md`), and that is the answer. Otherwise it looks for a
`HitRegion`: along the path from where the projectile was this tick, past the
contact by 2 m, the part of the struck entity the ray enters first wins, ties
going to the higher priority. `RaycastShape` in `physics/PhysicsQueries.h` is the
one-shape ray test it uses. The region rides `projectile.hit`, and the projectile's
`hit_scale_query`, if any, is asked `{target, region, kind}` before effects
apply; an answer that is not a finite non-negative number applies them as
authored. A strike that crosses no part has no region. Splash has none and is
never scaled.

What a region means is the game's: the engine never names a head. A `HitRegion` sits
where its entity stands, so it suits a character with no skeleton. One that is
animated has an anatomy, whose parts move with its pose.

## Across machines

The authority flies every projectile and decides every contact. Nothing on any
other machine moves one or applies anything.

- **The body.** A projectile is an ordinary replicated prefab group: its root
  carries `NetReplicated` and `NetSpawnPrefab`, so a client builds the same prefab
  and draws its own mesh. Only the root travels.
- **The pose.** Its `LocalTransform` replicates and is interpolated like any
  mirrored entity's, so a client draws it at the same moment in the past as
  everything around it -- which is what makes a projectile meet a moving target
  on screen where it met it on the authority.
- **Which way it falls.** Its `GravityFrame`, where it has one, replicates and is drawn with the pose it belongs to, as
  a character's is (`docs/plans/networking.md`, section 7.5). Nothing on a client flies by it.
- **The flight.** `ProjectileFlight` carries the instigator, mapped to the
  client's own entity, and the authority ticks it was launched and ended on. A
  client draws a mirrored projectile's meshes only while the tick it is
  presenting (`ReplicationInterpolation::PresentedAuthorityTick`) lies between
  the two, so it is not seen waiting at its muzzle before it was launched, nor
  resting at the wall after it struck. Without a clock estimate it is drawn while
  it has not ended.
  The same rule sets `active` on every particle emitter in the prefab group, so
  a trail placed on the prefab follows only a projectile that is drawn
  (`docs/gameplay/particles.md`, "Placing an effect").
- **The end.** An ended projectile is kept, hidden and inert, for
  `projectile.linger_ticks` before it goes, so that its end reaches every peer
  even when it lived for less than a snapshot interval.
- **Cues.** The impact cue rides the instigator's `AbilityCueLog`, which already
  replicates, so whatever presents an ability's cues presents a projectile's. The entry keeps the way the shot fell where
  it struck (`AbilityCueEntry::GravityFrame`) and is sent with it, so its sparks fall that way on every machine, past a link
  that turned the shot and after its instigator has turned over (`docs/particles/runtime.md`, "On another machine").

Never replicated: `ProjectileMotion` -- velocity, remaining life, what it has
struck. A client could not use it without second-guessing the authority. A save
of a kept projectile holds it ("Kept in a save").

## Leaving the muzzle

A shot flies from the aim, so that it goes where the crosshair is, and a gun is held off to the side of that. A prefab
that names a `muzzle_socket` is seen to leave the gun instead: `ProjectileMuzzleSystem` (`projectile/ProjectileMuzzle.h`)
reads where the instigator's socket is drawn (`PresentedSocketPose`, a view model's stand-in included) in the first frame
that draws the projectile, and writes the difference to the root's `PresentationOffset`. It falls away evenly over
`joins_path_within` metres, so the shot is seen to fly straight from the socket to where it joins its path: a gun whose
barrel points there fires along its barrel.

- **Only what inherits it moves.** Put the mesh or the emitter on a child with `InheritsPresentationOffset`. The root, its
  sweep, its strikes and its impact cue are where they always were, on every machine.
- **Each machine works it out for itself,** from the instigator as it draws it. Nothing about it travels. A mirrored shot
  waits for the tick that first poses it: until then it stands where its prefab was built.
- **No socket, no offset.** An instigator without the socket, or one drawn further off than `joins_path_within` (it went
  through a link since), leaves the projectile on its path.
- The offset turns with the projectile, so a link it passes in those metres carries it along.

The cost is one socket pose for each projectile's first frame and a subtraction a frame until it has joined its path.

## Kept in a save

A projectile is kept only when its prefab says `kept`. A projectile that does
not is never marked, never takes an id and is in no save, so an arena shooter
pays nothing for this; nor is one marked in a game that does not keep level
state (`docs/gameplay/saves.md`, "Level entities").

A kept projectile in flight is a gained member of its zone saved from its source
(`docs/gameplay/saves.md`, "What a zone gained"): its prefab, where it is, and
its patch, whose members are its run-time state, against the default records of
components its prefab does not author:

- `ProjectileMotion`: its velocity, the seconds of flight left, what the
  launcher measured (`magnitude`, `splash_scale`), and everything it has
  struck, each slot written as its target's persistent id or empty, with the
  count. So a piercing shot does not strike again after a load what it struck
  before it. Its definition index is not saved; it is resolved again from the
  prefab.
- `ProjectileFlight`: its instigator, as a persistent id, which a load resolves
  when the instigator arrives (`PendingReferences`), so a strike after both have
  landed credits it. Neither tick is saved: a loaded projectile's launch tick is
  the tick it is loaded on, and its end tick is zero while it flies.

Its `GravityFrame`, where it has one, is saved as any entity's is, so it falls on the same way.

A load spawns the prefab again a few frames after its zone, with the patch over
its root, and on its first tick the authority resolves its definition, stamps
its launch tick and marks it for replication again (`ProjectileSystem::Adopt`).
A projectile that ends stops being kept, so the stretch it lingers after its end
is never saved. Both components' saved forms hold entity references, so neither
follows its row alone (`SavedFormFromRowAlone` is false) and a moving one is
written at every capture of its zone.

### Not yet

- **A firer's own projectile is not predicted.** It appears on the firer's
  screen when the authority's does, a round trip and the interpolation delay
  after the input. A guess would be matched to the authority's projectile by its
  instigator and launch tick, which both already carry, but no machine guesses
  yet (`docs/deferred.md`).
- **No lag compensation.** What a projectile strikes is decided against the
  authority's present, not against what the firer saw.
- **No bounce or homing.** A contact strikes, passes through, or stops. What
  stays attached after it stops is not a projectile: see `contact-lines.md`,
  which reads `ProjectileStops` to learn how one ended.

## What it costs

A flying projectile costs one shape sweep against the physics world and one
capsule test per character per tick, plus a sweep per pass-through, plus one
segment test per active link end, and a second sweep on a tick it crosses one. A launch
asks which side of a link it starts on (`docs/zone/links.md`, "Which side a shot starts on"),
builds a cached prefab package -- a decode of resident data, no file read -- and
the prefab is resolved once. Which way it falls is one component looked for each tick, and 16 bytes on a shot whose
launcher does not fall as the World does or that a link turned. Capacity is a cvar; the default is 256
(`kProjectileDefaultCapacity`).
