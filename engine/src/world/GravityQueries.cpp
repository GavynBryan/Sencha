#include <world/GravityQueries.h>

#include <ecs/World.h>
#include <world/GravityFrame.h>

std::optional<EntityGravityAnswer> GravityQueries::OfEntity(EntityId target) const
{
    if (!Entities.IsAlive(target))
        return std::nullopt;
    const Gravity gravity = GravityOf(Entities, target);
    // From zero, so an axis it does not point along is +0 rather than -0.
    return EntityGravityAnswer{ .Down = Vec3d::Zero() - gravity.Up,
                                .Strength = gravity.Strength,
                                .IsTheWorlds = gravity.Up == GravityOf(Entities).Up };
}
