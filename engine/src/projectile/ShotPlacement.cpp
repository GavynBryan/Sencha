#include "ShotPlacement.h"

#include <ecs/World.h>
#include <projectile/ProjectileSystem.h>
#include <world/transform/TransformHierarchy.h>
#include <zone/CrossingAdmission.h>
#include <zone/OwnedRay.h>
#include <zone/ZonePlacement.h>

#include <optional>

StoragePartitionId PartitionToStoreShotIn(const World& world, const ProjectileLaunch& launch, const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start.Past);
        passed && passed->ExitPartition && passed->ExitParticipation.Logic)
        return *passed->ExitPartition;
    const EntityId instigator = launch.Instigator;
    return ZonePartitionOf(world, instigator, launch.Origin)
        .value_or(instigator.IsValid() ? world.GetEntityPartition(instigator) : StoragePartitionId::Default());
}

void RecordZoneShotStartsIn(World& world, EntityId shot, const RayStart& start)
{
    if (const std::optional<CrossingEnd> passed = LastOpeningPassed(world, start.Past))
        RecordStandingZone(world, RootAndDescendants(world, { &shot, 1 }), *passed, {});
}
