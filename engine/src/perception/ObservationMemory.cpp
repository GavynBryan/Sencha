#include <perception/ObservationMemory.h>

#include <ecs/World.h>
#include <zone/ZoneHunting.h>

const ObservationMemoryEntry* FindRemembered(const ObservationMemory& memory, EntityId subject)
{
    for (std::uint32_t index = 0; index < memory.Count; ++index)
        if (memory.Entries[index].Subject == subject)
            return &memory.Entries[index];
    return nullptr;
}

EntityId FreshestRemembered(const World& world, EntityId observer, std::span<const EntityId> subjects)
{
    const ObservationMemory* memory =
        world.IsRegistered<ObservationMemory>() && world.IsAlive(observer) ? world.TryGet<ObservationMemory>(observer) : nullptr;
    const ObservationMemoryEntry* freshest = nullptr;
    if (memory != nullptr)
        for (const EntityId subject : subjects)
            if (const ObservationMemoryEntry* entry = FindRemembered(*memory, subject);
                entry != nullptr && (freshest == nullptr || entry->Age < freshest->Age))
                freshest = entry;
    return freshest != nullptr ? freshest->Subject : EntityId{};
}

void InstallObservationZoneHunt(World& world)
{
    InstallZoneHuntQuarry(world, &FreshestRemembered);
}
