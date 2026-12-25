#include <physics/HitRegionResolver.h>

#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/PhysicsQueries.h>

GameplayTagId HitRegionResolver::RegionStruck(const World& world, const HitStrike& strike)
{
    if (strike.Region.IsValid())
        return strike.Region;
    // Past the surface by a body's depth, so a part behind what was struck first is still crossed.
    constexpr float bodyDepth = 2.0f;
    const std::optional<HitRegionHit> placed =
        Resolve(world, strike.Target, strike.From, strike.Direction, strike.Distance + bodyDepth);
    return placed ? placed->Region : GameplayTagId{};
}

std::optional<HitRegionHit> HitRegionResolver::Resolve(const World& world, EntityId target, const Vec3d& origin,
                                                       const Vec3d& unitDirection, float maxDistance)
{
    if (!world.IsRegistered<HitRegion>() || !world.IsRegistered<WorldTransform>() || !target.IsValid())
        return std::nullopt;
    const bool parented = world.IsRegistered<Parent>();
    std::optional<HitRegionHit> best;
    std::int32_t bestPriority = 0;
    Regions.In(world).ForEachChunk([&](auto& view) {
        const auto regions = view.template Read<HitRegion>();
        const auto poses = view.template Read<WorldTransform>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const EntityId part = view.Entity(row);
            const Parent* parent = parented ? world.TryGet<Parent>(part) : nullptr;
            if (part != target && (parent == nullptr || parent->Entity != target))
                continue;
            const std::optional<float> distance =
                RaycastShape(regions[row].Shape, poses[row].Value, origin, unitDirection, maxDistance);
            if (!distance)
                continue;
            const std::int32_t priority = regions[row].Priority;
            const bool wins = !best || *distance < best->Distance
                || (*distance == best->Distance
                    && (priority > bestPriority || (priority == bestPriority && part < best->Part)));
            if (!wins)
                continue;
            best = HitRegionHit{ .Part = part, .Region = regions[row].Region, .Distance = *distance };
            bestPriority = priority;
        }
    });
    return best;
}
