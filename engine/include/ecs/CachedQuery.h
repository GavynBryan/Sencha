#pragma once

#include <ecs/Query.h>
#include <ecs/World.h>

#include <concepts>
#include <optional>

// A Query kept from one tick to the next, since making one scans the archetypes. Made again
// when it is asked for another world.
template <typename QueryT>
class CachedQuery
{
public:
    // A const World answers a query that writes nothing.
    template <typename WorldT>
        requires std::constructible_from<QueryT, WorldT&>
    [[nodiscard]] QueryT& In(WorldT& world)
    {
        if (Queried != &world)
        {
            Made.emplace(world);
            Queried = &world;
        }
        return *Made;
    }

private:
    const World* Queried = nullptr;
    std::optional<QueryT> Made;
};
