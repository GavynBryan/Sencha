#pragma once

#include <ecs/ComponentTypeId.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <span>
#include <utility>
#include <vector>

// Serializers a game module put in a registry, taken out again when this goes. That has to be while the module
// is still mapped: it made them, and their destructors are its code.
class LentComponentSerializers
{
public:
    LentComponentSerializers() = default;
    LentComponentSerializers(ComponentSerializerRegistry& registry, std::span<const ComponentTypeId> added)
        : Registry(&registry)
        , Added(added.begin(), added.end())
    {
    }
    ~LentComponentSerializers() { TakeBack(); }

    LentComponentSerializers(LentComponentSerializers&& other) noexcept { *this = std::move(other); }
    LentComponentSerializers& operator=(LentComponentSerializers&& other) noexcept
    {
        std::swap(Registry, other.Registry);
        std::swap(Added, other.Added);
        return *this;
    }

    void TakeBack()
    {
        for (const ComponentTypeId type : Added)
            (void)Registry->Remove(type);
        Added.clear();
    }

private:
    ComponentSerializerRegistry* Registry = nullptr;
    std::vector<ComponentTypeId> Added;
};
