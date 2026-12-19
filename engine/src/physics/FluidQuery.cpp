#include <physics/FluidQuery.h>

#include "EntityPose.h"

#include <ecs/World.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <world/WorldGravity.h>

#include <vector>

std::optional<Plane> FluidSurfaceOf(const World& world, EntityId volume)
{
    const Collider* collider = world.TryGet<Collider>(volume);
    if (collider == nullptr || !collider->IsTrigger || collider->Mesh.IsValid() || !world.HasComponent<FluidVolume>(volume))
        return std::nullopt;
    const Vec3d up = GravityOf(world).Up;
    const Transform3f place = PlaceOf(world, volume);
    const Quatf turn = place.Rotation.Normalized();
    const float rise = CollisionShapeReach(ScaledCollisionShape(collider->Shape, place.Scale),
                                           turn.Inverse().RotateVector(up));
    return Plane::FromNormalAndPoint(up, place.Position + up * rise);
}

Vec3d FluidFlowOf(const World& world, EntityId volume)
{
    const FluidVolume* fluid = world.TryGetIfRegistered<FluidVolume>(volume);
    return fluid != nullptr ? PlaceOf(world, volume).Rotation.Normalized().RotateVector(fluid->Flow) : Vec3d::Zero();
}

std::optional<FluidSample> QueryFluidAt(const World& world, const PhysicsQueries& queries, const Vec3d& point)
{
    std::vector<EntityId> sensors;
    queries.SensorsAt(point, sensors);
    std::optional<FluidSample> highest;
    for (const EntityId sensor : sensors)
    {
        const std::optional<Plane> surface = FluidSurfaceOf(world, sensor);
        if (!surface)
            continue;
        const float depth = -surface->SignedDistanceTo(point);
        if (!highest || depth > highest->Depth)
            highest = FluidSample{ .Volume = sensor, .Surface = *surface, .Depth = depth };
    }
    return highest;
}
