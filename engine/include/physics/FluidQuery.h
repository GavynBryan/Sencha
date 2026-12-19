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

// The fluid that holds `point`. Where volumes overlap it is the one whose surface is highest,
// so boxes joined into one pool answer as one.
[[nodiscard]] std::optional<FluidSample> QueryFluidAt(const World& world, const PhysicsQueries& queries,
                                                      const Vec3d& point);
