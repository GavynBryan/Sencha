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

bool DisplacedEntities::Record(const World& world, std::span<const EntityId> group, ZoneId zone,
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

void DisplacedInView::Clear()
{
    Standing.clear();
    Strays_.clear();
    StrayPartitions_.clear();
}

void DisplacedInView::AddStray(EntityId entity, StoragePartitionId storedIn)
{
    Strays_.push_back(entity);
    StrayPartitions_.push_back(storedIn);
}

void DisplacedInView::Withhold(EntityId entity, StoragePartitionId storedIn)
{
    std::erase(Standing, entity);
    AddStray(entity, storedIn);
}

void DisplacedInView::Seal()
{
    std::ranges::sort(Strays_);
    std::ranges::sort(StrayPartitions_);
    const auto duplicates = std::ranges::unique(StrayPartitions_);
    StrayPartitions_.erase(duplicates.begin(), duplicates.end());
}

void DisplacedEntities::Prune(const RuntimeWorld& runtime)
{
    const World& world = runtime.Entities();
    std::erase_if(Entries_, [&](const DisplacedEntity& entry) {
        const RuntimeZoneRecord* standing = runtime.FindPartition(entry.StandsIn);
        return standing == nullptr || standing->Id != entry.Zone || !StillStoredWhereRecorded(world, entry);
    });
}

void DisplacedEntities::ReportRefusals(Logger& log)
{
    if (OverloadOpened)
        log.Warn("More than {} entities stand in a zone other than the one storing them; views of the zone they "
                 "stand in do not draw the rest",
                 kMaxDisplacedEntities);
    OverloadOpened = false;
    if (const auto ended = Overload.EndPeriod(); ended.has_value())
        log.Warn("Entities standing in another zone are within the limit again after {} frames over it, {} groups "
                 "refused",
                 ended->Periods, ended->Failures);
}

void DisplacedEntities::CollectFor(const World& world, const StoragePartitionSet& partitions,
                                   DisplacedInView& out) const
{
    out.Clear();
    for (const DisplacedEntity& entry : Entries_)
    {
        const bool stored = partitions.Contains(entry.StoredIn);
        const bool stands = partitions.Contains(entry.StandsIn);
        if (stored == stands || !StillStoredWhereRecorded(world, entry))
            continue;
        if (stands)
            out.Standing.push_back(entry.Entity);
        else
            out.AddStray(entry.Entity, entry.StoredIn);
    }
    out.Seal();
}

void CollectDisplacedInto(const World& world, const StoragePartitionSet& partitions, DisplacedInView& out)
{
    const DisplacedEntities* displaced = world.TryGetResource<DisplacedEntities>();
    if (displaced == nullptr)
    {
        out.Clear();
        return;
    }
    displaced->CollectFor(world, partitions, out);
}
