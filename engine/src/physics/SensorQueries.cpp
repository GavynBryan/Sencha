#include <physics/SensorQueries.h>

#include <ecs/World.h>
#include <gameplay_tags/EntityMatch.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>

bool SensorQueries::Counts(EntityId occupant, std::optional<GameplayTagId> tag) const
{
    if (!tag)
        return Entities->IsAlive(occupant);
    const GameplayTagRegistry* tags = Entities->TryGetResource<GameplayTagRegistry>();
    return tags != nullptr && EntityHoldsTag(*Entities, occupant, *tag, *tags);
}

AuthoredQueryAnswer<std::int64_t> SensorQueries::Occupants(EntityId sensor, std::optional<GameplayTagId> tag) const
{
    const Collider* volume = Entities->TryGetIfRegistered<Collider>(sensor);
    if (volume == nullptr || !volume->IsTrigger)
        return AuthoredQueryStatus::Unavailable;
    // A volume's body is made in the phase that samples it, so one with a body has been sampled.
    const SensorOverlaps* overlaps = Entities->TryGetResource<SensorOverlaps>();
    if (overlaps == nullptr || Entities->TryGetIfRegistered<PhysicsBodyLink>(sensor) == nullptr)
        return AuthoredQueryStatus::NotYetKnown;

    const auto countsInside = [&](const SensorPair& pair) {
        return pair.Sensor == sensor && Counts(pair.Activator, tag);
    };
    const PersistentEntityId id = PersistableRefOf(*Entities, sensor).Target;
    const bool someoneMayReturn = id.IsValid()
        && std::ranges::any_of(overlaps->Awaited(), [&](const SensorSeed& seed) { return seed.Sensor == id; });
    if (someoneMayReturn || std::ranges::any_of(overlaps->Seeds(), countsInside))
        return AuthoredQueryStatus::NotYetKnown;
    return static_cast<std::int64_t>(std::ranges::count_if(overlaps->Pairs(), countsInside));
}
