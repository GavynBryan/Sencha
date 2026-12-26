#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Plane.h>

#include <optional>

class PhysicsQueries;
class World;

struct FluidSample
{
    EntityId Volume;
    // Level, its normal up.
    Plane Surface;
    // Metres from the surface down to the point.
    float Depth = 0.0f;
};

// The level plane through the highest point of a volume's collider; nullopt for an entity
// that is not a FluidVolume, or whose collider is a cooked mesh or no sensor.
[[nodiscard]] std::optional<Plane> FluidSurfaceOf(const World& world, EntityId volume);

// Which way and how fast a volume's fluid moves, in world space; zero for what is not a volume.
[[nodiscard]] Vec3d FluidFlowOf(const World& world, EntityId volume);

// Whether volume `a` is the one that counts where `a` and `b` overlap: the higher surface does, so
// boxes joined into one pool act as one, and of two level ones the lower entity.
[[nodiscard]] bool FluidPrecedes(EntityId a, const Plane& surfaceA, EntityId b, const Plane& surfaceB);

// The fluid that holds `point`; where volumes overlap, the one FluidPrecedes puts first.
[[nodiscard]] std::optional<FluidSample> QueryFluidAt(const World& world, const PhysicsQueries& queries,
                                                      const Vec3d& point);

// The surface that lies within `reach` straight over or under `point`, of the fluid QueryFluidAt
// would choose there. Fluid beside the point is not found.
[[nodiscard]] std::optional<Plane> FluidSurfaceNear(const World& world, const PhysicsQueries& queries,
                                                    const Vec3d& point, float reach);

struct FluidSurfaceHit
{
    EntityId Volume;
    Plane Surface;
    // Metres along the ray.
    float Distance = 0.0f;
};

// Where a ray first goes through the surface of a fluid, from either side. The side of a volume is no surface, nor
// is one that lies inside another fluid.
[[nodiscard]] std::optional<FluidSurfaceHit> FluidSurfaceAlong(const World& world, const PhysicsQueries& queries,
                                                               const Vec3d& origin, const Vec3d& unitDirection,
                                                               float length);
