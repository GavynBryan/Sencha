#include <zone/DisplacedEntities.h>

#include <core/logging/Logger.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/RuntimeWorld.h>

#include <algorithm>

namespace
{
    bool StillStoredWhereRecorded(const World& world, const DisplacedEntity& entry)
    {
        return world.IsAlive(entry.Entity) && world.GetEntityPartition(entry.Entity) == entry.StoredIn;
    }
}

bool DisplacedEntities::Note(const World& world, std::span<const EntityId> group, ZoneId zone,
                             StoragePartitionId standsIn)
{
    if (group.empty())
        return true;
    const EntityId root = group.front();
    Forget(root);
    if (Entries_.size() + group.size() > kMaxDisplacedEntities)
        std::erase_if(Entries_, [&](const DisplacedEntity& entry) { return !StillStoredWhereRecorded(world, entry); });
    if (Entries_.size() + group.size() > kMaxDisplacedEntities)
    {
        ++Refused_;
        OverloadOpened = Overload.Record() || OverloadOpened;
        return false;
    }
    const StoragePartitionId storedIn = world.GetEntityPartition(root);
    for (const EntityId member : group)
        Entries_.push_back(DisplacedEntity{
            .Entity = member, .Root = root, .StoredIn = storedIn, .Zone = zone, .StandsIn = standsIn });
    return true;
}

void DisplacedEntities::Forget(EntityId root)
{
    std::erase_if(Entries_, [&](const DisplacedEntity& entry) { return entry.Root == root; });
}

void DisplacedEntities::Prune(const RuntimeWorld& runtime, Logger* log)
{
    const World& world = runtime.Entities();
    std::erase_if(Entries_, [&](const DisplacedEntity& entry) {
        const RuntimeZoneRecord* standing = runtime.FindPartition(entry.StandsIn);
        return standing == nullptr || standing->Id != entry.Zone || !StillStoredWhereRecorded(world, entry);
    });

    if (OverloadOpened && log != nullptr)
        log->Warn("More than {} entities stand in a zone other than the one storing them; views of the zone they "
                  "stand in do not draw the rest",
                  kMaxDisplacedEntities);
    OverloadOpened = false;
    if (const auto ended = Overload.EndPeriod(); ended.has_value() && log != nullptr)
        log->Warn("Entities standing in another zone are within the limit again after {} frames over it, {} groups "
                  "refused",
                  ended->Periods, ended->Failures);
}

void DisplacedEntities::CollectStandingIn(const World& world, const StoragePartitionSet& partitions,
                                          std::vector<EntityId>& out) const
{
    out.clear();
    for (const DisplacedEntity& entry : Entries_)
        if (partitions.Contains(entry.StandsIn) && !partitions.Contains(entry.StoredIn)
            && StillStoredWhereRecorded(world, entry))
            out.push_back(entry.Entity);
}

void CollectDisplacedInto(const World& world, const StoragePartitionSet& partitions, std::vector<EntityId>& out)
{
    const DisplacedEntities* displaced = world.TryGetResource<DisplacedEntities>();
    if (displaced == nullptr)
    {
        out.clear();
        return;
    }
    displaced->CollectStandingIn(world, partitions, out);
}
