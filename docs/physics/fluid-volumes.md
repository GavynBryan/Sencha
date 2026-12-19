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
top, in the material painted there (`document/FluidSurfaceCook.h`). It casts no shadow,
and the light bakes do not see it. A brush whose "Visible in game" is off holds fluid and
draws nothing. The cook refuses, by name, a drawn volume whose top is not level, and one
whose entity already has a `StaticMesh`.

## What fluid is here

`QueryFluidAt` answers for one point: which volume holds it, that volume's surface, and how
many metres under the surface the point is. It is the one way to ask. Where volumes overlap
the highest surface counts, so boxes joined into one pool answer as one; between equal
surfaces it is the volume with the lower entity id.

It asks the physics world for the sensors at the point (`PhysicsQueries::SensorsAt`), so a
volume in a zone that takes no part in physics holds nothing.

## What it does to a character

A character that carries an `Immersion` is slowed, floats and swims as its movement profile
says (`docs/gameplay/movement.md`, "Swimming").

`flow` is how fast the fluid moves, in metres per second along the volume's own axes, and
so it turns with the volume. `FluidFlowOf` gives it in world space. It carries a swimmer.

## Limits

- A fluid volume does not continue through a world link.
- Its surface is flat and does not move by itself. Moving or turning the entity moves it.
  Scaling it after its body exists does not resize what holds the fluid, as with any
  sensor, so a volume that rises is one that moves up.
