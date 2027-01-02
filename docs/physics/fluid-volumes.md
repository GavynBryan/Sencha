# Fluid volumes

A `FluidVolume` (`engine/include/physics/components/FluidVolume.h`) marks a sensor whose
inside is fluid. The entity also carries a `Collider` with `IsTrigger`, which says where
the fluid is, so a fluid volume is sensed, saved and given responses as any other sensor
is (`docs/physics/sensor-overlaps.md`). Shots and sight pass through it: a query meets
sensors only when it asks to.

## The surface

`FluidSurfaceOf` (`physics/FluidQuery.h`) is the level plane through the highest point of
the volume's collider, with the entity's scale and rotation. It stays level when the
volume is turned. A volume whose collider is a cooked mesh has no surface and holds no
fluid.

A brush draws it. **Make Fluid Volume** in Kyusu gives a brush `volume`, `volume_sensor`
and `fluid_volume`; the cook gives the volume's entity a `StaticMesh` of the brush's level
top, in the material painted there (`cook/FluidSurfaceCook.h`), cut into squares whose corners waves
move. `surface_cell` is how many metres across they are, 0.5 unless changed and from 0.1 to 4. The squares lie on lines
fixed in the world, so volumes set side by side meet corner to corner, and a surface with the area of
more than 65536 is cut into wider ones, with a warning. It casts no shadow,
and the light bakes do not see it. A brush whose "Visible in game" is off holds fluid and
draws nothing. The cook refuses, by name, a drawn volume whose top is not level, and one
whose entity already has a `StaticMesh`.

### How it looks

The material painted on the level top draws the surface, and Kyusu's solid viewports draw it
there too (`render/FluidSurfaceDraws.h`). One that names the shader `sencha.fluid_surface` gets
a swell and waves that rise and fall, moving ripples, a reflection that grows as it is looked along, the lights' glints, a colour that
thickens with the fluid behind each pixel and foam where something stands in it. From below it is
a round window with the fluid mirrored about it. `asset://materials/engine/water.smat` is one,
ready to paint; copy it to change it. Its material must be blended and double sided.

| Value | Meaning |
|---|---|
| `base_color_factor` | The fluid's colour, and as alpha the most of what lies under it that it hides. |
| `normal_texture`, `normal_scale` | The ripples and how steep they are. |
| `roughness_factor` | How far the lights' glints spread, and how blurred the room is that it reflects. |
| `shader_params[0]` | Metres a ripple pattern covers; its drift in metres per second; the metres of fluid that hide 63% of what they can; the metres of depth over which foam fades. |
| `shader_params[1]` | Foam's strength; how far the ripples bend what is seen through them, 1 as water does and 0 not at all; metres the swell rises and sinks by at most; metres from crest to crest of its longest wave. |

What lies under the surface is seen bent by its ripples and its waves, the more the deeper it lies, and
so is the room above from below. The shader reads a copy of the opaque scene for it, which a frame with
such a surface in view pays for once; `render.refraction` off leaves the copy out and the view through the
surface straight, as it always is in a linked view and in Kyusu's viewports. A blended surface under the fluid, such as
glass, shows through it and is not bent.

