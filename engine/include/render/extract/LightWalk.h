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

        ForEachStored<PointLightComponent>(world, partitions, PointQuery, onPoint);
        ForEachStored<SpotLightComponent>(world, partitions, SpotQuery, onSpot);

        for (const EntityId entity : Displaced.Standing)
        {
            const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
            if (transform == nullptr)
                continue;
            CallIfUsable<PointLightComponent>(world, entity, transform->Value, onPoint);
            CallIfUsable<SpotLightComponent>(world, entity, transform->Value, onSpot);
        }
    }

private:
    template <typename Light>
    using StoredLights = std::optional<Query<Read<WorldTransform>, Read<Light>>>;

    template <typename Light, typename OnLight>
    void ForEachStored(const World& world, const StoragePartitionSet& partitions, StoredLights<Light>& query,
                       OnLight& onLight)
    {
        if (!world.IsRegistered<WorldTransform>() || !world.IsRegistered<Light>())
            return;
        if (!query.has_value())
            query.emplace(world);
        query->ForEachChunkIn(partitions, [&](auto& chunk) {
            const auto transforms = chunk.template Read<WorldTransform>();
            const auto lights = chunk.template Read<Light>();
            Displaced.ForEachRowDrawn(chunk, [&](std::uint32_t i) {
                if (IsUsable(lights[i]))
                    onLight(chunk.Entity(i), transforms[i].Value, lights[i]);
            });
        });
    }

    template <typename Light, typename OnLight>
    static void CallIfUsable(const World& world, EntityId entity, const Transform3f& transform, OnLight& onLight)
    {
        const Light* light = world.TryGetIfRegistered<Light>(entity);
        if (light != nullptr && IsUsable(*light))
            onLight(entity, transform, *light);
    }

    template <typename Light>
    [[nodiscard]] static bool IsUsable(const Light& light)
    {
        return light.Enabled && IsUsableForwardLight(light.Intensity, light.Range);
    }

    const World* LastWorld = nullptr;
    StoredLights<PointLightComponent> PointQuery;
    StoredLights<SpotLightComponent> SpotQuery;
    DisplacedInView Displaced;
};
