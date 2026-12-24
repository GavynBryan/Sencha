#pragma once

#include <ecs/World.h>
#include <world/transform/TransformComponents.h>

// `entity` or the nearest thing it hangs from through Parent that `accepts` takes, or none. Any number of entities up,
// so not for a hierarchy whose parentage may be damaged into a ring.
template <typename Predicate>
[[nodiscard]] EntityId NearestAtOrAbove(const World& world, EntityId entity, const Predicate& accepts)
{
    while (world.IsAlive(entity))
    {
        if (accepts(entity))
            return entity;
        const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
        entity = parent != nullptr ? parent->Entity : EntityId{};
    }
    return {};
}
