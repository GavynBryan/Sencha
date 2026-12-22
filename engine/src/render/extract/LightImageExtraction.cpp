#include <render/extract/LightImageExtraction.h>

#include <ecs/World.h>
#include <render/LightSelection.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdMint.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>

namespace
{
template <typename Light>
[[nodiscard]] std::optional<LightShadowSettings> ShadowWantedBy(const Light& light, std::optional<float> softness)
{
    return softness ? LightShadowSettingsOf(light, *softness) : std::nullopt;
}
} // namespace

void LightImageExtraction::FindWays(const World& world, const StoragePartitionSet& visible,
                                    std::span<const ResolvedLink> active)
{
    Ways.clear();
    for (const ResolvedLink& link : active)
    {
        if (!link.CarriesLiveLight)
            continue;
        for (const DockSide source : { DockSide::A, DockSide::B })
        {
            const DockSide far = OtherSide(source);
            const StoragePartitionId sourcePartition = ExitPartition(link, far);
            if (!LetsTravellerIn(source, link.Directions) || !visible.Contains(sourcePartition)
                || !visible.Contains(ExitPartition(link, source)))
                continue;
            Ways.push_back(LightImageWay{
                .Link = link.Id,
                .Source = source,
                .Near = *EndOf(link, source).Frame,
                .Far = *EndOf(link, far).Frame,
                .Mapping = MappingFrom(link, source),
                .SourcePartition = sourcePartition,
                .FarPartition = ExitPartition(link, source),
                .Authored = HasAuthoredPersistentId(world, link.Link),
            });
        }
    }
    std::ranges::stable_sort(Ways, {}, [](const LightImageWay& way) { return way.SourcePartition.Value; });
}

void LightImageExtraction::GatherFrom(const World& world, StoragePartitionId source,
                                      std::span<const LightImageWay> ways, std::optional<float> shadowSoftness)
{
    // One partition at a time, so a light is taken where it stands, not where it is stored.
    Source.Clear();
    Source.Add(source);
    Walk.ForEachUsableLight(
        world, Source,
        [&](EntityId entity, const Transform3f& at, const PointLightComponent& light) {
            Carry(entity, MakePointGpuLight(at.Position, light), ShadowWantedBy(light, shadowSoftness), ways);
        },
        [&](EntityId entity, const Transform3f& at, const SpotLightComponent& light) {
            Carry(entity, MakeSpotGpuLight(at.Position, at.Forward(), light),
                  ShadowWantedBy(light, shadowSoftness), ways);
        });
}

void LightImageExtraction::Carry(EntityId entity, const GpuLight& light,
                                 const std::optional<LightShadowSettings>& shadow,
                                 std::span<const LightImageWay> ways)
{
    for (const LightImageWay& way : ways)
        if (std::optional<LightImageCandidate> image =
                CarryLightThroughLink(RenderEntityKey{ .Entity = entity }, light, way, shadow))
            Candidates.push_back(*image);
}

std::span<const LightImageCandidate> LightImageExtraction::Gather(const World& world,
                                                                  const StoragePartitionSet& visible,
                                                                  std::span<const ResolvedLink> active,
                                                                  std::optional<float> shadowSoftness)
{
    Candidates.clear();
    FindWays(world, visible, active);
    if (Ways.empty())
        return Candidates;

    const std::span<const LightImageWay> ways(Ways);
    for (std::size_t first = 0; first < ways.size();)
    {
        std::size_t end = first + 1;
        while (end < ways.size() && ways[end].SourcePartition == ways[first].SourcePartition)
            ++end;
        if (ways[first].SourcePartition != PersistentStoragePartition)
            GatherFrom(world, ways[first].SourcePartition, ways.subspan(first, end - first), shadowSoftness);
        first = end;
    }
    // What the persistent partition stores stands in no zone, so it is tried against every way.
    if (visible.Contains(PersistentStoragePartition))
        GatherFrom(world, PersistentStoragePartition, ways, shadowSoftness);
    return Candidates;
}

bool AnyLinkCarriesLiveLight(std::span<const ResolvedLink> active)
{
    return std::ranges::any_of(active, &ResolvedLink::CarriesLiveLight);
}
