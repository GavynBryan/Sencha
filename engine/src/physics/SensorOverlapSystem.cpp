#include <physics/SensorOverlapSystem.h>

#include <app/GameContexts.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>

#include <algorithm>
#include <vector>

namespace
{
    // An occupant that unloads without its sensor can come back with its zone, by its persistent id.
    template<class IsUnloading>
    void AwaitReturnOf(const World& world, SensorOverlaps& overlaps, IsUnloading&& isUnloading)
    {
        const auto idOf = [&](EntityId entity) {
            const auto* id = world.IsAlive(entity) ? world.TryGetIfRegistered<PersistentIdComponent>(entity) : nullptr;
            return id != nullptr ? id->Id : PersistentEntityId{};
        };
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
    if (const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
        identities != nullptr && !overlaps->Awaited().empty())
        overlaps->ForgetAwaitedIf([&](const SensorSeed& seed) {
            const EntityId sensor = identities->TryResolve(seed.Sensor);
            const EntityId occupant = identities->TryResolve(seed.Occupant);
            if (!world.IsAlive(sensor) || !world.IsAlive(occupant))
                return false;
            overlaps->Seed(SensorPair{ sensor, occupant });
            return true;
        });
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
    const auto touches = [&](EntityId occupant) {
        const bool body = world.IsRegistered<PhysicsBodyLink>() && world.HasComponent<PhysicsBodyLink>(occupant);
        const bool character = world.IsRegistered<CharacterMoverLink>() && world.HasComponent<CharacterMoverLink>(occupant);
        return simulated(occupant) && (body || character);
    };
    overlaps->DiscardObservationsIf([&](SensorPair pair) { return !senses(pair.Sensor) || !touches(pair.Activator); });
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
            AwaitReturnOf(context.Entities, *overlaps, isInZone);
        else if (change.Previous.Physics && !change.Current.Physics)
            overlaps->SuspendIf([&](SensorPair pair) { return isInZone(pair.Sensor) || isInZone(pair.Activator); });
    }
}
