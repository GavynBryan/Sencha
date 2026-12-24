#include <physics/SensorOverlapSystem.h>

#include <app/GameContexts.h>
#include <gameplay_tags/EntityMatch.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/SensorFilter.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentEntityIndex.h>

#include <algorithm>
#include <vector>

namespace
{
    bool IsLetIn(const World& world, SensorPair pair)
    {
        const SensorFilter* filter = world.TryGetIfRegistered<SensorFilter>(pair.Sensor);
        if (filter == nullptr)
            return true;
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        const auto holds = [&](GameplayTagId tag) {
            return tags != nullptr && EntityHoldsTag(world, pair.Activator, tag, *tags);
        };
        return (!filter->Only.IsValid() || holds(filter->Only)) && !(filter->Except.IsValid() && holds(filter->Except));
    }

    void SeedAwaitedPairsThatReturned(const World& world, SensorOverlaps& overlaps)
    {
        const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
        if (identities == nullptr || overlaps.Awaited().empty())
            return;
        overlaps.ForgetAwaitedIf([&](const SensorSeed& seed) {
            const EntityId sensor = identities->TryResolve(seed.Sensor);
            const EntityId occupant = identities->TryResolve(seed.Occupant);
            if (!world.IsAlive(sensor) || !world.IsAlive(occupant))
                return false;
            overlaps.Seed(SensorPair{ sensor, occupant });
            return true;
        });
    }

    // Zones that unload in one frame are captured one at a time, so an occupant can be destroyed before its
    // sensor's zone is captured. That capture then writes the occupant by its id.
    template<class IsUnloading>
    void AwaitUnloadingOccupants(const World& world, SensorOverlaps& overlaps, IsUnloading&& isUnloading)
    {
        const auto idOf = [&](EntityId entity) { return PersistableRefOf(world, entity).Target; };
        const auto awaited = [&](SensorPair pair) {
            return isUnloading(pair.Activator) && !isUnloading(pair.Sensor) && idOf(pair.Activator).IsValid()
                && idOf(pair.Sensor).IsValid();
        };
        std::vector<SensorSeed> seeds;
        const auto take = [&](SensorPair pair) {
            if (awaited(pair))
                seeds.push_back({ idOf(pair.Sensor), idOf(pair.Activator) });
        };
        std::ranges::for_each(overlaps.Heard(), take);
        std::ranges::for_each(overlaps.Seeds(), take);
        overlaps.ForgetIf(awaited);
        overlaps.Await(seeds);
    }
}

void SensorOverlapSystem::Physics(PhysicsContext& context)
{
    World& world = context.Entities;
    auto* overlaps = world.TryGetResource<SensorOverlaps>();
    if (overlaps == nullptr)
        overlaps = &world.AddResource<SensorOverlaps>();
    SeedAwaitedPairsThatReturned(world, *overlaps);
    overlaps->Begin();
    PhysicsScene.GetSimulation().ObserveSensors(*overlaps);
    PhysicsScene.GetCharacterMovers().ObserveSensors(*overlaps);
    const World& reader = world;
    const auto simulated = [&](EntityId entity) {
        return world.IsAlive(entity) && context.Partitions.Contains(world.GetEntityPartition(entity));
    };
    const auto senses = [&](EntityId sensor) {
        const auto* collider = world.IsRegistered<Collider>() ? reader.TryGet<Collider>(sensor) : nullptr;
        return simulated(sensor) && collider != nullptr && collider->IsTrigger && world.IsRegistered<PhysicsBodyLink>()
            && world.HasComponent<PhysicsBodyLink>(sensor);
    };
    const auto canOccupy = [&](EntityId occupant) {
        const bool body = world.IsRegistered<PhysicsBodyLink>() && world.HasComponent<PhysicsBodyLink>(occupant);
        const bool character = world.IsRegistered<CharacterMoverLink>() && world.HasComponent<CharacterMoverLink>(occupant);
        return simulated(occupant) && (body || character);
    };
    overlaps->DiscardObservationsIf([&](SensorPair pair) {
        return !senses(pair.Sensor) || !canOccupy(pair.Activator) || !IsLetIn(reader, pair);
    });
    overlaps->ForgetIf([&](SensorPair pair) { return !world.IsAlive(pair.Sensor); });
    overlaps->SuspendIf([&](SensorPair pair) {
        return !senses(pair.Sensor) || (world.IsAlive(pair.Activator) && !simulated(pair.Activator));
    });
    overlaps->ResumeIf([&](SensorPair pair) {
        return senses(pair.Sensor) && (simulated(pair.Activator) || !world.IsAlive(pair.Activator));
    });
    (void)overlaps->Commit(context.Time.TickIndex);
}

void SensorOverlapSystem::ZoneResidency(ZoneResidencyContext& context)
{
    auto* overlaps = context.Entities.TryGetResource<SensorOverlaps>();
    if (overlaps == nullptr)
        return;
    for (const auto& change : context.Changes)
    {
        const auto isInZone = [&](EntityId entity) {
            return context.Entities.IsAlive(entity) && context.Entities.GetEntityPartition(entity) == change.Partition;
        };
        if (change.Kind == ZoneResidencyChangeKind::Detaching)
            AwaitUnloadingOccupants(context.Entities, *overlaps, isInZone);
        else if (change.Previous.Physics && !change.Current.Physics)
            overlaps->SuspendIf([&](SensorPair pair) { return isInZone(pair.Sensor) || isInZone(pair.Activator); });
    }
}
