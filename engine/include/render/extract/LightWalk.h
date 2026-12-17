#pragma once

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/LightSelection.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/DisplacedEntities.h>

#include <cstdint>
#include <optional>

// The one walk of the lights a set of partitions draws, shared by every extraction of lights.
// Retains its queries and its record of displaced entities between calls.
class LightWalk
{
public:
    // Calls `onPoint(entity, transform, light)` and `onSpot(...)` for each light that is enabled
    // and of usable range and intensity, where it stands in `partitions`. Order: the stored
    // points, the stored spots, then those displaced in from other partitions.
    template <typename OnPoint, typename OnSpot>
    void ForEachUsableLight(const World& world, const StoragePartitionSet& partitions, OnPoint&& onPoint,
                            OnSpot&& onSpot)
    {
        if (LastWorld != &world)
        {
            PointQuery.reset();
            SpotQuery.reset();
            LastWorld = &world;
        }
        CollectDisplacedInto(world, partitions, Displaced);

        if (world.IsRegistered<WorldTransform>() && world.IsRegistered<PointLightComponent>())
        {
            if (!PointQuery.has_value())
                PointQuery.emplace(world);
            PointQuery->ForEachChunkIn(partitions, [&](auto& chunk) {
                const auto transforms = chunk.template Read<WorldTransform>();
                const auto lights = chunk.template Read<PointLightComponent>();
                Displaced.ForEachRowDrawn(chunk, [&](std::uint32_t i) {
                    if (IsUsable(lights[i]))
                        onPoint(chunk.Entity(i), transforms[i].Value, lights[i]);
                });
            });
        }

        if (world.IsRegistered<WorldTransform>() && world.IsRegistered<SpotLightComponent>())
        {
            if (!SpotQuery.has_value())
                SpotQuery.emplace(world);
            SpotQuery->ForEachChunkIn(partitions, [&](auto& chunk) {
                const auto transforms = chunk.template Read<WorldTransform>();
                const auto lights = chunk.template Read<SpotLightComponent>();
                Displaced.ForEachRowDrawn(chunk, [&](std::uint32_t i) {
                    if (IsUsable(lights[i]))
                        onSpot(chunk.Entity(i), transforms[i].Value, lights[i]);
                });
            });
        }

        for (const EntityId entity : Displaced.Standing)
        {
            const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
            if (transform == nullptr)
                continue;
            const PointLightComponent* point = world.TryGetIfRegistered<PointLightComponent>(entity);
            if (point != nullptr && IsUsable(*point))
                onPoint(entity, transform->Value, *point);
            const SpotLightComponent* spot = world.TryGetIfRegistered<SpotLightComponent>(entity);
            if (spot != nullptr && IsUsable(*spot))
                onSpot(entity, transform->Value, *spot);
        }
    }

private:
    template <typename Light>
    [[nodiscard]] static bool IsUsable(const Light& light)
    {
        return light.Enabled && IsUsableForwardLight(light.Intensity, light.Range);
    }

    const World* LastWorld = nullptr;
    std::optional<Query<Read<WorldTransform>, Read<PointLightComponent>>> PointQuery;
    std::optional<Query<Read<WorldTransform>, Read<SpotLightComponent>>> SpotQuery;
    DisplacedInView Displaced;
};
