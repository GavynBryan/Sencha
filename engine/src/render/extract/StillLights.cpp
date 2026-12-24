#include <render/extract/StillLights.h>

#include <math/geometry/3d/Sphere.h>
#include <render/ShadowResidency.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <optional>

namespace
{
[[nodiscard]] bool WantsShadow(const ForwardLightCandidate& light)
{
    return light.WantsSpotShadow || light.WantsPointShadow;
}

[[nodiscard]] GpuLightType TypeOf(const ForwardLightCandidate& light)
{
    return static_cast<GpuLightType>(light.Light.Type & kGpuLightTypeMask);
}

[[nodiscard]] std::optional<std::uint32_t> RenderedShadowOf(const ForwardLightCandidate& light,
                                                            const ShadowResidency& shadows)
{
    if (light.WantsSpotShadow)
        return shadows.RenderedSpotSlotOf(light.Key);
    if (light.WantsPointShadow)
        return shadows.RenderedPointSlotOf(light.Key);
    return std::nullopt;
}
} // namespace

void StillLights::Gather(const World& world, const StoragePartitionSet& partitions, const ShadowResidency& shadows,
                         float shadowSoftness)
{
    Lights.clear();
    std::swap(HaveHadShadows, HadShadowsLastGather);
    HaveHadShadows.clear();
    Walk.ForEachUsableLight(
        world, partitions,
        [&](EntityId entity, const Transform3f& transform, const PointLightComponent& light) {
            if (StandsStill(world, entity))
                Add(MakePointLightCandidate({ .Entity = entity }, transform.Position, light, shadowSoftness), shadows);
        },
        [&](EntityId entity, const Transform3f& transform, const SpotLightComponent& light) {
            if (StandsStill(world, entity))
                Add(MakeSpotLightCandidate({ .Entity = entity }, transform, light, shadowSoftness), shadows);
        });
    std::ranges::sort(HaveHadShadows);
}

void StillLights::Add(ForwardLightCandidate light, const ShadowResidency& shadows)
{
    const std::optional<std::uint32_t> slot = RenderedShadowOf(light, shadows);
    light.Light.ShadowIndex = slot.value_or(UINT32_MAX);

    const ShadowedLight identity{ light.Key, TypeOf(light) };
    const bool hasHadIt = slot.has_value() || std::ranges::binary_search(HadShadowsLastGather, identity);
    if (hasHadIt)
        HaveHadShadows.push_back(identity);
    Lights.push_back(ReflectedLight{ .Light = light, .HasHadItsShadow = hasHadIt });
}

void StillLights::Select(const CameraRenderData& camera, const Aabb3d& room, RenderLightSet& lights)
{
    Candidates.clear();
    for (const ReflectedLight& reflected : Lights)
    {
        ForwardLightCandidate light = reflected.Light;
        if (!camera.ViewFrustum.IntersectsSphere(Sphere(light.Position, light.Range)))
            continue;
        if (WantsShadow(light) && light.Light.ShadowIndex == UINT32_MAX)
        {
            std::erase(HaveHadShadows, ShadowedLight{ light.Key, TypeOf(light) });
            if (!room.Contains(light.Position))
                continue;
        }
        light.WantsSpotShadow = false;
        light.WantsPointShadow = false;
        Candidates.push_back(light);
    }

    std::vector<SpotShadowRequest> noSpotRequests;
    std::vector<PointShadowRequest> noPointRequests;
    SelectForwardLights(Candidates, camera.Position, lights, noSpotRequests, noPointRequests);
}
