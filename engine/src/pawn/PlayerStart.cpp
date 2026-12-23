#include <pawn/PlayerStart.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/identity/PersistentIdComponent.h>

#include <cstdint>
#include <limits>

namespace
{
    // An entity with no persistent id sorts after every one that has one.
    [[nodiscard]] std::uint64_t OrderOf(const World& world, EntityId entity)
    {
        const PersistentIdComponent* id =
            world.IsRegistered<PersistentIdComponent>() ? world.TryGet<PersistentIdComponent>(entity) : nullptr;
        return id != nullptr && id->Id.IsValid() ? id->Id.Value : std::numeric_limits<std::uint64_t>::max();
    }
}

PlayerStarts FindPlayerStarts(const World& world, std::optional<StoragePartitionId> partition)
{
    PlayerStarts starts;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const GameplayTagId start = tags != nullptr ? tags->FindTag(kPlayerStartTag) : GameplayTagId{};
    if (!start.IsValid() || !world.IsRegistered<ArrivalPoint>() || !world.IsRegistered<GameplayTagContainer>())
        return starts;

    EntityId first;
    std::uint64_t firstOrder = 0;
    world.ForEachComponent<GameplayTagContainer>([&](EntityId entity, const GameplayTagContainer& held) {
        if (!held.HasExact(start) || !world.HasComponent<ArrivalPoint>(entity))
            return;
        if (partition.has_value() && world.GetEntityPartition(entity) != *partition)
            return;
        ++starts.Count;
        const std::uint64_t order = OrderOf(world, entity);
        if (!first.IsValid() || order < firstOrder)
        {
            first = entity;
            firstOrder = order;
        }
    });
    if (first.IsValid())
        starts.First = FindArrivalPointOf(world, first);
    if (starts.First.has_value())
        starts.First->Place.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), YawAboutWorldUp(starts.First->Place.Rotation));
    return starts;
}

Transform3f PlayerStartPlace(const World& world, Logger& log)
{
    const PlayerStarts starts = FindPlayerStarts(world);
    if (!starts.First.has_value())
    {
        log.Warn("no arrival point tagged {} in the loaded content; spawning at the default position",
                 kPlayerStartTag);
        return Transform3f{ kDefaultPlayerStart, Quatf::Identity(), Vec3d::One() };
    }
    if (starts.Count > 1)
        log.Warn("{} arrival points are tagged {}; using the one with the lowest persistent id", starts.Count,
                 kPlayerStartTag);
    return starts.First->Place;
}
