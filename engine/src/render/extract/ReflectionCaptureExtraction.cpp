#include <render/extract/ReflectionCaptureExtraction.h>

#include <core/hash/Fnv1a.h>
#include <render/ProbeVolumeSet.h>
#include <world/transform/PresentationPose.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZonePlacement.h>

namespace
{
[[nodiscard]] ReflectedPart PartOf(const ZoneHeader& zone)
{
    std::uint64_t content = kFnv1aOffsetBasis;
    HashFnv1aValue(content, zone.Id.Value);
    HashFnv1aValue(content, zone.Bounds);
    return ReflectedPart{ .Content = content, .Bounds = zone.Bounds };
}

// Nothing for a scene level, which has no zones.
void CollectReflectedZones(const World& world, const StoragePartitionSet& partitions, std::vector<ReflectedPart>& out)
{
    const ZonePlacement* placement = world.TryGetResource<ZonePlacement>();
    if (placement == nullptr || !placement->ZoneHeldIn)
        return;
    for (const StoragePartitionId partition : partitions.Members())
        if (const ZoneHeader* zone = placement->ZoneHeldIn(partition))
            out.push_back(PartOf(*zone));
}
} // namespace

void ReflectionCaptureExtraction::Extract(const ReflectionCaptureInputs& inputs, ReflectionCaptureFrame& frame)
{
    ListVolumes(inputs.Entities, inputs.Visible);
    Lights.clear();
    Zones.clear();
    if (Pictures.HasVolumes())
    {
        GatherStillLights(inputs.Entities, inputs.Visible, inputs.Main.Lights.ShadowSoftness);
        CollectReflectedZones(inputs.Entities, inputs.Visible, Zones);
    }

    const auto addStill = [&](RenderViewFrame& face) {
        Meshes.ExtractStill(inputs.Entities, inputs.Visible, inputs.Caches, face.Camera, face.Queue);
        if (inputs.Probes != nullptr)
            inputs.Probes->AppendActive(inputs.Visible, face.Lights);
    };
    Pictures.Plan({ .Lights = Lights,
                    .Parts = Zones,
                    .Settings = inputs.Main.Lights,
                    .Shadows = inputs.Shadows,
                    .AddStill = addStill },
                  { .Eye = inputs.Main.Camera.Position,
                    .FacesPerFrame = inputs.FacesPerFrame,
                    .Seconds = inputs.Seconds },
                  frame);
}

void ReflectionCaptureExtraction::ListVolumes(const World& world, const StoragePartitionSet& partitions)
{
    Pictures.ClearVolumes();
    if (!world.IsRegistered<WorldTransform>() || !world.IsRegistered<ReflectionVolumeComponent>())
        return;
    Volumes.In(world).ForEachChunkIn(partitions, [&](auto& chunk) {
        const auto transforms = chunk.template Read<WorldTransform>();
        const auto volumes = chunk.template Read<ReflectionVolumeComponent>();
        for (std::uint32_t row = 0; row < chunk.Count(); ++row)
            Pictures.AddVolume({ .Entity = chunk.Entity(row) }, transforms[row].Value.Position, volumes[row],
                               chunk.Partition());
    });
}

void ReflectionCaptureExtraction::GatherStillLights(const World& world, const StoragePartitionSet& partitions,
                                                    float shadowSoftness)
{
    Walk.ForEachUsableLight(
        world, partitions,
        [&](EntityId entity, const Transform3f& transform, const PointLightComponent& light) {
            if (StandsStill(world, entity))
                Lights.push_back(
                    MakePointLightCandidate({ .Entity = entity }, transform.Position, light, shadowSoftness));
        },
        [&](EntityId entity, const Transform3f& transform, const SpotLightComponent& light) {
            if (StandsStill(world, entity))
                Lights.push_back(MakeSpotLightCandidate({ .Entity = entity }, transform, light, shadowSoftness));
        });
}