In a [reflection volume](../renderer/reflections.md) it reflects the room from above, the lamp over a pool under that lamp.
Outside one it reflects one colour, that of the ambient light. The volume's box has to reach down past the surface.
In a volume or not, it mirrors what is on screen first, what moves included
([how](../renderer/reflections.md#looking-in-the-frame-first)), except in a linked view and in Kyusu's viewports.

Lights are worked out in two places. The diffuse light of one without a shadow is worked out at the squares'
corners and blended across them, which is what lets a pool have many lamps cheaply. The swell shades it and the
ripples do not. Its glint is worked out for each pixel, ripples and all, and so is all the light of one with a shadow.

The swell and the ripples are placed by world position, so the surfaces of volumes set side by side join.

Waves move the surface at most 0.25 m up or down (`kFluidWaveReach`), and only its picture: what floats, swims
and looks goes by the level plane. They settle to it within half a metre of an eye that is near the plane, so
that no wave comes between that eye and the fluid it is over, and are free from 3 m. Which side of the surface is
drawn is the side of the plane the eye is on.

## What fluid is here

`QueryFluidAt` answers for one point: which volume holds it, that volume's surface, and how
many metres under the surface the point is. `FluidSurfaceNear` finds the surface from outside, within a
reach straight over or under the point, and `FluidSurfaceAlong` where a ray first goes through one. Content asks the
last with `physics.trace` and `triggers` set to `fluids`. They are the only ways to ask. Where volumes overlap
the highest surface counts, so boxes joined into one pool answer as one; between equal
surfaces it is the volume with the lower entity id.

It asks the physics world for the sensors at the point (`PhysicsQueries::SensorsAt`), so a
volume in a zone that takes no part in physics holds nothing.

## What it does to a character

A character that carries an `Immersion` is slowed, floats and swims as its movement profile
says (`docs/gameplay/movement.md`, "Swimming").

`flow` is how fast the fluid moves, in metres per second along the volume's own axes, and
so it turns with the volume. `FluidFlowOf` gives it in world space. It carries a swimmer.

## What it does to a body

Every dynamic `RigidBody` in a fluid volume is lifted, slowed and carried by it, with nothing
to add to the body. Its `buoyancy` says how it behaves: above 1 it floats with one part in
`buoyancy` of it under the surface, at 1 it neither rises nor sinks, and below 1 it sinks. The
default is 0.8 (`kDefaultBodyBuoyancy`), so a prop nobody thought about settles on the bottom,
and crates and barrels are authored to float.

The volume says the rest:

| Field | Meaning |
|---|---|
| `flow` | The velocity the fluid moves at; drag brings a body to it. |
| `density_scale` | Multiplies the `buoyancy` of every body in it. 1 is water. |
| `linear_drag` | Slows a body by the square of its speed against the fluid. About 1 is a box in water. |
| `angular_drag` | Slows its turning. |

The lift is against what the body falls with, its `gravity_scale` and its own up included
(`docs/physics/rigid-bodies.md`, "A body's own gravity"). So how high it floats does not depend on the scale. One with a
scale of 0 is not lifted, and one with a scale below zero falls up and is pressed down. One that falls to a wall is lifted
away from that wall and not to the surface (`docs/deferred.md`, "Swimming on a wall").

Drag grows with the body's lift, `buoyancy` times `density_scale`, and the backend gives a body
barely under the surface the drag of one wholly under.

The lift acts at the middle of the part that is under, so a tilted slab turns flat.

`FluidBuoyancy` does this, between the bodies' sync and the physics step
(`PhysicsStepSystem`). It reads who is in which volume from `SensorOverlaps`, which tests
every moving body against every sensor anyway, so a body feels the fluid from the step after
the one it enters on. Where volumes overlap, the highest surface alone acts on a body, as it
does for `QueryFluidAt`.

A group of bodies (`docs/physics/rigid-bodies.md`, "Body groups") takes its entity's `buoyancy`, or its own where the
entity has no `RigidBody`. The sensors say only that the entity is in the volume, so each body of it is tried against the
volume's shape: an arm that hangs beside a raised pool is not lifted.

A floating body that has stopped bobbing goes to sleep and costs next to nothing. Moving the volume,
changing its fields or removing it wakes the bodies in it. One authored `asleep` under the
surface stays there until something touches it.

## Solid patches

Part of a surface can turn solid and back. The verb `fluid.solidify` takes a prefab (`solid`), a `point` within half a
metre of a surface and a `radius` of up to 8 metres. What the solid is, such as a crust or a gel, is the prefab's
to say. Its root carries:

| Component | Says |
|---|---|
| `FluidSolid` | `thickness`; `rise`, how far its top stands over the level; `lasts`, the seconds until it is fluid again, 0 for good; `unevenness`, how far its edge may fall short of the radius. |
| `Collider` | `friction`, `restitution`, `surface` and `profile`. Its shape is replaced. |
| `StaticMesh`, if it is to be seen | the material, and whether it casts shadows. Its mesh is replaced, so name any. |

`FluidSolidSystem` (`fluid/FluidSolidSystem.h`) keeps where the surface is solid, on the authority. It spawns the prefab
once for each 7.5 m square that holds any, as a tile, and gives it a `FluidSolidTile`: 16 x 16 corners half a metre
apart, lying on lines fixed in the world. Each corner has a value from 0 to 255. It is solid from 128 up, and between two
corners the edge lies where the value blended between them is 128. Tiles side by side both hold the corners between them.

- Every corner loses value in 32 equal steps over `lasts`, so a patch shrinks from its edge by up to half a metre and
  then goes. Every tile takes a step on the same tick, so one goes up to a 32nd of `lasts` early.
- Solidifying what is solid starts its time again.
- With `unevenness` the edge falls short of the radius by another amount at each corner, up to that many metres or half the
  radius. The amount belongs to the corner, so solidifying again does not move the edge.
- What a character or a body that moves is in stays fluid, until a later call finds it clear.
- A corner that is solid belongs to one prefab. Another cannot take it until it is fluid.
- A patch ends within half a metre outside the fluid, so that no gap is left along a wall. It comes through a wall thinner
  than that.

`FluidSolidColliders` (`physics/FluidSolidColliders.h`) gives each tile's `Collider` its slab, on every machine, before
the bodies are matched to their colliders. The slab is worked out from the corners, so it is never saved or sent. Whatever
is under it meets a ceiling, and what stood on it falls when it goes. The volume under it is fluid as before.

`FluidSolidMeshSystem` (`fluid/FluidSolidMeshSystem.h`) gives each tile's `StaticMesh` the same slab to draw, where
something presents. Every face is lit flat, and its texture coordinates are metres along the face, which go on from
one tile to the next. Both make theirs from one `FluidSolidSlab`, and again only for a tile whose slab changed shape:
a value that moves no edge of it, as one amid the solid ones, changes nothing (`FluidSolidChanges`).

The solid slabs are cut out of the fluid's waves ([below](#what-it-shows-of-what-moves-in-it)), which turn back at them
as at the edge of the water. The fluid's surface is still drawn under a slab. Its material's own swell is not cut, so keep
`rise` above the swell's height (0.015 m in `materials/engine/water.smat`), or the fluid washes over the slab.

A tile is saved with its zone and replicated, both as any spawned prefab is. A client does not foresee one: it is
solid there when the snapshot that brings it arrives.

## What it does to a view

While the presented eye is inside a volume, `FluidViewSystem` (`app/FluidViewSystem.h`) holds the
[submerged effect](../renderer/post-effects.md#the-submerged-effect) with the volume's look:

| Field | Meaning |
|---|---|
| `fog_color` | The colour distance fades into, in linear light. |
| `fog_density` | How fast light is lost: `exp(-fog_density * d)` is left after `d` metres of a colour the fluid has none of. Its own colour is lost at 0.4 of that rate, so it carries furthest. |
| `ripple` | How far the picture sways, as a fraction of its height. None under `render.reduced_flashing`. |

The eye is the one the frame is drawn from, after shakes and links. Nothing is drawn for a dry one.

Going through the surface is eased, as the eye is never drawn halfway. The fluid thickens over 0.15
seconds as the eye goes under, and for 0.45 seconds either way the
[film effect](../renderer/post-effects.md#the-fluid-film-effect) runs off the view in the fluid's colour. An
eye that moves more than 2 metres in a frame was put where it is, and sees neither.

## What it does to sound

`submerged_mix` names a [mix state](../audio/mix-states.md), in force while the presented eye, which is also
where sound is heard from, is inside the volume. The volume keeps the state loaded. A volume without one sounds dry. For water, muffle whatever is in the
world, let its pitch waver, and leave the menus alone:

```json
{
  "type": "mix.state",
  "version": 1,
  "data": {
    "changes": [ { "bus": "World", "gain": 0.8, "low_pass": 800, "waver": 0.4 } ],
    "fade_in": 0.1,
    "fade_out": 0.3
  }
}
```

It fades as the state says, whether the eye went through the surface or was put under it. While no view is
drawn the mix stays as it was. Going straight from one volume into another fades from one state to the other.

## Which side of the surface a view is on

A view is wholly above the surface or wholly under it. The game's camera policy calls
`KeepEyeClearOfFluid`, which holds the presented eye off the surface
([camera.md](../gameplay/camera.md#holding-the-eye-off-a-surface)). A fixed camera is left where the
level put it.

## What it shows of what moves in it

`FluidDisturbanceSystem` (`app/FluidDisturbanceSystem.h`) watches every character, rigid body and shown
projectile that meets a surface, where something presents. Going through the surface pushes on it once, and
moving about in it does every 0.2 seconds; a character does so faintly even at rest, and a body at rest
not at all. How hard a push is grows with the thing's speed and the root of its mass (`physics/FluidDisturbance.h`).
A character weighs what its controller says, a body weighs what all of its group does in the simulation, and a projectile what water its size would.

The pushes (`FluidImpulses`, `render/FluidImpulses.h`) start waves, which the GPU moves on a grid of 512 x 512
texels over a 32 m square around the main camera. Each push presses a dip into the surface with a rim around it. From
then on every texel is pulled towards the height of its neighbours, 60 times a second, so waves spread, cross, turn back
at the edge of the water and go round its corners, and something that swims trails them. They are drawn between
steps, and die away over a few seconds.

| Part | What it does |
|---|---|
| `FluidRippleExtraction` (`app/`) | Says where the square lies, which surfaces are on it, what pushed on them, and whether a view sees any. |
| `FluidRippleClock` (`render/`) | Says which steps a frame owes. None while the water is still, which it is five seconds after the last push. |
| `FluidRippleMask` (`graphics/vulkan/`) | Draws those surfaces from straight above, then what is solid of them: where there is water for a wave to run on. |
| `FluidRippleMapPass` (`graphics/vulkan/`) | Draws the steps, and from the last one the `FluidRippleMap`: how far the waves lean a level surface, and lift it. |

`sencha.fluid_surface` samples that map, so the waves show in its shape, its reflection, its glints and its foam, and cost
the same however many there are. A surface with another shader samples it with `LeanOfRipples` and `HeightOfRipples`
(`fluid_ripples.glsli`). Every wave runs at one speed, that of a wave a metre long under the world's gravity.

Something that goes through hard enough also throws a splash: the volume's `splash_cue` is presented at that
point, along the surface's normal, with how hard it was as the port `strength`
([abilitykit.md](../gameplay/abilitykit.md#presentation)). `templates/fps` scales a splash by it
([particles.md](../gameplay/particles.md#splash-textures)). What it throws up falls as the water does, the World's way,
whichever way what went in was falling.
With no cue there are waves and no splash.

Each machine makes these from what it draws, so they are the same for a predicted swimmer, a remote one and a
prop, are never replicated or saved, and never change the simulation.

## Limits

- A solid patch does not follow a volume that moves.
- A wave higher than a slab's `rise`, such as a hard splash about a metre away makes, laps over its rim: the surface
  is drawn between corners that lie on both sides of it.
- A tile's collision and its mesh are built again whole when its slab changes shape. On a desktop processor, optimised,
  a 1.5 m patch cost about 0.07 ms to ask for and 0.15 ms to spawn and make solid, and an 8 m one 0.75 ms and 1.6 ms:
  ask for wide ones seldom.
- Waves run only within the map's square, 24 m ahead of the main camera and 8 m behind it, in every view, and fade out
  at its edge. The map holds one level, so where one pool lies straight over another each shows both's waves.
- Waves that no view has seen for two seconds, or for 120 frames, are forgotten.
- Nothing but the edge of the water and a solid patch turns a wave back: a post or a crate standing in it does not.
- A fluid volume does not continue through a world link, and a room seen through one takes the
  main view's fluid (`docs/deferred.md`, "A linked view of another fluid").
- The fluid itself ends at a level plane, whatever waves are drawn on it. Moving or turning the entity moves it.
  Scaling it after its body exists does not resize what holds the fluid, as with any
  sensor, so a volume that rises is one that moves up.
- A wave shorter than two squares of the surface is not in its shape, only in its shading. An outlined volume's
  outline is drawn around the level surface.
- A lamp without a shadow that is nearer the surface than a square is wide lights it more softly than it would a floor,
  and one whose light falls wholly between the squares' corners leaves only its glint. A smaller `surface_cell` helps.
- Waves do not stop at the fluid's edge, so one there rises past the wall it meets, or sinks and shows the wall.
- A wave seen from so low that it hides another's near side is drawn over it, and the two blend.
- Two volumes side by side with different `surface_cell` do not meet corner to corner, and waves open slits there.
- Fog counts every metre under the surface's level, so from inside a tank with a window the dry room
  beyond is fogged as if it were full.
- A body that touches a volume is lifted as if the fluid went on past the volume's sides and
  floor, so a pool is walled in or ends where bodies do not cross its edge.
- A changed `buoyancy` acts when the body is next awake; `PhysicsWorld::WakeBody` wakes it.
- A volume that never stops moving keeps every body in and beside it awake.
- A body whose collider is a triangle mesh has no inside and is not lifted.
