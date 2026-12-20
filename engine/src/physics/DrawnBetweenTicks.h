#pragma once

#include <ecs/CommandBuffer.h>
#include <ecs/World.h>
#include <world/transform/TransformHistory.h>

// As the camera is, or what the step moves steps against it.
inline void DrawBetweenTicks(const World& world, CommandBuffer& commands, EntityId entity)
{
    if (world.IsRegistered<WorldTransformHistory>() && !world.HasComponent<WorldTransformHistory>(entity))
        commands.AddComponent<WorldTransformHistory>(entity, WorldTransformHistory{});
}
