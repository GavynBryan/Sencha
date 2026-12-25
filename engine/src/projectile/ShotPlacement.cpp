#include "ShotPlacement.h"

#include <ecs/World.h>
#include <world/transform/TransformHierarchy.h>
#include <zone/CrossingAdmission.h>
#include <zone/OwnedRay.h>
#include <zone/ResolvedLinks.h>
#include <zone/ZonePlacement.h>

#include <optional>
#include <span>

namespace
{
    std::optional<CrossingEnd> LastOpeningPassed(const World& world, const RayStart& start)
    {
        const std::span<const LocalCollisionKey> hops = start.Past.Hops();
        if (hops.empty())
            return std::nullopt;
        return CrossingEndOf(*world.GetResource<ResolvedLinks>().FindEnd(hops.back().Link, hops.back().Side));
    }
}

StoragePartitionId PartitionOfShot(const World& world, EntityId instigator, const Vec3d& launchedFrom,
                                   const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start);
        passed && passed->ExitPartition && passed->ExitParticipation.Logic)
        return *passed->ExitPartition;
    return ZonePartitionOf(world, instigator, launchedFrom)
        .value_or(instigator.IsValid() ? world.GetEntityPartition(instigator) : StoragePartitionId::Default());
}

void RecordWhereShotStands(World& world, EntityId shot, const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start))
        RecordStandingZone(world, RootAndDescendants(world, { &shot, 1 }), *passed, {});
}
