#pragma once

#include <ecs/World.h>
#include <physics/PhysicsTypes.h>
#include <world/transform/TransformComponents.h>

// Where an entity stands in the world; its local transform where none is propagated.
[[nodiscard]] inline Transform3f PlaceOf(const World& world, EntityId entity)
{
    if (const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity))
        return transform->Value;
    const LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    return transform != nullptr ? transform->Value : Transform3f::Identity();
}

[[nodiscard]] inline BodyTransform ReadPose(const World& world, EntityId entity)
{
    const Transform3f place = PlaceOf(world, entity);
    return { place.Position, place.Rotation };
}
