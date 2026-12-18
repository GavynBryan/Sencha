#include <render/extract/LightExtractionSystem.h>

#include <math/geometry/3d/Sphere.h>
#include <render/LightSelection.h>
#include <render/RenderEntityKey.h>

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
    if (!camera.ViewFrustum.IntersectsSphere(Sphere(transform.Position, light.Range)))
        return;
    out.push_back(MakePointLightCandidate(MakeWorldEntityKey(entity), transform.Position, light, softness));
}

void AddSpotCandidate(EntityId entity, const Transform3f& transform, const SpotLightComponent& light,
                      const CameraRenderData& camera, float softness, std::vector<ForwardLightCandidate>& out)
{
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
    std::vector<ForwardLightCandidate> candidates;
    Walk.ForEachUsableLight(
        world, partitions,
        [&](EntityId entity, const Transform3f& transform, const PointLightComponent& light) {
            AddPointCandidate(entity, transform, light, camera, lights.ShadowSoftness, candidates);
        },
        [&](EntityId entity, const Transform3f& transform, const SpotLightComponent& light) {
            AddSpotCandidate(entity, transform, light, camera, lights.ShadowSoftness, candidates);
        });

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
