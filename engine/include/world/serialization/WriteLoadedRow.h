#pragma once

#include <ecs/World.h>
#include <world/serialization/SceneSerializationContext.h>

#include <cstring>
#include <type_traits>
#include <utility>

// Gives a component the entity already has the value a load read for it, so that its hooks hold
// and let go once each whatever `row` had.
template <typename T>
bool WriteLoadedRow(World& world, EntityId entity, const T& value, LoadedRow row)
{
    if (row == LoadedRow::Unwritten)
        return world.InitializeComponent<T>(entity, value);
    if constexpr (std::is_empty_v<T>)
        return true;
    else
    {
        // An index keyed by the value would lose the entity, told of the same one twice and then that it went.
        if (std::memcmp(std::as_const(world).TryGet<T>(entity), &value, sizeof(T)) == 0)
            return true;
        return world.ReplaceComponent<T>(entity, value);
    }
}
