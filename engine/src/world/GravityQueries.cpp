#include <world/GravityQueries.h>

#include <ecs/World.h>
#include <world/GravityFrame.h>

std::optional<EntityGravityAnswer> GravityQueries::OfEntity(EntityId target) const
{
    if (!Entities.IsAlive(target))
        return std::nullopt;
    const Gravity gravity = GravityOf(Entities, target);
    return EntityGravityAnswer{ .Down = gravity.Down(),
                                .Strength = gravity.Strength,
                                .IsTheWorlds = FallsAsTheWorldDoes(Entities, target) };
}
