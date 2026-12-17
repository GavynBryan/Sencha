#include <render/extract/LightImageExtraction.h>

#include <ecs/World.h>
#include <render/LightSelection.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdMint.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>

void LightImageExtraction::FindWays(const World& world, const StoragePartitionSet& visible,
                                    std::span<const ResolvedLink> active)
{
    Ways.clear();
    for (const ResolvedLink& link : active)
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
    std::ranges::stable_sort(Ways, {}, [](const LightImageWay& way) { return way.SourcePartition.Value; });
}

void LightImageExtraction::GatherFrom(const World& world, StoragePartitionId source,
                                      std::span<const LightImageWay> ways)
{
    const auto carry = [&](EntityId entity, const GpuLight& light) {
        for (const LightImageWay& way : ways)
            if (std::optional<LightImageCandidate> image =
                    CarryLightThroughLink(RenderEntityKey{ .Entity = entity }, light, way))
                Candidates.push_back(*image);
    };
    const auto carryPoint = [&](EntityId entity, const Transform3f& at, const PointLightComponent& light) {
        if (light.Enabled && IsUsableForwardLight(light.Intensity, light.Range))
            carry(entity, MakePointGpuLight(at.Position, light));
    };
    const auto carrySpot = [&](EntityId entity, const Transform3f& at, const SpotLightComponent& light) {
        if (light.Enabled && IsUsableForwardLight(light.Intensity, light.Range))
            carry(entity, MakeSpotGpuLight(at.Position, at.Forward(), light));
    };

    // One partition at a time, so a light is taken where it stands, not where it is stored.
    Source.Clear();
    Source.Add(source);
    CollectDisplacedInto(world, Source, Displaced);
    if (PointQuery)
        PointQuery->ForEachChunkIn(Source, [&](auto& chunk) {
            const auto transforms = chunk.template Read<WorldTransform>();
            const auto lights = chunk.template Read<PointLightComponent>();
            Displaced.ForEachRowDrawn(
                chunk, [&](std::uint32_t i) { carryPoint(chunk.Entity(i), transforms[i].Value, lights[i]); });
        });
    if (SpotQuery)
        SpotQuery->ForEachChunkIn(Source, [&](auto& chunk) {
            const auto transforms = chunk.template Read<WorldTransform>();
            const auto lights = chunk.template Read<SpotLightComponent>();
            Displaced.ForEachRowDrawn(
                chunk, [&](std::uint32_t i) { carrySpot(chunk.Entity(i), transforms[i].Value, lights[i]); });
        });
    for (const EntityId entity : Displaced.Standing)
    {
        const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
        if (transform == nullptr)
            continue;
        if (const PointLightComponent* point = world.TryGetIfRegistered<PointLightComponent>(entity))
            carryPoint(entity, transform->Value, *point);
        if (const SpotLightComponent* spot = world.TryGetIfRegistered<SpotLightComponent>(entity))
            carrySpot(entity, transform->Value, *spot);
    }
}

std::span<const LightImageCandidate> LightImageExtraction::Gather(const World& world,
                                                                  const StoragePartitionSet& visible,
                                                                  std::span<const ResolvedLink> active)
{
    Candidates.clear();
    FindWays(world, visible, active);
    if (Ways.empty())
        return Candidates;

    if (LastWorld != &world)
    {
        PointQuery.reset();
        SpotQuery.reset();
        LastWorld = &world;
    }
    if (world.IsRegistered<WorldTransform>())
    {
        if (!PointQuery && world.IsRegistered<PointLightComponent>())
            PointQuery.emplace(world);
        if (!SpotQuery && world.IsRegistered<SpotLightComponent>())
            SpotQuery.emplace(world);
    }

    const std::span<const LightImageWay> ways(Ways);
    for (std::size_t first = 0; first < ways.size();)
    {
        std::size_t end = first + 1;
        while (end < ways.size() && ways[end].SourcePartition == ways[first].SourcePartition)
            ++end;
        if (ways[first].SourcePartition != PersistentStoragePartition)
            GatherFrom(world, ways[first].SourcePartition, ways.subspan(first, end - first));
        first = end;
    }
    // What the persistent partition stores stands in no zone, so it is tried against every way.
    if (visible.Contains(PersistentStoragePartition))
        GatherFrom(world, PersistentStoragePartition, ways);
    return Candidates;
}
