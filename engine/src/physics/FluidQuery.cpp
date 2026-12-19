#include <physics/FluidQuery.h>

#include "EntityPose.h"

#include <ecs/World.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <world/WorldGravity.h>

#include <span>
#include <vector>

namespace
{
// The fluid among `entities` that FluidPrecedes puts first, sampled at `point`.
std::optional<FluidSample> FirstFluidOf(const World& world, std::span<const EntityId> entities, const Vec3d& point)
{
    std::optional<FluidSample> first;
    for (const EntityId entity : entities)
    {
        const std::optional<Plane> surface = FluidSurfaceOf(world, entity);
        if (!surface || (first && !FluidPrecedes(entity, *surface, first->Volume, first->Surface)))
            continue;
        first = FluidSample{ .Volume = entity, .Surface = *surface, .Depth = -surface->SignedDistanceTo(point) };
    }
    return first;
}
} // namespace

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

bool FluidPrecedes(EntityId a, const Plane& surfaceA, EntityId b, const Plane& surfaceB)
{
    // Every surface faces up, so the higher one has the smaller D.
    return surfaceA.D != surfaceB.D ? surfaceA.D < surfaceB.D : a < b;
}

std::optional<FluidSample> QueryFluidAt(const World& world, const PhysicsQueries& queries, const Vec3d& point)
{
    std::vector<EntityId> sensors;
    queries.SensorsAt(point, sensors);
    return FirstFluidOf(world, sensors, point);
}

std::optional<Plane> FluidSurfaceNear(const World& world, const PhysicsQueries& queries, const Vec3d& point, float reach)
{
    std::vector<EntityId> touching;
    queries.OverlapShape(CollisionShape::MakeSphere(reach), point, Quatf::Identity(), touching,
                         PhysicsQueryFilter{ .IncludeTriggers = true, .IncludeCharacters = false });
    const std::optional<FluidSample> fluid = FirstFluidOf(world, touching, point);
    return fluid ? std::optional(fluid->Surface) : std::nullopt;
}
