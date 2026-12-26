#pragma once

#include <ecs/World.h>
#include <render/StaticMeshComponent.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>

[[nodiscard]] inline bool HasMesh(const World& world, EntityId entity)
{
    return world.TryGetIfRegistered<StaticMeshComponent>(entity) != nullptr
        || world.TryGetIfRegistered<SkinnedMeshComponent>(entity) != nullptr;
}
