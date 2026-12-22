#pragma once

#include <ecs/World.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

// The pose a chunk walk draws `entity` at, so a lookup by id agrees with it: its
// history blended at `alpha` when it keeps one, else its WorldTransform.
[[nodiscard]] inline Transform3f ExtractedPoseOf(const World& world, EntityId entity, const WorldTransform& transform,
                                                 double alpha)
{
    if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity))
        return ResolvePresentationPose(*history, alpha);
    return transform.Value;
}
