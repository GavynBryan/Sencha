#pragma once

#include <ecs/World.h>

// Calls Clear on each of these the World holds.
template <typename... Resources>
void ClearResources(World& world)
{
    const auto clear = [](auto* resource) {
        if (resource != nullptr)
            resource->Clear();
    };
    (clear(world.TryGetResource<Resources>()), ...);
}
