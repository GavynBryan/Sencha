#include <render/extract/LightExtractionSystem.h>

#include <math/geometry/3d/Sphere.h>
#include <render/LightSelection.h>
#include <render/RenderEntityKey.h>
#include <zone/DisplacedEntities.h>

#include <vector>

namespace
{
// One World means one entity namespace: generational EntityId is the stable
// ordering identity, and the registry-era key fields stay at their defaults.
RenderEntityKey MakeWorldEntityKey(EntityId entity)
{
    return RenderEntityKey{ .Entity = entity };
}

void AddPointCandidate(EntityId entity, const Transform3f& transform, const PointLightComponent& light,
                       const CameraRenderData& camera, float softness, std::vector<ForwardLightCandidate>& out)
{
    if (!light.Enabled || !IsUsableForwardLight(light.Intensity, light.Range))
        return;
    if (!camera.ViewFrustum.IntersectsSphere(Sphere(transform.Position, light.Range)))
        return;
    out.push_back(MakePointLightCandidate(MakeWorldEntityKey(entity), transform.Position, light, softness));
}

void AddSpotCandidate(EntityId entity, const Transform3f& transform, const SpotLightComponent& light,
                      const CameraRenderData& camera, float softness, std::vector<ForwardLightCandidate>& out)
{
    if (!light.Enabled || !IsUsableForwardLight(light.Intensity, light.Range))
        return;
    const Sphere bounds =
        MakeSpotBoundingSphere(transform.Position, transform.Forward(), light.Range, light.OuterAngleDegrees);
    if (!camera.ViewFrustum.IntersectsSphere(bounds))
        return;
    out.push_back(MakeSpotLightCandidate(MakeWorldEntityKey(entity), transform, light, softness));
}
} // namespace

void LightExtractionSystem::Extract(
    const World& world,
    const StoragePartitionSet& partitions,
    const CameraRenderData& camera,
    RenderLightSet& lights,
    std::vector<SpotShadowRequest>& shadowRequests,
    std::vector<PointShadowRequest>& pointShadowRequests,
    LightExtractionCounts* counts)
{
    if (LastWorld != &world)
    {
        PointQuery.reset();
        SpotQuery.reset();
        LastWorld = &world;
    }

    std::vector<ForwardLightCandidate> candidates;

    if (world.IsRegistered<WorldTransform>()
        && world.IsRegistered<PointLightComponent>())
    {
        if (!PointQuery.has_value())
            PointQuery.emplace(world);

        PointQuery->ForEachChunkIn(partitions, [&](auto& view)
        {
            const auto transforms = view.template Read<WorldTransform>();
            const auto pointLights = view.template Read<PointLightComponent>();
            for (uint32_t i = 0; i < view.Count(); ++i)
                AddPointCandidate(view.Entity(i), transforms[i].Value, pointLights[i], camera, lights.ShadowSoftness,
                                  candidates);
        });
    }

    if (world.IsRegistered<WorldTransform>()
        && world.IsRegistered<SpotLightComponent>())
    {
        if (!SpotQuery.has_value())
            SpotQuery.emplace(world);

        SpotQuery->ForEachChunkIn(partitions, [&](auto& view)
        {
            const auto transforms = view.template Read<WorldTransform>();
            const auto spotLights = view.template Read<SpotLightComponent>();
            for (uint32_t i = 0; i < view.Count(); ++i)
                AddSpotCandidate(view.Entity(i), transforms[i].Value, spotLights[i], camera, lights.ShadowSoftness,
                                 candidates);
        });
    }

    CollectDisplacedInto(world, partitions, Displaced);
    for (const EntityId entity : Displaced)
    {
        const WorldTransform* transform =
            world.IsRegistered<WorldTransform>() ? world.TryGet<WorldTransform>(entity) : nullptr;
        if (transform == nullptr)
            continue;
        if (const PointLightComponent* point =
                world.IsRegistered<PointLightComponent>() ? world.TryGet<PointLightComponent>(entity) : nullptr)
            AddPointCandidate(entity, transform->Value, *point, camera, lights.ShadowSoftness, candidates);
        if (const SpotLightComponent* spot =
                world.IsRegistered<SpotLightComponent>() ? world.TryGet<SpotLightComponent>(entity) : nullptr)
            AddSpotCandidate(entity, transform->Value, *spot, camera, lights.ShadowSoftness, candidates);
    }

    ForwardLightSelectionCounts selectionCounts;
    SelectForwardLights(candidates, camera.Position, lights, shadowRequests,
                        pointShadowRequests, &selectionCounts);
    if (counts != nullptr)
    {
        counts->FrustumCandidates = selectionCounts.Candidates;
        counts->Packed = selectionCounts.Packed;
    }
}

void LightExtractionSystem::Extract(
    const World& world,
    const CameraRenderData& camera,
    RenderLightSet& lights,
    std::vector<SpotShadowRequest>& shadowRequests,
    std::vector<PointShadowRequest>& pointShadowRequests,
    LightExtractionCounts* counts)
{
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    for (EntityId entity : world.GetAliveEntities())
        partitions.Add(world.GetEntityPartition(entity));

    Extract(world, partitions, camera, lights, shadowRequests,
            pointShadowRequests, counts);
}
