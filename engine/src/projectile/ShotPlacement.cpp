#include "ShotPlacement.h"

#include <ecs/World.h>
#include <projectile/ProjectileSystem.h>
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
        const std::span<const LocalCollisionKey> openings = start.Past.Hops();
        if (openings.empty())
            return std::nullopt;
        return CrossingEndOf(*world.GetResource<ResolvedLinks>().FindEnd(openings.back().Link, openings.back().Side));
    }
}

StoragePartitionId PartitionToStoreShotIn(const World& world, const ProjectileLaunch& launch, const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start);
        passed && passed->ExitPartition && passed->ExitParticipation.Logic)
        return *passed->ExitPartition;
    const EntityId instigator = launch.Instigator;
    return ZonePartitionOf(world, instigator, launch.Origin)
        .value_or(instigator.IsValid() ? world.GetEntityPartition(instigator) : StoragePartitionId::Default());
}

void RecordZoneShotStartsIn(World& world, EntityId shot, const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start))
        RecordStandingZone(world, RootAndDescendants(world, { &shot, 1 }), *passed, {});
}
